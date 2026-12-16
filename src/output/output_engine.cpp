#include <danji/output/output_engine.h>

#include <danji/core/latest_value.h>
#include <danji/core/log.h>
#include <danji/gpu/color_converter.h>
#include <danji/gpu/texture_pool.h>

#include <windows.h>

#include <avrt.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>

using Microsoft::WRL::ComPtr;

namespace danji::output {

namespace {

constexpr std::size_t kPoolDepth = 4;  // clean frames in flight: current + held by sinks/compose (M3)

using HundredNs = std::chrono::duration<long long, std::ratio<1, 10'000'000>>;

}  // namespace

struct OutputEngine::Impl {
    gpu::GpuDevice*                      device = nullptr;
    OutputRouter*                        router = nullptr;
    OutputEngineOptions                  options;
    std::unique_ptr<gpu::ColorConverter> converter;
    std::unique_ptr<gpu::TexturePool>    pool;
    std::vector<IVideoSink*>             sinks;

    LatestValue<gpu::CpuNv12Frame> camera;

    // Output thread only.
    std::uint64_t                    seenVersion = 0;
    ComPtr<ID3D11Texture2D>          upload;  // dynamic NV12, camera size
    ComPtr<ID3D11ShaderResourceView> uploadY, uploadUV;
    Size2D                           uploadSize{};
    std::uint64_t                    uploadsCreated = 0;
    std::shared_ptr<gpu::GpuFrame>   clean;
    OutputEngine::FrameTap           tap;
    HANDLE                           wakeEvent = nullptr;  // auto-reset: run the tap again before the next tick
    bool                             tapCameraAvailable = false;
    std::shared_ptr<gpu::GpuFrame>   unavailable;
    Timestamp                        lastCamera{};
    bool                             everHadCamera = false;
    std::uint64_t                    sequence = 0;
    Timestamp                        fpsWindowStart{};
    std::uint32_t                    fpsCount = 0;

    std::thread       thread;
    std::atomic<bool> running{false};

    mutable std::mutex statsMutex;
    OutputStats        stats;

