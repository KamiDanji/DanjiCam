// P3 prototype (throwaway): the "app" side. Creates the transport section and
// the "Danji Cam" virtual camera, then publishes test-pattern frames in the
// format the consumer negotiated, at its frame rate, and prints transport stats.
//   danji_vcam_producer [--seconds N] [--stats S] [--no-camera] [--lifetime session|system]
//                       [--d3d-aware]   sets MF_SA_D3D11_AWARE on the camera (experiment)
//   danji_vcam_producer --remove     removes a System-lifetime camera, then exits
#include "proto_shared.h"
#include "test_pattern.h"
#include "transport_protocol.h"

#include <mfapi.h>
#include <mfvirtualcamera.h>
#include <sddl.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iostream>
#include <string>
#include <thread>

using Microsoft::WRL::ComPtr;
namespace tp = danji::vcam::transport;

namespace {

void prepareLogFolder() {
    ::CreateDirectoryW(L"C:\\ProgramData\\DanjiCam", nullptr);
    ::CreateDirectoryW(p4::kLogDir, nullptr);
}

std::wstring registeredDllPath() {
    const std::wstring key = std::wstring(L"Software\\Classes\\CLSID\\") + p4::kSourceClsidString +
                             L"\\InprocServer32";
    wchar_t value[MAX_PATH] = {};
    DWORD size = sizeof(value);
    if (::RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, value, &size) !=
        ERROR_SUCCESS) {
        return {};
    }
    return value;
}

void say(const wchar_t* format, ...) {
    wchar_t text[1024];
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(text, _TRUNCATE, format, args);
    va_end(args);
    std::wprintf(L"%s\n", text);
    std::fflush(stdout);
    p4::log(L"producer", L"%s", text);
}

const wchar_t* formatName(tp::PixelFormat f) { return f == tp::PixelFormat::NV12 ? L"NV12" : L"RGB32"; }

