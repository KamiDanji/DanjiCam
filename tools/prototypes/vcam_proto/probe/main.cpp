// P4/P3 prototype (throwaway): opens "Danji Cam" like a camera app, lists the
// offered media types, reads frames and reports rate, timing and drops (from
// the frame counter encoded in the test pattern).
//   danji_vcam_probe [--type N] [--seconds S]
#include "proto_shared.h"
#include "test_pattern.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

constexpr DWORD kVideoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

namespace {

int fail(const wchar_t* what, HRESULT hr) {
    std::wprintf(L"FAILED: %s (hr=0x%08X)\n", what, static_cast<unsigned>(hr));
    return 1;
}

std::wstring describe(IMFMediaType* type) {
    GUID subtype{};
    UINT32 w = 0, h = 0, num = 0, den = 1;
    type->GetGUID(MF_MT_SUBTYPE, &subtype);
    ::MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &w, &h);
    ::MFGetAttributeRatio(type, MF_MT_FRAME_RATE, &num, &den);
    const wchar_t* name = subtype == MFVideoFormat_NV12    ? L"NV12"
                          : subtype == MFVideoFormat_RGB32 ? L"RGB32"
                          : subtype == MFVideoFormat_YUY2  ? L"YUY2"
                          : subtype == MFVideoFormat_MJPG  ? L"MJPG"
                                                           : L"other";
    wchar_t text[96];
    swprintf_s(text, L"%s %ux%u @ %.2f fps", name, w, h, den ? static_cast<double>(num) / den : 0.0);
    return text;
}