    Result<void> ensureUpload(Size2D size) {
        if (upload && uploadSize == size) return {};
        upload.Reset();
        uploadY.Reset();
        uploadUV.Reset();
        const D3D11_TEXTURE2D_DESC desc{size.width, size.height, 1, 1, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DYNAMIC,
                                        D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, 0};
        auto& dev = device->device();
        if (const HRESULT hr = dev.CreateTexture2D(&desc, nullptr, &upload); FAILED(hr)) {
            return makeHResultError(hr, "camera upload texture");
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
        sv.Format = DXGI_FORMAT_R8_UNORM;
        if (const HRESULT hr = dev.CreateShaderResourceView(upload.Get(), &sv, &uploadY); FAILED(hr)) {
            return makeHResultError(hr, "camera upload Y view");
        }
        sv.Format = DXGI_FORMAT_R8G8_UNORM;
        if (const HRESULT hr = dev.CreateShaderResourceView(upload.Get(), &sv, &uploadUV); FAILED(hr)) {
            return makeHResultError(hr, "camera upload chroma view");
        }
        uploadSize = size;
        ++uploadsCreated;
        log::info("output: camera upload texture {}x{}", size.width, size.height);
        return {};
    }

    // Uploads a camera frame and converts it into a new pooled Clean frame.
    Result<void> uploadCamera(const gpu::CpuNv12Frame& f) {
        if (f.size.width == 0 || f.size.height == 0 || f.y == nullptr || f.uv == nullptr) {
            return makeError(ErrorCode::InvalidArgument, "empty camera frame");
        }
        if (auto r = ensureUpload(f.size); !r) return r;
        auto& ctx = device->immediateContext();
        D3D11_MAPPED_SUBRESOURCE m{};
        if (const HRESULT hr = ctx.Map(upload.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m); FAILED(hr)) {
            return makeHResultError(hr, "map camera upload");
        }
        auto* dst = static_cast<std::byte*>(m.pData);
        const std::size_t width = f.size.width;
        for (std::uint32_t row = 0; row < f.size.height; ++row) {
            std::memcpy(dst + row * static_cast<std::size_t>(m.RowPitch), f.y + row * static_cast<std::size_t>(f.pitch), width);
        }
        std::byte* dstUV = dst + static_cast<std::size_t>(m.RowPitch) * f.size.height;
        for (std::uint32_t row = 0; row < f.size.height / 2; ++row) {
            std::memcpy(dstUV + row * static_cast<std::size_t>(m.RowPitch), f.uv + row * static_cast<std::size_t>(f.pitch), width);
        }
        ctx.Unmap(upload.Get(), 0);

        auto target = pool->acquire({options.format.size, gpu::PixelFormat::RGBA16F}, f.id, f.captureTime);
        if (!target) return std::unexpected(target.error());
        converter->nv12ToRgb(ctx, uploadY.Get(), uploadUV.Get(), f.size, f.matrix, f.fullRange, (*target)->rtv.Get(),
                             options.format.size, gpu::ScaleMode::Fill);
        clean = std::move(*target);
        return {};
    }

    Result<void> ensureUnavailable() {
        if (unavailable) return {};
        auto target = pool->acquire({options.format.size, gpu::PixelFormat::RGBA16F}, FrameId{}, Clock::now());
        if (!target) return std::unexpected(target.error());
        converter->drawUnavailable(device->immediateContext(), (*target)->rtv.Get(), options.format.size);
        unavailable = std::move(*target);
        return {};
    }

    void tick(Timestamp now) {
        const auto snap = camera.snapshot();
        if (snap.version != seenVersion && snap.value) {
            seenVersion = snap.version;
            if (auto r = uploadCamera(*snap.value); r) {
                lastCamera = now;
                everHadCamera = true;
                std::lock_guard lock(statsMutex);
                ++stats.cameraFrames;
            } else {
                log::warn("output: camera frame dropped: {}", r.error().message);
            }
        }
        const bool cameraAvailable = everHadCamera && clean && now - lastCamera <= options.cameraTimeout;
        const gpu::GpuFrame* frame = nullptr;
        if (cameraAvailable) {
            frame = clean.get();
        } else if (ensureUnavailable()) {
            frame = unavailable.get();
        }

        tapCameraAvailable = cameraAvailable;
        if (tap) tap(cameraAvailable ? clean : nullptr);

        OutputFrameInfo info;
        info.sequence = ++sequence;
        info.outputTime = now;
        info.requested = router->source();
        info.effective = info.requested;  // no compositor yet (M3): Processed == Clean
        if (frame != nullptr) {
            for (IVideoSink* sink : sinks) sink->push(*frame, info);
        }
        device->immediateContext().Flush();

        ++fpsCount;
        const auto window = now - fpsWindowStart;
        std::lock_guard lock(statsMutex);
        if (window >= std::chrono::seconds{1}) {
            stats.outputFps = static_cast<float>(fpsCount / std::chrono::duration<double>(window).count());
            fpsCount = 0;
            fpsWindowStart = now;
        }
        stats.sequence = info.sequence;
        stats.cameraAvailable = cameraAvailable;
        stats.effectiveSource = info.effective;
        stats.texturesCreated = pool->texturesCreated() + uploadsCreated;
    }

    void run() {
        DWORD taskIndex = 0;
        HANDLE mmcss = ::AvSetMmThreadCharacteristicsW(L"Playback", &taskIndex);
        HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        const auto period = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(1.0 / options.format.rate.fps()));
        Timestamp next = Clock::now();
        fpsWindowStart = next;
        while (running.load(std::memory_order_acquire)) {
            const Timestamp now = Clock::now();
            if (now - next > period) {
                // Late by more than a period (system stall): count it and resynchronize
                // instead of bursting to catch up.
                std::lock_guard lock(statsMutex);
                ++stats.lateTicks;
                next = now;
            }
            tick(now);
            next += period;
            for (;;) {
                const auto wait = next - Clock::now();
                if (wait <= Clock::duration::zero() || timer == nullptr) break;
                LARGE_INTEGER due;
                due.QuadPart = -std::chrono::duration_cast<HundredNs>(wait).count();
                ::SetWaitableTimerEx(timer, &due, 0, nullptr, nullptr, nullptr, 0);
                const HANDLE handles[] = {timer, wakeEvent};
                const DWORD  woke = ::WaitForMultipleObjects(wakeEvent != nullptr ? 2 : 1, handles, FALSE, 100);
                if (woke != WAIT_OBJECT_0 + 1) break;
                // wake(): the tap runs between ticks (tracking publishes a finished
                // result now instead of at the next tick); no frame is emitted.
                if (tap && running.load(std::memory_order_acquire)) {
                    tap(tapCameraAvailable ? clean : nullptr);
                    device->immediateContext().Flush();
                }
            }
        }
        if (timer != nullptr) ::CloseHandle(timer);
        if (mmcss != nullptr) ::AvRevertMmThreadCharacteristics(mmcss);
    }
};

OutputEngine::OutputEngine() : impl_(std::make_unique<Impl>()) {}

OutputEngine::~OutputEngine() {
    stop();
    if (impl_->wakeEvent != nullptr) ::CloseHandle(impl_->wakeEvent);
}

Result<std::unique_ptr<OutputEngine>> OutputEngine::create(gpu::GpuDevice& device, OutputRouter& router,
                                                           const OutputEngineOptions& options) {
    if (options.format.size.width == 0 || options.format.size.height == 0 || options.format.size.width % 2 != 0 ||
        options.format.size.height % 2 != 0 || options.format.rate.fps() <= 0) {
        return makeError(ErrorCode::InvalidArgument, "output format needs an even size and a frame rate");
    }
    std::unique_ptr<OutputEngine> engine(new OutputEngine());
    Impl& s = *engine->impl_;
    s.device = &device;
    s.router = &router;
    s.options = options;
    auto converter = gpu::ColorConverter::create(device.device());
    if (!converter) return std::unexpected(converter.error());
    s.converter = std::move(*converter);
    s.pool = std::make_unique<gpu::TexturePool>(device.device(), kPoolDepth);
    s.wakeEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);  // null: wake() does nothing
    return engine;
}