// ---- Transport writer -------------------------------------------------------
class TransportWriter {
public:
    bool open() {
        // SYSTEM, LocalService (the Frame Server source), admins, interactive users.
        // Production: the user's own SID instead of IU.
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(
                L"D:P(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;BA)(A;;GA;;;IU)", SDDL_REVISION_1, &sd, nullptr)) {
            return false;
        }
        SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};
        wchar_t name[96];
        swprintf_s(name, L"Local\\%s", tp::kSectionName);
        section_ = ::CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE,
                                        static_cast<DWORD>(tp::kSectionBytes >> 32),
                                        static_cast<DWORD>(tp::kSectionBytes), name);
        const bool existed = ::GetLastError() == ERROR_ALREADY_EXISTS;
        swprintf_s(name, L"Local\\%s", tp::kFrameEventName);
        event_ = ::CreateEventW(&sa, FALSE, FALSE, name);
        ::LocalFree(sd);
        if (section_ == nullptr || event_ == nullptr) return false;
        view_ = ::MapViewOfFile(section_, FILE_MAP_WRITE, 0, 0, 0);
        if (view_ == nullptr) return false;
        block_ = static_cast<tp::ControlBlock*>(view_);

        // A source still holding the section from an earlier run keeps it alive:
        // keep its consumer status (the negotiated format) and continue the
        // sequence so its "newer than last delivered" check keeps working.
        if (existed && tp::validateLayout(*block_, tp::kSectionBytes)) {
            seq_ = block_->producer.latestSeq.load();
            say(L"transport: reusing the section held by the source (last seq %llu)", seq_);
        } else {
            std::memset(view_, 0, tp::kHeaderBytes);
            block_->magic = tp::kMagic;
            block_->version = tp::kVersion;
            block_->headerBytes = tp::kHeaderBytes;
            block_->slotCount = tp::kSlotCount;
            block_->slotStride = tp::kSlotStride;
            block_->sectionBytes = tp::kSectionBytes;
        }
        for (auto& slot : block_->slots) {
            const std::uint64_t lock = slot.lock.load();
            if (lock & 1U) slot.lock.store(lock + 1);  // a previous producer died mid-write
        }
        block_->producer.producerPid.store(::GetCurrentProcessId());
        return true;
    }

    ~TransportWriter() {
        if (view_ != nullptr) ::UnmapViewOfFile(view_);
        if (section_ != nullptr) ::CloseHandle(section_);
        if (event_ != nullptr) ::CloseHandle(event_);
    }

    void publish(const p4::TestPattern& pattern, tp::PixelFormat format, std::uint32_t width,
                 std::uint32_t height) {
        const std::uint32_t slotIndex = (block_->producer.latestSlot.load() + 1) % tp::kSlotCount;
        tp::SlotHeader& slot = block_->slots[slotIndex];
        const std::uint64_t lock = slot.lock.load(std::memory_order_relaxed);
        slot.lock.store(lock + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);

        const std::uint64_t seq = ++seq_;
        const std::uint64_t stampUs = p4::nowUs();
        const std::uint32_t pitch = format == tp::PixelFormat::NV12 ? width : width * 4;
        pattern.render(seq, static_cast<std::uint32_t>(stampUs / 10), reinterpret_cast<BYTE*>(tp::slotData(view_, slotIndex)),
                       static_cast<LONG>(pitch));
        slot.seq.store(seq, std::memory_order_relaxed);
        slot.publishUs.store(stampUs, std::memory_order_relaxed);
        slot.pixelFormat.store(static_cast<std::uint32_t>(format), std::memory_order_relaxed);
        slot.width.store(width, std::memory_order_relaxed);
        slot.height.store(height, std::memory_order_relaxed);
        slot.pitch.store(pitch, std::memory_order_relaxed);
        slot.bytes.store(tp::frameBytes(format, width, height), std::memory_order_relaxed);
        slot.lock.store(lock + 2, std::memory_order_release);

        block_->producer.latestSlot.store(slotIndex, std::memory_order_release);
        block_->producer.latestSeq.store(seq, std::memory_order_release);
        heartbeat();
        ::SetEvent(event_);
    }

    void heartbeat() { block_->producer.heartbeatUs.store(p4::nowUs(), std::memory_order_release); }
    [[nodiscard]] tp::ControlBlock& block() { return *block_; }
    [[nodiscard]] std::uint64_t seq() const { return seq_; }

private:
    HANDLE             section_ = nullptr;
    HANDLE             event_ = nullptr;
    void*              view_ = nullptr;
    tp::ControlBlock*  block_ = nullptr;
    std::uint64_t      seq_ = 0;
};

// ---- Producer loop ------------------------------------------------------------
struct Negotiated {
    tp::PixelFormat format = tp::PixelFormat::NV12;
    std::uint32_t   width = 1920;
    std::uint32_t   height = 1080;
    std::uint32_t   fpsNumerator = 60;
    std::uint32_t   fpsDenominator = 1;
};

