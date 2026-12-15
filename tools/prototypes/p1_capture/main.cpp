// P1 prototype (throwaway): Logitech Brio modes and MJPEG decode cost.
//   danji_capture_probe --list
//   danji_capture_probe --mode 3840x2160@30 --path mf|mf-hw|turbo|native [--seconds N]
//                       [--exposure-priority 0|1] [--exposure auto|<log2 s>]
//   danji_capture_probe --path idle --seconds N     system CPU baseline
// Paths:
//   mf      Source reader inserts MF's MJPEG decoder (software), output NV12 in system memory.
//   mf-hw   Source reader with a D3D11 device: hardware MFTs allowed, output NV12 textures.
//   turbo   Raw MJPEG samples decoded with libjpeg-turbo to planar YUV (GPU would convert).
//   native  An uncompressed native type (NV12/YUY2) at that mode, if the camera offers one.
// Reports fps, sample-timestamp and arrival gaps over 2 intervals, process CPU
// in cores, per-frame decode time (turbo) and which transforms MF inserted.
#include <windows.h>

#include <d3d11_4.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <devicetopology.h>  // IKsControl (see vcam_proto/source/vcam_source.h)
#include <wrl/client.h>

#include <turbojpeg.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

constexpr DWORD kVideoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

int fail(const wchar_t* what, HRESULT hr) {
    std::wprintf(L"FAILED: %s (hr=0x%08X)\n", what, static_cast<unsigned>(hr));
    return 1;
}