// Decodes the frame number (row 0) and the producer's stamp (row 1).
bool decodeFrame(IMFSample* sample, bool nv12, UINT32 width, std::uint32_t* counter, std::uint32_t* stamp) {
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) return false;
    ComPtr<IMF2DBuffer> buffer2d;
    BYTE* scan0 = nullptr;
    LONG pitch = 0;
    BYTE* data = nullptr;
    DWORD length = 0;
    const bool is2d = SUCCEEDED(buffer.As(&buffer2d)) && SUCCEEDED(buffer2d->Lock2D(&scan0, &pitch));
    if (!is2d) {
        if (FAILED(buffer->Lock(&data, nullptr, &length))) return false;
        scan0 = data;
        pitch = static_cast<LONG>(nv12 ? width : width * 4);  // tightly packed
    }
    *counter = p4::decodePatternRow(scan0, pitch, nv12, 0);
    *stamp = p4::decodePatternRow(scan0, pitch, nv12, 1);
    if (is2d) buffer2d->Unlock2D(); else buffer->Unlock();
    return true;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    int typeIndex = 0;
    int seconds = 10;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--type") == 0 && i + 1 < argc) typeIndex = _wtoi(argv[++i]);
        if (std::wcscmp(argv[i], L"--seconds") == 0 && i + 1 < argc) seconds = _wtoi(argv[++i]);
    }

    if (HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED); FAILED(hr)) return fail(L"CoInitializeEx", hr);
    if (HRESULT hr = ::MFStartup(MF_VERSION); FAILED(hr)) return fail(L"MFStartup", hr);

    ComPtr<IMFAttributes> query;
    ::MFCreateAttributes(&query, 1);
    query->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    if (HRESULT hr = ::MFEnumDeviceSources(query.Get(), &devices, &count); FAILED(hr)) {
        return fail(L"MFEnumDeviceSources", hr);
    }

    ComPtr<IMFActivate> target;
    std::wprintf(L"Video capture devices (%u):\n", count);
    for (UINT32 i = 0; i < count; ++i) {
        wchar_t* name = nullptr;
        UINT32 length = 0;
        devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &length);
        std::wprintf(L"  - %s\n", name ? name : L"?");
        // Windows appends " (Windows Virtual Camera)" to the friendly name.
        if (name && std::wcsncmp(name, p4::kFriendlyName, std::wcslen(p4::kFriendlyName)) == 0) target = devices[i];
        ::CoTaskMemFree(name);
        devices[i]->Release();
    }
    ::CoTaskMemFree(devices);
    if (!target) {
        std::wprintf(L"\"%s\" not found. Is danji_vcam_producer running?\n", p4::kFriendlyName);
        return 2;
    }

    ComPtr<IMFMediaSource> source;
    if (HRESULT hr = target->ActivateObject(IID_PPV_ARGS(&source)); FAILED(hr)) return fail(L"ActivateObject", hr);
    ComPtr<IMFSourceReader> reader;
    if (HRESULT hr = ::MFCreateSourceReaderFromMediaSource(source.Get(), nullptr, &reader); FAILED(hr)) {
        return fail(L"MFCreateSourceReaderFromMediaSource", hr);
    }

    std::wprintf(L"Offered media types:\n");
    ComPtr<IMFMediaType> chosen;
    for (DWORD i = 0;; ++i) {
        ComPtr<IMFMediaType> type;
        if (FAILED(reader->GetNativeMediaType(kVideoStream, i, &type))) break;
        std::wprintf(L"  [%lu] %s\n", i, describe(type.Get()).c_str());
        if (static_cast<int>(i) == typeIndex) chosen = type;
    }
    if (!chosen) return fail(L"requested --type index not offered", E_INVALIDARG);
    if (HRESULT hr = reader->SetCurrentMediaType(kVideoStream, nullptr, chosen.Get());
        FAILED(hr)) {
        return fail(L"SetCurrentMediaType", hr);
    }
    GUID subtype{};
    chosen->GetGUID(MF_MT_SUBTYPE, &subtype);
    const bool nv12 = subtype == MFVideoFormat_NV12;
    UINT32 width = 0, height = 0;
    ::MFGetAttributeSize(chosen.Get(), MF_MT_FRAME_SIZE, &width, &height);
    std::wprintf(L"Reading %s for %d s...\n", describe(chosen.Get()).c_str(), seconds);

    LARGE_INTEGER frequency, begin, now;
    ::QueryPerformanceFrequency(&frequency);
    ::QueryPerformanceCounter(&begin);
    std::vector<double> intervalsMs;
    double last = -1;
    std::uint64_t frames = 0, dropped = 0, gaps = 0, offline = 0, restarts = 0;
    std::uint32_t previous = 0;
    bool havePrevious = false;
    std::vector<double> latencyMs;
    double nextProgressMs = 60'000.0;

    for (;;) {
        ::QueryPerformanceCounter(&now);
        const double t = static_cast<double>(now.QuadPart - begin.QuadPart) * 1000.0 / frequency.QuadPart;
        if (t > seconds * 1000.0) break;

        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        HRESULT hr = reader->ReadSample(kVideoStream, 0, nullptr, &flags, nullptr, &sample);
        if (FAILED(hr)) return fail(L"ReadSample", hr);
        if (flags & MF_SOURCE_READERF_STREAMTICK) ++gaps;
        if (!sample) continue;

        ::QueryPerformanceCounter(&now);
        const double arrival = static_cast<double>(now.QuadPart - begin.QuadPart) * 1000.0 / frequency.QuadPart;
        if (last >= 0) intervalsMs.push_back(arrival - last);
        last = arrival;
        ++frames;

        std::uint32_t counter = 0, stamp = 0;
        const std::uint32_t arrival10us = static_cast<std::uint32_t>(p4::nowUs() / 10);
        if (decodeFrame(sample.Get(), nv12, width, &counter, &stamp)) {
            if (counter == 0) {
                ++offline;  // offline frame: no counters
                havePrevious = false;
            } else {
                if (havePrevious && counter > previous + 1) dropped += counter - previous - 1;
                if (havePrevious && counter < previous) ++restarts;
                previous = counter;
                havePrevious = true;
                const std::uint32_t age10us = arrival10us - stamp;  // modulo 2^32
                if (age10us < 100'000) latencyMs.push_back(age10us / 100.0);
            }
        }
        if (arrival >= nextProgressMs) {
            std::wprintf(L"  t=%.0fs frames=%llu dropped=%llu offline=%llu\n", arrival / 1000.0, frames, dropped, offline);
            std::fflush(stdout);
            nextProgressMs += 60'000.0;
        }
    }

    std::sort(intervalsMs.begin(), intervalsMs.end());
    const auto pct = [&](double p) {
        return intervalsMs.empty() ? 0.0 : intervalsMs[static_cast<std::size_t>(p * (intervalsMs.size() - 1))];
    };
    const double fps = frames / static_cast<double>(seconds);
    std::wprintf(L"\nRESULT frames=%llu fps=%.2f dropped=%llu (%.3f%%) stream_ticks=%llu\n", frames, fps,
                 dropped, frames ? 100.0 * dropped / (frames + dropped) : 0.0, gaps);
    std::wprintf(L"       interval ms: p50=%.2f p99=%.2f max=%.2f\n", pct(0.5), pct(0.99), pct(1.0));
    std::sort(latencyMs.begin(), latencyMs.end());
    const auto lat = [&](double q) {
        return latencyMs.empty() ? 0.0 : latencyMs[static_cast<std::size_t>(q * (latencyMs.size() - 1))];
    };
    std::wprintf(L"       end-to-end latency ms (producer publish -> app): p50=%.2f p99=%.2f max=%.2f\n", lat(0.5),
                 lat(0.99), lat(1.0));
    std::wprintf(L"       offline frames=%llu producer restarts=%llu\n", offline, restarts);
    p4::log(L"probe", L"%s frames=%llu fps=%.2f dropped=%llu offline=%llu interval p99=%.2fms latency p50=%.2f p99=%.2f max=%.2fms",
            describe(chosen.Get()).c_str(), frames, fps, dropped, offline, pct(0.99), lat(0.5), lat(0.99), lat(1.0));

    source->Shutdown();
    reader.Reset();
    ::MFShutdown();
    ::CoUninitialize();
    return frames > 0 ? 0 : 1;
}