void produce(TransportWriter& writer, const std::atomic<bool>& stop, int statsSeconds) {
    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    Negotiated current;
    p4::TestPattern pattern;
    auto configure = [&] {
        p4::FrameFormat f;
        f.subtype = current.format == tp::PixelFormat::NV12 ? MFVideoFormat_NV12 : MFVideoFormat_RGB32;
        f.width = current.width;
        f.height = current.height;
        f.rateNumerator = current.fpsNumerator;
        f.rateDenominator = current.fpsDenominator;
        pattern.configure(f);
    };
    configure();

    std::uint32_t seenGeneration = 0;
    std::uint64_t periodUs = 1'000'000ULL * current.fpsDenominator / current.fpsNumerator;
    std::uint64_t next = p4::nowUs();
    std::uint64_t statsAt = next + static_cast<std::uint64_t>(statsSeconds) * 1'000'000ULL;
    std::uint64_t producedInWindow = 0, lateInWindow = 0;
    tp::ConsumerStatus& consumer = writer.block().consumer;
    std::uint64_t prevDelivered = consumer.framesDelivered.load(), prevSkipped = consumer.framesSkipped.load(),
                  prevRepeated = consumer.framesRepeated.load(), prevOffline = consumer.framesOffline.load(),
                  prevLatency = consumer.latencySumUs.load();

    while (!stop.load()) {
        // Follow the consumer's negotiated format.
        const std::uint32_t generation = consumer.requestGeneration.load(std::memory_order_acquire);
        if (generation != seenGeneration) {
            seenGeneration = generation;
            Negotiated wanted{static_cast<tp::PixelFormat>(consumer.pixelFormat.load()), consumer.width.load(),
                              consumer.height.load(), consumer.fpsNumerator.load(), consumer.fpsDenominator.load()};
            const bool streaming = consumer.streaming.load() != 0;
            if (streaming && tp::validateFrame(static_cast<std::uint32_t>(wanted.format), wanted.width, wanted.height,
                                               wanted.format == tp::PixelFormat::NV12 ? wanted.width : wanted.width * 4,
                                               tp::frameBytes(wanted.format, wanted.width, wanted.height)) &&
                wanted.fpsNumerator != 0 && wanted.fpsDenominator != 0) {
                current = wanted;
                configure();
                periodUs = 1'000'000ULL * current.fpsDenominator / current.fpsNumerator;
                say(L"negotiated: %s %ux%u @ %u/%u (source pid %u)", formatName(current.format), current.width,
                    current.height, current.fpsNumerator, current.fpsDenominator, consumer.sourcePid.load());
            } else {
                say(L"consumer %s", streaming ? L"sent an invalid format (ignored)" : L"stopped");
            }
        }

        // Pace to the negotiated rate; resync instead of bursting when late.
        std::uint64_t now = p4::nowUs();
        if (now < next) {
            LARGE_INTEGER due;
            due.QuadPart = -static_cast<LONGLONG>((next - now) * 10);
            ::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            ::WaitForSingleObject(timer, 1000);
        } else if (now - next > 2 * periodUs) {
            next = now;
            ++lateInWindow;
        }
        next += periodUs;
        writer.publish(pattern, current.format, current.width, current.height);
        ++producedInWindow;

        now = p4::nowUs();
        if (now >= statsAt) {
            const std::uint64_t delivered = consumer.framesDelivered.load(), skipped = consumer.framesSkipped.load(),
                                repeated = consumer.framesRepeated.load(), offline = consumer.framesOffline.load(),
                                latency = consumer.latencySumUs.load();
            const std::uint64_t dDelivered = delivered - prevDelivered;
            say(L"stats: produced=%llu late=%llu | source delivered=%llu skipped=%llu repeated=%llu offline=%llu "
                L"latency avg=%.2f ms max=%.2f ms | totals delivered=%llu skipped=%llu",
                producedInWindow, lateInWindow, dDelivered, skipped - prevSkipped, repeated - prevRepeated,
                offline - prevOffline, dDelivered ? (latency - prevLatency) / 1000.0 / dDelivered : 0.0,
                consumer.latencyMaxUs.load() / 1000.0, delivered, skipped);
            prevDelivered = delivered;
            prevSkipped = skipped;
            prevRepeated = repeated;
            prevOffline = offline;
            prevLatency = latency;
            producedInWindow = lateInWindow = 0;
            statsAt = now + static_cast<std::uint64_t>(statsSeconds) * 1'000'000ULL;
        }
    }
    if (timer != nullptr) ::CloseHandle(timer);
}