void OutputEngine::addSink(IVideoSink& sink) {
    if (!impl_->running) impl_->sinks.push_back(&sink);
}

void OutputEngine::setFrameTap(FrameTap tap) {
    if (!impl_->running) impl_->tap = std::move(tap);
}

void OutputEngine::wake() noexcept {
    if (impl_->wakeEvent != nullptr) ::SetEvent(impl_->wakeEvent);
}

Result<void> OutputEngine::start() {
    Impl& s = *impl_;
    if (s.running) return makeError(ErrorCode::InvalidArgument, "output already running");
    for (IVideoSink* sink : s.sinks) {
        if (auto r = sink->open(s.options.format); !r) return r;
    }
    s.running = true;
    s.thread = std::thread([&s] { s.run(); });
    log::info("output: started {}x{} @ {:.2f} fps, {} sink(s)", s.options.format.size.width,
              s.options.format.size.height, s.options.format.rate.fps(), s.sinks.size());
    return {};
}

void OutputEngine::stop() noexcept {
    Impl& s = *impl_;
    if (!s.running.exchange(false)) return;
    if (s.thread.joinable()) s.thread.join();
    for (IVideoSink* sink : s.sinks) sink->close();
}

void OutputEngine::submitCameraFrame(gpu::CpuNv12FramePtr frame) { impl_->camera.store(std::move(frame)); }

OutputStats OutputEngine::stats() const {
    std::lock_guard lock(impl_->statsMutex);
    return impl_->stats;
}

const OutputEngineOptions& OutputEngine::options() const noexcept { return impl_->options; }

}  // namespace danji::output