double nowMs() {
    static const double frequency = [] {
        LARGE_INTEGER f;
        ::QueryPerformanceFrequency(&f);
        return static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER now;
    ::QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * 1000.0 / frequency;
}

double processCpuSeconds() {
    FILETIME created, exited, kernel, user;
    ::GetProcessTimes(::GetCurrentProcess(), &created, &exited, &kernel, &user);
    const auto toSeconds = [](FILETIME t) {
        return static_cast<double>((static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime) / 1e7;
    };
    return toSeconds(kernel) + toSeconds(user);
}

// Busy cores across the whole machine since the last call (Frame Server's
// decode work runs in its svchost, not in this process).
struct SystemCpu {
    std::uint64_t idle = 0, total = 0;
    static std::uint64_t value(FILETIME t) { return (static_cast<std::uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime; }
    void sample() {
        FILETIME i, k, u;
        ::GetSystemTimes(&i, &k, &u);
        idle = value(i);
        total = value(k) + value(u);  // kernel time includes idle time
    }
    [[nodiscard]] double busyCoresSince(const SystemCpu& start, double wallSeconds) const {
        const double busy = static_cast<double>((total - start.total) - (idle - start.idle)) / 1e7;
        return busy / wallSeconds;
    }
};

const wchar_t* subtypeName(const GUID& s) {
    if (s == MFVideoFormat_MJPG) return L"MJPG";
    if (s == MFVideoFormat_NV12) return L"NV12";
    if (s == MFVideoFormat_YUY2) return L"YUY2";
    if (s == MFVideoFormat_H264) return L"H264";
    if (s == MFVideoFormat_RGB32) return L"RGB32";
    if (s == MFVideoFormat_I420) return L"I420";
    return L"other";
}

struct Mode {
    GUID   subtype{};
    UINT32 width = 0, height = 0, num = 0, den = 1;
    [[nodiscard]] double fps() const { return den ? static_cast<double>(num) / den : 0.0; }
};

Mode describe(IMFMediaType* type) {
    Mode m;
    type->GetGUID(MF_MT_SUBTYPE, &m.subtype);
    ::MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &m.width, &m.height);
    ::MFGetAttributeRatio(type, MF_MT_FRAME_RATE, &m.num, &m.den);
    return m;
}

ComPtr<IMFMediaSource> openBrio() {
    ComPtr<IMFAttributes> query;
    ::MFCreateAttributes(&query, 1);
    query->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    if (FAILED(::MFEnumDeviceSources(query.Get(), &devices, &count))) return nullptr;
    ComPtr<IMFMediaSource> source;
    for (UINT32 i = 0; i < count; ++i) {
        wchar_t* name = nullptr;
        UINT32 length = 0;
        devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &length);
        std::wstring upper = name ? name : L"";
        std::transform(upper.begin(), upper.end(), upper.begin(), ::towupper);
        if (!source && upper.find(L"BRIO") != std::wstring::npos) {
            std::wprintf(L"Device: %s\n", name);
            devices[i]->ActivateObject(IID_PPV_ARGS(&source));
        }
        ::CoTaskMemFree(name);
        devices[i]->Release();
    }
    ::CoTaskMemFree(devices);
    return source;
}

// The source's first video stream type handler.
ComPtr<IMFMediaTypeHandler> typeHandler(IMFMediaSource* source) {
    ComPtr<IMFPresentationDescriptor> pd;
    if (FAILED(source->CreatePresentationDescriptor(&pd))) return nullptr;
    BOOL selected = FALSE;
    ComPtr<IMFStreamDescriptor> sd;
    if (FAILED(pd->GetStreamDescriptorByIndex(0, &selected, &sd))) return nullptr;
    ComPtr<IMFMediaTypeHandler> handler;
    sd->GetMediaTypeHandler(&handler);
    return handler;
}

// KSPROPERTY_CAMERACONTROL_AUTO_EXPOSURE_PRIORITY: when on, the camera may
// lower the frame rate to lengthen exposure in dim light.
constexpr ULONG kAutoExposurePriority = 19;

bool exposurePriority(IMFMediaSource* source, LONG* value, LONG setTo) {
    ComPtr<IKsControl> ks;
    if (FAILED(source->QueryInterface(IID_PPV_ARGS(&ks)))) return false;
    KSPROPERTY_CAMERACONTROL_S prop{};
    prop.Property.Set = PROPSETID_VIDCAP_CAMERACONTROL;
    prop.Property.Id = kAutoExposurePriority;
    ULONG returned = 0;
    if (setTo >= 0) {
        prop.Property.Flags = KSPROPERTY_TYPE_SET;
        prop.Value = setTo;
        prop.Flags = KSPROPERTY_CAMERACONTROL_FLAGS_MANUAL;
        ks->KsProperty(&prop.Property, sizeof(prop), &prop, sizeof(prop), &returned);
    }
    prop.Property.Flags = KSPROPERTY_TYPE_GET;
    if (FAILED(ks->KsProperty(&prop.Property, sizeof(prop), &prop, sizeof(prop), &returned))) return false;
    *value = prop.Value;
    return true;
}

// KSPROPERTY_CAMERACONTROL_EXPOSURE: log2 seconds when manual (e.g. -7 = 7.8 ms).
// `setTo` = INT_MIN leaves it, INT_MAX selects auto.
bool exposure(IMFMediaSource* source, LONG setTo, LONG* value, bool* isAuto) {
    ComPtr<IKsControl> ks;
    if (FAILED(source->QueryInterface(IID_PPV_ARGS(&ks)))) return false;
    KSPROPERTY_CAMERACONTROL_S prop{};
    prop.Property.Set = PROPSETID_VIDCAP_CAMERACONTROL;
    prop.Property.Id = KSPROPERTY_CAMERACONTROL_EXPOSURE;
    ULONG returned = 0;
    if (setTo != INT_MIN) {
        prop.Property.Flags = KSPROPERTY_TYPE_SET;
        prop.Flags = setTo == INT_MAX ? KSPROPERTY_CAMERACONTROL_FLAGS_AUTO : KSPROPERTY_CAMERACONTROL_FLAGS_MANUAL;
        prop.Value = setTo == INT_MAX ? 0 : setTo;
        if (setTo == INT_MAX) {
            // Keep the current value when switching to auto.
            KSPROPERTY_CAMERACONTROL_S current = prop;
            current.Property.Flags = KSPROPERTY_TYPE_GET;
            if (SUCCEEDED(ks->KsProperty(&current.Property, sizeof(current), &current, sizeof(current), &returned))) {
                prop.Value = current.Value;
            }
        }
        if (FAILED(ks->KsProperty(&prop.Property, sizeof(prop), &prop, sizeof(prop), &returned))) return false;
    }
    prop.Property.Flags = KSPROPERTY_TYPE_GET;
    if (FAILED(ks->KsProperty(&prop.Property, sizeof(prop), &prop, sizeof(prop), &returned))) return false;
    *value = prop.Value;
    *isAuto = (prop.Flags & KSPROPERTY_CAMERACONTROL_FLAGS_AUTO) != 0;
    return true;
}

int listModes(IMFMediaSource* source) {
    auto handler = typeHandler(source);
    if (!handler) return fail(L"media type handler", E_FAIL);
    DWORD count = 0;
    handler->GetMediaTypeCount(&count);
    std::wprintf(L"Native media types (%lu):\n", count);
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IMFMediaType> type;
        handler->GetMediaTypeByIndex(i, &type);
        const Mode m = describe(type.Get());
        std::wprintf(L"  [%2lu] %-5s %4ux%-4u @ %6.2f fps\n", i, subtypeName(m.subtype), m.width, m.height, m.fps());
    }
    LONG priority = -1;
    if (exposurePriority(source, &priority, -1)) {
        std::wprintf(L"Auto-exposure priority: %ld\n", priority);
    } else {
        std::wprintf(L"Auto-exposure priority: not exposed\n");
    }
    return 0;
}

