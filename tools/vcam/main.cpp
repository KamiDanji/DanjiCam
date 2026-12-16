// danji_vcam_tool: the "Danji Cam" virtual camera from the command line (M4.5).
//   status                 is the source registered, and is the camera listed?
//   remove [--clsid {..}]  unlist a System-lifetime camera (ours, or the P3/P4 prototype's)
//   probe [--seconds N] [--type I]
//                          open "Danji Cam" like any camera app and report what arrives
// Used by tools/vcam/register.ps1 and for the M4.6 checks.
#include <danji/vcam/virtual_camera.h>
#include <danji/vcam/virtual_camera_ids.h>

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

int fail(const wchar_t* what, HRESULT hr) {
    std::fwprintf(stderr, L"%s failed: 0x%08X\n", what, static_cast<unsigned>(hr));
    return 1;
}

// The listed "Danji Cam (Windows Virtual Camera)" device, if any.
ComPtr<IMFActivate> findCamera(std::wstring* name) {
    ComPtr<IMFAttributes> query;
    ::MFCreateAttributes(&query, 1);
    query->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devices = nullptr;
    UINT32        count = 0;
    ComPtr<IMFActivate> found;
    if (SUCCEEDED(::MFEnumDeviceSources(query.Get(), &devices, &count))) {
        for (UINT32 i = 0; i < count; ++i) {
            wchar_t* friendly = nullptr;
            UINT32   length = 0;
            devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &friendly, &length);
            if (!found && friendly && std::wcsncmp(friendly, danji::vcam::kFriendlyName, std::wcslen(danji::vcam::kFriendlyName)) == 0) {
                found = devices[i];
                if (name) *name = friendly;
            }
            ::CoTaskMemFree(friendly);
            devices[i]->Release();
        }
        ::CoTaskMemFree(devices);
    }
    return found;
}

int status() {
    const std::wstring dll = danji::vcam::registeredSourcePath();
    std::wprintf(L"source: %s\n", dll.empty() ? L"not registered" : dll.c_str());
    std::wstring name;
    const bool   listed = findCamera(&name) != nullptr;
    std::wprintf(L"camera: %s\n", listed ? name.c_str() : L"not listed");
    return dll.empty() ? 2 : 0;
}

int probe(int seconds, DWORD typeIndex) {
    std::wstring        name;
    ComPtr<IMFActivate> device = findCamera(&name);
    if (!device) {
        std::wprintf(L"\"Danji Cam\" is not listed. Start Danji Cam once after registering the source.\n");
        return 2;
    }
    ComPtr<IMFMediaSource> source;
    if (HRESULT hr = device->ActivateObject(IID_PPV_ARGS(&source)); FAILED(hr)) return fail(L"ActivateObject", hr);
    ComPtr<IMFSourceReader> reader;
    if (HRESULT hr = ::MFCreateSourceReaderFromMediaSource(source.Get(), nullptr, &reader); FAILED(hr)) {
        return fail(L"MFCreateSourceReaderFromMediaSource", hr);
    }
    constexpr DWORD      kStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    ComPtr<IMFMediaType> type;
    if (HRESULT hr = reader->GetNativeMediaType(kStream, typeIndex, &type); FAILED(hr)) return fail(L"media type", hr);
    if (HRESULT hr = reader->SetCurrentMediaType(kStream, nullptr, type.Get()); FAILED(hr)) return fail(L"SetCurrentMediaType", hr);
    GUID   subtype{};
    UINT32 w = 0, h = 0, num = 0, den = 1;
    type->GetGUID(MF_MT_SUBTYPE, &subtype);
    ::MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h);
    ::MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &num, &den);
    const bool nv12 = subtype == MFVideoFormat_NV12;
    std::wprintf(L"%s: %s %ux%u at %u/%u fps, reading %d s\n", name.c_str(), nv12 ? L"NV12" : L"RGB32", w, h, num, den,
                 seconds);

    using clock = std::chrono::steady_clock;
    const auto        start = clock::now();
    std::vector<double> intervals;
    auto              last = start;
    int               frames = 0;
    double            centre = 0;
    while (clock::now() - start < std::chrono::seconds(seconds)) {
        DWORD             flags = 0;
        LONGLONG          time = 0;
        ComPtr<IMFSample> sample;
        if (HRESULT hr = reader->ReadSample(kStream, 0, nullptr, &flags, &time, &sample); FAILED(hr)) {
            return fail(L"ReadSample", hr);
        }
        if (!sample) continue;
        const auto now = clock::now();
        if (frames > 0) intervals.push_back(std::chrono::duration<double, std::milli>(now - last).count());
        last = now;
        ++frames;
        ComPtr<IMFMediaBuffer> buffer;
        sample->ConvertToContiguousBuffer(&buffer);
        BYTE* data = nullptr;
        DWORD length = 0;
        if (SUCCEEDED(buffer->Lock(&data, nullptr, &length))) {
            const std::size_t at = nv12 ? static_cast<std::size_t>(h / 2) * w + w / 2 : (static_cast<std::size_t>(h / 2) * w + w / 2) * 4 + 1;
            if (at < length) centre = data[at];
            buffer->Unlock();
        }
    }
    std::sort(intervals.begin(), intervals.end());
    const double elapsed = std::chrono::duration<double>(clock::now() - start).count();
    auto pct = [&](double p) { return intervals.empty() ? 0.0 : intervals[static_cast<std::size_t>(p * (intervals.size() - 1))]; };
    std::wprintf(L"%d frames, %.1f fps; interval p50 %.1f ms, p99 %.1f ms, max %.1f ms; centre %s %.0f\n", frames,
                 frames / elapsed, pct(0.5), pct(0.99), pct(1.0), nv12 ? L"luma" : L"green", centre);
    source->Shutdown();
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::wprintf(L"usage: danji_vcam_tool status | remove [--clsid {...}] | probe [--seconds N] [--type I]\n");
        return 2;
    }
    if (FAILED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED)) || FAILED(::MFStartup(MF_VERSION))) return 1;
    const std::wstring command = argv[1];
    std::wstring       clsid;
    int                seconds = 10;
    DWORD              type = 0;
    for (int i = 2; i + 1 < argc; i += 2) {
        if (std::wcscmp(argv[i], L"--clsid") == 0) clsid = argv[i + 1];
        if (std::wcscmp(argv[i], L"--seconds") == 0) seconds = _wtoi(argv[i + 1]);
        if (std::wcscmp(argv[i], L"--type") == 0) type = static_cast<DWORD>(_wtoi(argv[i + 1]));
    }
    int code = 2;
    if (command == L"status") {
        code = status();
    } else if (command == L"remove") {
        const auto removed = danji::vcam::VirtualCamera::remove(clsid);
        std::wprintf(L"remove %s: %S\n", clsid.empty() ? danji::vcam::kSourceClsid : clsid.c_str(),
                     removed ? "done" : removed.error().message.c_str());
        code = removed ? 0 : 1;
    } else if (command == L"probe") {
        code = probe(seconds, type);
    }
    ::MFShutdown();
    ::CoUninitialize();
    return code;
}