int fail(const wchar_t* what, HRESULT hr) {
    say(L"FAILED: %s (hr=0x%08X)", what, static_cast<unsigned>(hr));
    return 1;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    int seconds = 0;  // 0 = until Enter
    int statsSeconds = 10;
    bool createCamera = true;
    bool systemLifetime = false;
    bool removeOnly = false;
    bool d3dAware = false;
    for (int i = 1; i < argc; ++i) {
        if (std::wcscmp(argv[i], L"--seconds") == 0 && i + 1 < argc) seconds = _wtoi(argv[++i]);
        else if (std::wcscmp(argv[i], L"--stats") == 0 && i + 1 < argc) statsSeconds = std::max(1, _wtoi(argv[++i]));
        else if (std::wcscmp(argv[i], L"--no-camera") == 0) createCamera = false;
        else if (std::wcscmp(argv[i], L"--lifetime") == 0 && i + 1 < argc) systemLifetime = std::wcscmp(argv[++i], L"system") == 0;
        else if (std::wcscmp(argv[i], L"--remove") == 0) removeOnly = true;
        else if (std::wcscmp(argv[i], L"--d3d-aware") == 0) d3dAware = true;
    }

    prepareLogFolder();
    if (registeredDllPath().empty() && createCamera) {
        std::wprintf(L"The media source is not registered (see tools/prototypes/vcam_proto/README.md).\n");
        return 2;
    }
    if (HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED); FAILED(hr)) return fail(L"CoInitializeEx", hr);
    if (HRESULT hr = ::MFStartup(MF_VERSION); FAILED(hr)) return fail(L"MFStartup", hr);

    const auto lifetime = systemLifetime || removeOnly ? MFVirtualCameraLifetime_System : MFVirtualCameraLifetime_Session;
    if (removeOnly) {
        ComPtr<IMFVirtualCamera> camera;
        HRESULT hr = ::MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, lifetime,
                                             MFVirtualCameraAccess_CurrentUser, p4::kFriendlyName,
                                             p4::kSourceClsidString, nullptr, 0, &camera);
        if (SUCCEEDED(hr)) hr = camera->Remove();
        say(L"remove System-lifetime camera: hr=0x%08X", static_cast<unsigned>(hr));
        if (camera) camera->Shutdown();
        camera.Reset();
        ::MFShutdown();
        return SUCCEEDED(hr) ? 0 : 1;
    }

    TransportWriter writer;
    if (!writer.open()) return fail(L"transport section", HRESULT_FROM_WIN32(::GetLastError()));
    writer.heartbeat();

    std::atomic<bool> stop{false};
    std::thread producer([&] { produce(writer, stop, statsSeconds); });

    ComPtr<IMFVirtualCamera> camera;
    if (createCamera) {
        HRESULT hr = ::MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, lifetime,
                                             MFVirtualCameraAccess_CurrentUser, p4::kFriendlyName,
                                             p4::kSourceClsidString, nullptr, 0, &camera);
        DWORD session = 0;
        ::ProcessIdToSessionId(::GetCurrentProcessId(), &session);
        if (SUCCEEDED(hr)) hr = camera->SetUINT32(p4::kProducerSessionAttribute, session);
        // Camera attributes reach the source's attributes: lets Frame Server see
        // MF_SA_D3D11_AWARE (P3 GPU-path experiment).
        if (SUCCEEDED(hr) && d3dAware) hr = camera->SetUINT32(MF_SA_D3D11_AWARE, TRUE);
        if (SUCCEEDED(hr)) hr = camera->Start(nullptr);
        if (FAILED(hr)) {
            stop = true;
            producer.join();
            return fail(L"virtual camera create/start", hr);
        }
        say(L"\"%s\" started (session %lu, %s lifetime)", p4::kFriendlyName, session,
            systemLifetime ? L"System" : L"Session");
    }

    if (seconds > 0) {
        say(L"running for %d s", seconds);
        ::Sleep(static_cast<DWORD>(seconds) * 1000);
    } else {
        std::wprintf(L"Press Enter to stop.\n");
        std::wstring line;
        std::getline(std::wcin, line);
    }

    stop = true;
    producer.join();
    if (camera && systemLifetime) {
        // System lifetime: the camera stays installed; the source shows the offline frame.
        say(L"camera left installed (System lifetime); shutdown=0x%08X", static_cast<unsigned>(camera->Shutdown()));
    } else if (camera) {
        const HRESULT removeHr = camera->Remove();
        const HRESULT shutdownHr = camera->Shutdown();
        say(L"camera removed (remove=0x%08X shutdown=0x%08X)", static_cast<unsigned>(removeHr),
            static_cast<unsigned>(shutdownHr));
    }
    say(L"stopped after %llu frames", writer.seq());
    camera.Reset();
    ::MFShutdown();
    ::CoUninitialize();
    return 0;
}