// Logs the transforms the source reader inserted for the video stream.
void logTransforms(IMFSourceReader* reader) {
    ComPtr<IMFSourceReaderEx> ex;
    if (FAILED(reader->QueryInterface(IID_PPV_ARGS(&ex)))) return;
    for (DWORD i = 0;; ++i) {
        GUID category{};
        ComPtr<IMFTransform> transform;
        if (FAILED(ex->GetTransformForStream(kVideoStream, i, &category, &transform))) break;
        ComPtr<IMFAttributes> attributes;
        wchar_t name[256] = L"(unnamed)";
        bool hardware = false;
        if (SUCCEEDED(transform->GetAttributes(&attributes)) && attributes) {
            attributes->GetString(MFT_FRIENDLY_NAME_Attribute, name, 256, nullptr);
            UINT32 length = 0;
            hardware = SUCCEEDED(attributes->GetStringLength(MFT_ENUM_HARDWARE_URL_Attribute, &length));
        }
        std::wprintf(L"Transform %lu: %s%s\n", i, name, hardware ? L" [hardware]" : L"");
    }
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    bool list = false;
    std::wstring path = L"mf";
    Mode wanted;
    int seconds = 30;
    LONG setPriority = -1;
    LONG setExposure = INT_MIN;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"--list") list = true;
        else if (arg == L"--path" && i + 1 < argc) path = argv[++i];
        else if (arg == L"--seconds" && i + 1 < argc) seconds = _wtoi(argv[++i]);
        else if (arg == L"--exposure-priority" && i + 1 < argc) setPriority = _wtoi(argv[++i]);
        else if (arg == L"--exposure" && i + 1 < argc) {
            const std::wstring v = argv[++i];
            setExposure = v == L"auto" ? INT_MAX : _wtoi(v.c_str());
        }
        else if (arg == L"--mode" && i + 1 < argc) {
            double fps = 0;
            if (swscanf_s(argv[++i], L"%ux%u@%lf", &wanted.width, &wanted.height, &fps) == 3) {
                wanted.num = static_cast<UINT32>(std::lround(fps));
            }
        }
    }

    if (HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED); FAILED(hr)) return fail(L"CoInitializeEx", hr);
    if (HRESULT hr = ::MFStartup(MF_VERSION); FAILED(hr)) return fail(L"MFStartup", hr);
    ComPtr<IMFMediaSource> source = openBrio();
    if (!source) return fail(L"no Brio found", E_FAIL);
    {
        LONG value = 0;
        bool isAuto = false;
        if (exposure(source.Get(), setExposure, &value, &isAuto)) {
            std::wprintf(L"Exposure: %s, value %ld\n", isAuto ? L"auto" : L"manual", value);
        }
    }
    if (list) return listModes(source.Get());
    if (path == L"idle") {
        source->Shutdown();
        SystemCpu start;
        start.sample();
        const double begin = nowMs();
        ::Sleep(static_cast<DWORD>(seconds) * 1000);
        SystemCpu end;
        end.sample();
        std::wprintf(L"RESULT path=idle system=%.2f cores\n", end.busyCoresSince(start, (nowMs() - begin) / 1000.0));
        return 0;
    }
    if (wanted.width == 0 || wanted.num == 0) return fail(L"--mode WxH@fps required", E_INVALIDARG);

    LONG priority = -1;
    if (exposurePriority(source.Get(), &priority, setPriority)) {
        std::wprintf(L"Auto-exposure priority: %ld\n", priority);
    }

    // Select the camera's native type on the source itself, so the reader cannot
    // renegotiate to a different native format.
    const bool nativePath = path == L"native";
    auto handler = typeHandler(source.Get());
    ComPtr<IMFMediaType> native;
    DWORD typeCount = 0;
    handler->GetMediaTypeCount(&typeCount);
    for (DWORD i = 0; i < typeCount && !native; ++i) {
        ComPtr<IMFMediaType> type;
        handler->GetMediaTypeByIndex(i, &type);
        const Mode m = describe(type.Get());
        const bool subtypeOk = nativePath ? (m.subtype == MFVideoFormat_NV12 || m.subtype == MFVideoFormat_YUY2)
                                          : m.subtype == MFVideoFormat_MJPG;
        if (subtypeOk && m.width == wanted.width && m.height == wanted.height &&
            std::abs(m.fps() - static_cast<double>(wanted.num)) < 0.5) {
            native = type;
        }
    }
    if (!native) return fail(L"mode not offered for this path", MF_E_INVALIDMEDIATYPE);
    const Mode nativeMode = describe(native.Get());
    if (HRESULT hr = handler->SetCurrentMediaType(native.Get()); FAILED(hr)) return fail(L"set native type", hr);

    ComPtr<IMFAttributes> attributes;
    ::MFCreateAttributes(&attributes, 4);
    ComPtr<ID3D11Device> device;
    ComPtr<IMFDXGIDeviceManager> manager;
    if (path == L"mf-hw") {
        UINT token = 0;
        HRESULT hr = ::D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                         D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
                                         0, D3D11_SDK_VERSION, &device, nullptr, nullptr);
        if (FAILED(hr)) return fail(L"D3D11CreateDevice", hr);
        ComPtr<ID3D10Multithread> multithread;
        if (SUCCEEDED(device.As(&multithread))) multithread->SetMultithreadProtected(TRUE);
        if (FAILED(hr = ::MFCreateDXGIDeviceManager(&token, &manager))) return fail(L"MFCreateDXGIDeviceManager", hr);
        if (FAILED(hr = manager->ResetDevice(device.Get(), token))) return fail(L"ResetDevice", hr);
        attributes->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, manager.Get());
        attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        attributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    } else if (path == L"mf") {
        attributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    }

    ComPtr<IMFSourceReader> reader;
    if (HRESULT hr = ::MFCreateSourceReaderFromMediaSource(source.Get(), attributes.Get(), &reader); FAILED(hr)) {
        return fail(L"MFCreateSourceReaderFromMediaSource", hr);
    }
    if (path == L"mf" || path == L"mf-hw") {
        ComPtr<IMFMediaType> output;
        ::MFCreateMediaType(&output);
        output->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        output->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        ::MFSetAttributeSize(output.Get(), MF_MT_FRAME_SIZE, nativeMode.width, nativeMode.height);
        ::MFSetAttributeRatio(output.Get(), MF_MT_FRAME_RATE, nativeMode.num, nativeMode.den);
        if (HRESULT hr = reader->SetCurrentMediaType(kVideoStream, nullptr, output.Get()); FAILED(hr)) {
            return fail(L"set NV12 output", hr);
        }
    }
    ComPtr<IMFMediaType> currentNative;
    reader->GetNativeMediaType(kVideoStream, static_cast<DWORD>(MF_SOURCE_READER_CURRENT_TYPE_INDEX), &currentNative);
    const Mode used = describe(currentNative.Get());
    std::wprintf(L"Path %s: native %s %ux%u @ %.2f\n", path.c_str(), subtypeName(used.subtype), used.width,
                 used.height, used.fps());
    logTransforms(reader.Get());

    tjhandle turbo = path == L"turbo" ? tj3Init(TJINIT_DECOMPRESS) : nullptr;
    std::vector<unsigned char> yuv;

    const double periodMs = 1000.0 * nativeMode.den / nativeMode.num;
    std::vector<double> decodeMs;
    std::uint64_t frames = 0, timestampGaps = 0, arrivalGaps = 0, decodeErrors = 0, ticks = 0;
    double maxTimestampGapMs = 0, maxArrivalGapMs = 0;
    LONGLONG lastTimestamp = -1;
    double lastArrival = -1;

    // Warm-up (exposure settles, decoder spins up), then measure.
    for (int i = 0; i < 30; ++i) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        reader->ReadSample(kVideoStream, 0, nullptr, &flags, nullptr, &sample);
    }
    const double cpuStart = processCpuSeconds();
    SystemCpu systemStart;
    systemStart.sample();
    const double begin = nowMs();
    double nextProgress = begin + 60'000.0;

    while (nowMs() - begin < seconds * 1000.0) {
        DWORD flags = 0;
        LONGLONG timestamp = 0;
        ComPtr<IMFSample> sample;
        HRESULT hr = reader->ReadSample(kVideoStream, 0, nullptr, &flags, &timestamp, &sample);
        if (FAILED(hr)) return fail(L"ReadSample", hr);
        if (flags & MF_SOURCE_READERF_STREAMTICK) ++ticks;
        if (!sample) continue;
        const double arrival = nowMs();
        ++frames;

        if (lastTimestamp >= 0) {
            const double gap = static_cast<double>(timestamp - lastTimestamp) / 10'000.0;
            maxTimestampGapMs = std::max(maxTimestampGapMs, gap);
            if (gap > 2 * periodMs) ++timestampGaps;
        }
        if (lastArrival >= 0) {
            const double gap = arrival - lastArrival;
            maxArrivalGapMs = std::max(maxArrivalGapMs, gap);
            if (gap > 2 * periodMs) ++arrivalGaps;
        }
        lastTimestamp = timestamp;
        lastArrival = arrival;

        if (turbo != nullptr) {
            ComPtr<IMFMediaBuffer> buffer;
            BYTE* data = nullptr;
            DWORD length = 0;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buffer)) &&
                SUCCEEDED(buffer->Lock(&data, nullptr, &length))) {
                const double t0 = nowMs();
                bool ok = tj3DecompressHeader(turbo, data, length) == 0;
                if (ok) {
                    const int w = tj3Get(turbo, TJPARAM_JPEGWIDTH), h = tj3Get(turbo, TJPARAM_JPEGHEIGHT);
                    const int subsampling = tj3Get(turbo, TJPARAM_SUBSAMP);
                    const size_t size = tj3YUVBufSize(w, 1, h, subsampling);
                    if (yuv.size() < size) yuv.resize(size);
                    ok = tj3DecompressToYUV8(turbo, data, length, yuv.data(), 1) == 0;
                }
                decodeMs.push_back(nowMs() - t0);
                if (!ok) ++decodeErrors;
                buffer->Unlock();
            }
        }
        if (arrival >= nextProgress) {
            std::wprintf(L"  t=%.0fs frames=%llu ts_gaps=%llu\n", (arrival - begin) / 1000.0, frames, timestampGaps);
            std::fflush(stdout);
            nextProgress += 60'000.0;
        }
    }
    const double wallS = (nowMs() - begin) / 1000.0;
    const double cpuCores = (processCpuSeconds() - cpuStart) / wallS;
    SystemCpu systemEnd;
    systemEnd.sample();
    const double systemCores = systemEnd.busyCoresSince(systemStart, wallS);

    std::wprintf(L"\nRESULT path=%s mode=%s %ux%u@%.0f frames=%llu fps=%.2f process=%.2f cores system=%.2f cores\n",
                 path.c_str(), subtypeName(used.subtype), used.width, used.height, used.fps(), frames, frames / wallS,
                 cpuCores, systemCores);
    std::wprintf(L"       timestamp gaps>2T=%llu (max %.1f ms)  arrival gaps>2T=%llu (max %.1f ms)  stream_ticks=%llu\n",
                 timestampGaps, maxTimestampGapMs, arrivalGaps, maxArrivalGapMs, ticks);
    if (!decodeMs.empty()) {
        std::sort(decodeMs.begin(), decodeMs.end());
        std::wprintf(L"       turbo decode ms p50=%.2f p99=%.2f max=%.2f errors=%llu\n",
                     decodeMs[decodeMs.size() / 2], decodeMs[decodeMs.size() * 99 / 100], decodeMs.back(),
                     decodeErrors);
    }
    if (exposurePriority(source.Get(), &priority, -1)) std::wprintf(L"       auto-exposure priority: %ld\n", priority);

    if (turbo != nullptr) tj3Destroy(turbo);
    reader.Reset();
    source->Shutdown();
    ::MFShutdown();
    ::CoUninitialize();
    return 0;
}
