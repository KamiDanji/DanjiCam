// Danji Cam — the real engine behind EngineController (M1.3): camera → output thread → preview.
//
// Threads: the control thread owns the camera (open, modes, controls, reopen on
// device changes) and publishes status. Commands from the UI run there and the
// caller waits for the result, so every Media Foundation call happens on one
// MTA thread whatever apartment the caller is in. Frames go from the capture
// thread straight to OutputEngine::submitCameraFrame.
//
// Effects (M3): the compose thread takes each output tick on which Processed is
// selected, runs the compositor into its deferred context and publishes the
// command list to the output thread, which never waits for it (ARCHITECTURE §5).
#include <danji/app/engine.h>
#include <danji/capture/device_watcher.h>
#include <danji/compositor/compositor.h>
#include <danji/core/latest_value.h>
#include <danji/core/log.h>
#include <danji/output/output_engine.h>
#include <danji/output/preview_sink.h>
#include <danji/output/virtual_camera_sink.h>
#include <danji/tracking/tracking_engine.h>
#include <danji/vcam/virtual_camera.h>
#include <danji/vfx/registry.h>

#include "callback_list.h"
#include "pipeline_logic.h"

#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <format>
#include <functional>
#include <future>
#include <mutex>
#include <thread>
#include <type_traits>
#include <variant>

namespace danji::app {

namespace {

using std::chrono::steady_clock;

const char* statusName(capture::CameraStatus s) noexcept {
    switch (s) {
        case capture::CameraStatus::Stopped: return "stopped";
        case capture::CameraStatus::Starting: return "starting";
        case capture::CameraStatus::Running: return "running";
        case capture::CameraStatus::Lost: return "lost";
        case capture::CameraStatus::Busy: return "busy";
        case capture::CameraStatus::Error: return "error";
    }
    return "?";
}

capture::CameraStatus statusForError(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::DeviceBusy: return capture::CameraStatus::Busy;
        case ErrorCode::DeviceRemoved: return capture::CameraStatus::Lost;
        default: return capture::CameraStatus::Error;
    }
}

std::vector<capture::CameraMode> syntheticModes() {
    using capture::CameraEncoding;
    return {
        {.size = {3840, 2160}, .rate = {30, 1}, .encoding = CameraEncoding::NV12},
        {.size = {1920, 1080}, .rate = {60, 1}, .encoding = CameraEncoding::NV12},
        {.size = {1280, 720}, .rate = {60, 1}, .encoding = CameraEncoding::NV12},
    };
}

capture::CameraDeviceInfo syntheticDevice() {
    return {.symbolicLink = std::wstring{detail::kSyntheticCameraLink}, .friendlyName = L"Danji Synthetic Camera"};
}

class Pipeline final : public EngineController {
public:
    Pipeline(std::unique_ptr<gpu::GpuDevice> device, const EngineOptions& options)
        : options_(options), device_(std::move(device)), preferFrameRate_(options.preferFrameRate) {
        vfx::registerBuiltinEffects(registry_);
        status_.emergencyHotkey        = detail::defaultEmergencyHotkey();
        status_.emergencyHotkeyDisplay = detail::hotkeyDisplay(status_.emergencyHotkey);
    }

    ~Pipeline() override {
        watcher_.reset();  // no device callback after this
        {
            std::scoped_lock lock(queueMutex_);
            stopping_ = true;
        }
        queueCv_.notify_all();
        if (control_.joinable()) control_.join();  // closes the camera on its own thread
        composeRunning_ = false;
        if (output_) output_->cancelComposeWaits();
        if (compose_.joinable()) compose_.join();  // uses output_, tracking_ and compositor_
        if (output_) output_->stop();  // no submit() to tracking after this
        tracking_.reset();             // before output_: a finishing run calls output_->wake()
        output_.reset();
        vcamSink_.reset();             // after output_, which pushes to it
        preview_.reset();
        log::info("engine: stopped");
    }

    Result<void> init() {
        auto preview = output::PreviewSink::create(*device_, options_.previewSize);
        if (!preview) return std::unexpected(preview.error());
        preview_ = std::move(*preview);

        auto engine = output::OutputEngine::create(*device_, router_, {.format = options_.output});
        if (!engine) return std::unexpected(engine.error());
        output_ = std::move(*engine);
        output_->addSink(*preview_);
        if (options_.virtualCamera) {
            auto sink = output::VirtualCameraSink::create(*device_);
            if (sink) {
                vcamSink_ = std::move(*sink);
                output_->addSink(*vcamSink_);
                vcamState_ = VirtualCameraState::Idle;
            } else {
                vcamState_ = sink.error().code == ErrorCode::DeviceBusy ? VirtualCameraState::Busy : VirtualCameraState::Error;
                vcamError_ = sink.error().message;
                log::warn("engine: virtual camera output off: {}", sink.error().message);
            }
        }
        if (options_.tracking && !device_->adapter().software) {
            auto tracking = tracking::createTrackingEngine(
                *device_, {.onRunFinished = [out = output_.get()] { out->wake(); }});
            if (!tracking) return std::unexpected(tracking.error());
            tracking_ = std::move(*tracking);
            output_->setFrameTap([t = tracking_.get()](const gpu::GpuFramePtr& clean) { t->submit(clean); });
        } else {
            log::info("engine: tracking off{}", options_.tracking ? " on a software adapter" : "");
        }
        auto compositor = compositor::createCompositor(*device_, registry_, {.outputSize = options_.output.size});
        if (!compositor) return std::unexpected(compositor.error());
        compositor_ = std::move(*compositor);
        if (const HRESULT hr = device_->device().CreateDeferredContext3(0, &composeContext_); FAILED(hr)) {
            return makeHResultError(hr, "compose deferred context");
        }
        layersLive_.store(std::make_shared<const vfx::LayerStack>());
        output_->enableProcessed();
        if (auto started = output_->start(); !started) return std::unexpected(started.error());
        composeRunning_ = true;
        compose_ = std::thread([this] { composeLoop(); });

        control_   = std::thread([this] { controlLoop(); });
        controlId_ = control_.get_id();

        auto watcher = capture::DeviceWatcher::create([this](capture::DeviceChange change, const std::wstring&) {
            // Paths in these events do not always match Media Foundation's, so
            // the control thread re-enumerates instead of comparing them.
            post([this, change] { onDeviceChange(change); });
        });
        if (watcher) {
            watcher_ = std::move(*watcher);
        } else {
            log::warn("engine: no camera hot-plug notifications ({}); replug needs a restart",
                      watcher.error().message);
        }
        post([this] { openDefaultCamera(); });
        if (vcamSink_) post([this] { startVirtualCamera(); });
        return {};
    }

    // ---- Camera ----
    std::vector<capture::CameraDeviceInfo> cameras() const override {
        return call([this] { return listCameras(); });
    }

    Result<void> selectCamera(const std::wstring& symbolicLink) override {
        return call([this, &symbolicLink]() -> Result<void> {
            for (const auto& info : listCameras()) {
                if (detail::sameDevice(info.symbolicLink, symbolicLink)) {
                    wantedMode_.reset();
                    return openCameraNow(info);
                }
            }
            return makeError(ErrorCode::NotFound, "that camera is not connected");
        });
    }

    std::vector<capture::CameraMode> cameraModes() const override {
        return call([this] { return camera_ ? camera_->supportedModes() : std::vector<capture::CameraMode>{}; });
    }

    Result<void> setCameraMode(const capture::CameraMode& mode) override {
        return call([this, &mode]() -> Result<void> {
            if (!camera_) return makeError(ErrorCode::NotFound, "no camera is open");
            const auto match = detail::findMode(camera_->supportedModes(), mode);
            if (!match) return makeError(ErrorCode::InvalidArgument, "the camera does not offer that mode");
            const auto started = steady_clock::now();
            if (auto r = camera_->switchMode(*match); !r) return r;
            wantedMode_   = *match;
            statusDirty_ = true;
            // The output repeats the last frame meanwhile; past cameraTimeout (1 s)
            // it would show the unavailable frame. The first new frame is logged by capture.
            log::info("engine: camera mode {}x{} @ {:.2f} (restart took {} ms)", match->size.width,
                      match->size.height, match->rate.fps(),
                      std::chrono::duration_cast<std::chrono::milliseconds>(steady_clock::now() - started).count());
            return {};
        });
    }

    std::optional<capture::ControlRange> cameraControlRange(capture::CameraControl control) const override {
        return call([this, control] {
            return camera_ ? camera_->controlRange(control) : std::optional<capture::ControlRange>{};
        });
    }

    Result<std::int32_t> cameraControl(capture::CameraControl control) const override {
        return call([this, control]() -> Result<std::int32_t> {
            if (!camera_) return makeError(ErrorCode::NotFound, "no camera is open");
            return camera_->control(control);
        });
    }

    Result<void> setCameraControl(capture::CameraControl control, std::int32_t value) override {
        return call([this, control, value]() -> Result<void> {
            if (!camera_) return makeError(ErrorCode::NotFound, "no camera is open");
            auto r = camera_->setControl(control, value);
            if (r && control == capture::CameraControl::PreferFrameRate) preferFrameRate_ = value != 0;
            return r;
        });
    }

    // ---- Output ----
    void setOutputSource(output::OutputSource source) override {
        router_.setSource(source);  // takes effect at the next output tick
        log::info("engine: output source {}", source == output::OutputSource::Clean ? "Clean" : "Processed");
        post([this] { statusDirty_ = true; });
    }

    Result<void> setEmergencyHotkey(const HotkeyBinding&) override {
        return makeError(ErrorCode::Unsupported, "the global emergency hotkey arrives in M4");
    }

    // ---- Effects (the compositor arrives in M3; the stack is kept so the UI can edit it) ----
    std::vector<vfx::EffectDescriptor> availableEffects() const override { return registry_.descriptors(); }

    vfx::LayerStack layerStack() const override {
        std::scoped_lock lock(stateMutex_);
        return layerStack_;
    }

    void setLayerStack(vfx::LayerStack stack) override {
        {
            std::scoped_lock lock(stateMutex_);
            layerStack_ = std::move(stack);
        }
        post([this] { publishLayers(); });
    }

    // Control thread: prepares effects for new layers (compiles shaders, so not on
    // the compose thread), then hands the current stack to the compose thread.
    void publishLayers() {
        vfx::LayerStack stack;
        {
            std::scoped_lock lock(stateMutex_);
            stack = layerStack_;
        }
        compositor_->prepareLayers(stack);
        layersLive_.store(std::make_shared<const vfx::LayerStack>(stack));
        layerSubs_.invoke(stack);
    }

    Subscription onLayerStackChanged(std::function<void(const vfx::LayerStack&)> callback) override {
        return layerSubs_.add(std::move(callback));
    }

    void triggerEffect(const std::string& layerId) override { compositor_->trigger(layerId); }

    // ---- Gestures (M2) ----
    std::vector<gesture::GestureDescriptor> availableGestures() const override { return gesture::builtinGestures(); }

    std::vector<gesture::GestureMapping> gestureMappings() const override {
        std::scoped_lock lock(stateMutex_);
        return mappings_;
    }

    void setGestureMappings(std::vector<gesture::GestureMapping> mappings) override {
        {
            std::scoped_lock lock(stateMutex_);
            mappings_ = mappings;
        }
        post([this, m = std::move(mappings)]() mutable { mapper_.setMappings(std::move(m)); });
    }

    // ---- Tracking in the Studio (M2.6) ----
    std::shared_ptr<const tracking::TrackingResult> latestTracking() const override {
        return tracking_ ? tracking_->latest() : nullptr;
    }

    Subscription onGestureEvent(std::function<void(const gesture::GestureEvent&)> callback) override {
        return gestureSubs_.add(std::move(callback));
    }

    // ---- Disappearance (M3) ----
    // Requests are latched in the compositor and applied by the next Processed
    // frame; while Clean is selected they wait (and the state is kept, §7.2).
    void requestDisappear() override {
        log::info("engine: disappear requested");
        compositor_->requestDisappear();
        post([this] { statusDirty_ = true; });
    }
    void requestReappear() override {
        log::info("engine: reappear requested");
        compositor_->requestReappear();
        post([this] { statusDirty_ = true; });
    }
    Result<void> captureBackgroundPlate() override {
        log::info("engine: background plate requested");
        compositor_->captureBackgroundPlate();
        post([this] { statusDirty_ = true; });
        return {};
    }
    void clearBackgroundPlate() override {
        compositor_->clearBackgroundPlate();
        post([this] { statusDirty_ = true; });
    }

    // ---- Preview ----
    void setPreviewEnabled(bool enabled) override { preview_->setEnabled(enabled); }

    Result<PreviewSurface> previewSurface() const override {
        const auto handles = preview_->surface();
        PreviewSurface surface;
        surface.textures   = handles.textures;
        surface.fence      = handles.fence;
        surface.size       = handles.size;
        surface.format     = gpu::PixelFormat::RGBA8_sRGB;
        surface.generation = handles.generation;
        return surface;
    }

    std::optional<PreviewFrame> latestPreviewFrame() const override {
        const auto slot = preview_->latest();
        if (!slot) return std::nullopt;
        return PreviewFrame{.slot       = slot->slot,
                            .fenceValue = slot->fenceValue,
                            .generation = slot->generation,
                            .info       = slot->info};
    }

    // ---- Status ----
    EngineStatus status() const override {
        std::scoped_lock lock(stateMutex_);
        EngineStatus s     = status_;
        s.requestedSource = router_.source();
        return s;
    }

    Subscription onStatusChanged(std::function<void(const EngineStatus&)> callback) override {
        return statusSubs_.add(std::move(callback));
    }

private:
    using Task = std::move_only_function<void()>;

    void post(Task task) const {
        {
            std::scoped_lock lock(queueMutex_);
            queue_.push_back(std::move(task));
        }
        queueCv_.notify_one();
    }

    // Runs `f` on the control thread and returns its result.
    template <class F>
    auto call(F&& f) const -> std::invoke_result_t<F&> {
        if (std::this_thread::get_id() == controlId_) return f();
        std::packaged_task<std::invoke_result_t<F&>()> task(std::forward<F>(f));
        auto result = task.get_future();
        post([t = std::move(task)]() mutable { t(); });
        return result.get();
    }

    void controlLoop() {
        const HRESULT com = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        auto nextStatus   = steady_clock::now();
        for (;;) {
            std::deque<Task> tasks;
            {
                std::unique_lock lock(queueMutex_);
                // While tracking runs, wake often enough to see every result (30 Hz).
                const auto wake = tracking_ ? std::min(nextStatus, steady_clock::now() + kGesturePoll) : nextStatus;
                queueCv_.wait_until(lock, wake, [this] { return stopping_ || !queue_.empty(); });
                if (stopping_ && queue_.empty()) break;
                tasks.swap(queue_);
            }
            for (auto& task : tasks) task();
            pollGestures();

            const auto now = steady_clock::now();
            if (now >= nextStatus) {
                retryCamera(now);
                statusDirty_ = true;
                nextStatus   = now + options_.statusInterval;
            }
            if (statusDirty_) publishStatus();
        }
        closeCamera();
        virtualCamera_.reset();  // created on this thread; the camera stays listed (System lifetime)
        if (SUCCEEDED(com)) ::CoUninitialize();
    }

    // ---- Control thread only ----

    // Feeds each new tracking result to the recognizer and applies mapped actions.
    void pollGestures() {
        if (!tracking_) return;
        auto result = tracking_->latest();
        if (!result || result == lastTracking_) return;
        lastTracking_ = std::move(result);
        const auto events = recognizer_.update(*lastTracking_);
        if (events.empty()) return;
        for (const auto& e : events) {
            if (e.phase == gesture::GesturePhase::Hold) continue;
            gestureSubs_.invoke(e);
            log::info("gesture: {} {}{} ({:.2f})", e.gesture.value, e.phase == gesture::GesturePhase::Begin ? "begin" : "end",
                      e.hand ? (*e.hand == tracking::Handedness::Left ? ", left hand" : ", right hand") : "",
                      e.confidence);
        }
        for (const auto& action : mapper_.resolve(events)) applyAction(action);
    }

    void applyAction(const gesture::Action& action) {
        std::visit(
            [this](const auto& a) {
                using A = std::decay_t<decltype(a)>;
                if constexpr (std::is_same_v<A, gesture::TriggerEffect>) {
                    triggerEffect(a.layerId);
                } else if constexpr (std::is_same_v<A, gesture::ToggleLayer> ||
                                     std::is_same_v<A, gesture::SetLayerParam>) {
                    vfx::LayerStack stack;
                    {
                        std::scoped_lock lock(stateMutex_);
                        auto it = std::ranges::find(layerStack_.layers, a.layerId, &vfx::Layer::id);
                        if (it == layerStack_.layers.end()) {
                            log::warn("gesture: no layer '{}'", a.layerId);
                            return;
                        }
                        if constexpr (std::is_same_v<A, gesture::ToggleLayer>) {
                            it->enabled = !it->enabled;
                        } else {
                            it->params[a.param] = a.value;
                        }
                    }
                    publishLayers();
                } else if constexpr (std::is_same_v<A, gesture::Disappear>) {
                    requestDisappear();
                } else if constexpr (std::is_same_v<A, gesture::Reappear>) {
                    requestReappear();
                } else {
                    log::info("gesture: preset '{}' ignored until presets (M5)", a.presetId);
                }
            },
            action);
    }

    std::vector<capture::CameraDeviceInfo> listCameras() const {
        std::vector<capture::CameraDeviceInfo> list;
        if (!options_.realCameras) {
            if (options_.syntheticCamera) list.push_back(syntheticDevice());
            return list;
        }
        if (auto found = capture::enumerateCameras()) {
            list = std::move(*found);
        } else {
            log::warn("engine: camera enumeration failed: {}", found.error().message);
        }
        if (options_.syntheticCamera) list.push_back(syntheticDevice());
        return list;
    }

    void openDefaultCamera() {
        auto list = listCameras();
        std::erase_if(list, [](const auto& c) { return detail::sameDevice(c.symbolicLink, detail::kSyntheticCameraLink); });
        auto pick = detail::pickDefaultCamera(list);
        if (!pick && options_.syntheticCamera) pick = syntheticDevice();
        if (!pick) {
            log::info("engine: no camera connected; waiting for one");
            idleStatus_  = capture::CameraStatus::Stopped;
            statusDirty_ = true;
            return;
        }
        (void)openCameraNow(*pick);
    }

    Result<void> openCameraNow(const capture::CameraDeviceInfo& info) {
        closeCamera();
        selected_        = info;
        lastOpenAttempt_ = steady_clock::now();
        statusDirty_     = true;

        std::unique_ptr<capture::ICameraSource> camera;
        if (detail::sameDevice(info.symbolicLink, detail::kSyntheticCameraLink)) {
            camera = capture::makeSyntheticCamera(syntheticModes());
        } else {
            auto opened = capture::openCamera(info);
            if (!opened) {
                idleStatus_ = statusForError(opened.error().code);
                log::warn("engine: cannot open {}: {}", detail::utf8(info.friendlyName), opened.error().message);
                return std::unexpected(opened.error());
            }
            camera = std::move(*opened);
        }

        const auto modes = camera->supportedModes();
        const auto mode  = detail::chooseMode(modes, wantedMode_, options_.output);
        if (!mode) {
            idleStatus_ = capture::CameraStatus::Error;
            return makeError(ErrorCode::Unsupported, "the camera offers no video mode");
        }

        auto* output    = output_.get();
        auto* delivered = &delivered_;
        auto started    = camera->start(
            *mode,
            [output, delivered](capture::CameraFramePtr frame) {
                delivered->fetch_add(1, std::memory_order_relaxed);
                output->submitCameraFrame(std::move(frame));
            },
            [this](capture::CameraStatus s, const Error* error) {
                post([this, s, message = error != nullptr ? error->message : std::string{}] {
                    onCameraStatus(s, message);
                });
            });
        if (!started) {
            idleStatus_ = statusForError(started.error().code);
            log::warn("engine: cannot start {}: {}", detail::utf8(info.friendlyName), started.error().message);
            return std::unexpected(started.error());
        }
        // wantedMode_ stays what the user picked: a fallback (e.g. a camera that
        // came back at USB 2 speed) must not replace it for the next reopen.
        camera_ = std::move(camera);

        if (preferFrameRate_ && camera_->controlRange(capture::CameraControl::PreferFrameRate)) {
            if (auto r = camera_->setControl(capture::CameraControl::PreferFrameRate, 1); !r) {
                log::warn("engine: prefer frame rate not applied: {}", r.error().message);
            }
        }
        log::info("engine: camera {} at {}x{} @ {:.2f}", detail::utf8(info.friendlyName), mode->size.width,
                  mode->size.height, mode->rate.fps());
        return {};
    }

    void closeCamera() noexcept {
        if (!camera_) return;
        camera_->stop();
        camera_.reset();  // restores PreferFrameRate's exposure settings
        idleStatus_  = capture::CameraStatus::Stopped;
        statusDirty_ = true;
    }

    capture::CameraStatus cameraStatus() const noexcept {
        return camera_ ? camera_->status() : idleStatus_;
    }

    bool selectedIsPresent() const {
        if (!selected_) return false;
        for (const auto& info : listCameras()) {
            if (detail::sameDevice(info.symbolicLink, selected_->symbolicLink)) return true;
        }
        return false;
    }

    void onCameraStatus(capture::CameraStatus status, const std::string& message) {
        statusDirty_ = true;
        if (status == capture::CameraStatus::Running || status == capture::CameraStatus::Starting ||
            status == capture::CameraStatus::Stopped) {
            log::info("engine: camera {}", statusName(status));
        } else {
            log::warn("engine: camera {}{}{}", statusName(status), message.empty() ? "" : ": ", message);
        }
    }

    void onDeviceChange(capture::DeviceChange change) {
        if (change == capture::DeviceChange::Removed) {
            if (camera_ && !selectedIsPresent()) {
                log::warn("engine: {} unplugged", detail::utf8(selected_->friendlyName));
                closeCamera();
                idleStatus_ = capture::CameraStatus::Lost;
            }
            return;
        }
        const auto status = cameraStatus();
        if (status == capture::CameraStatus::Running || status == capture::CameraStatus::Starting) return;
        if (!selected_) {
            openDefaultCamera();
        } else if (selectedIsPresent()) {
            log::info("engine: {} is back; reopening", detail::utf8(selected_->friendlyName));
            (void)openCameraNow(*selected_);
        }
    }

    // A camera held by another app, or one that failed without being unplugged,
    // is reopened every busyRetry.
    void retryCamera(steady_clock::time_point now) {
        if (!selected_ || now - lastOpenAttempt_ < options_.busyRetry) return;
        const auto status = cameraStatus();
        if (status != capture::CameraStatus::Busy && status != capture::CameraStatus::Lost) return;
        if (!selectedIsPresent()) return;
        log::info("engine: retrying {} ({})", detail::utf8(selected_->friendlyName), statusName(status));
        (void)openCameraNow(*selected_);
    }

    // Lists "Danji Cam" for other apps. Not installed is not an error: the engine runs on.
    void startVirtualCamera() {
        auto camera = vcam::VirtualCamera::create();
        if (camera) {
            virtualCamera_ = std::move(*camera);
            log::info("engine: virtual camera \"Danji Cam\" ready ({})", detail::utf8(vcam::registeredSourcePath()));
            return;
        }
        std::scoped_lock lock(stateMutex_);
        vcamState_ = camera.error().code == ErrorCode::NotFound ? VirtualCameraState::NotInstalled : VirtualCameraState::Error;
        vcamError_ = camera.error().message;
        log::warn("engine: virtual camera: {}", camera.error().message);
    }

    void composeLoop() {
        ::SetThreadDescription(::GetCurrentThread(), L"Danji compose");
        while (composeRunning_.load(std::memory_order_acquire)) {
            auto tick = output_->waitComposeTick(std::chrono::milliseconds{100});
            if (!tick) continue;
            compositor::CompositorInput in;
            in.camera = tick->clean;
            in.tracking = tracking_ ? tracking_->latest() : nullptr;
            in.layers = layersLive_.load();
            in.outputTime = tick->outputTime;
            in.context = composeContext_.Get();
            output::ProcessedPackage package;
            package.sequence = tick->sequence;
            try {
                auto frame = compositor_->compose(in);
                if (frame) {
                    package.frame = std::move(*frame);
                } else if (composeErrors_++ % 600 == 0) {
                    log::warn("engine: compose failed: {}", frame.error().message);
                }
            } catch (const std::exception& e) {
                package.frame.reset();
                if (composeErrors_++ % 600 == 0) log::error("engine: compose threw: {}", e.what());
            }
            if (const HRESULT hr = composeContext_->FinishCommandList(FALSE, &package.commands); FAILED(hr)) {
                log::error("engine: compose command list: 0x{:08X}", static_cast<unsigned>(hr));
                package.frame.reset();
            }
            package.source = std::move(in.camera);
            package.keepAlive = std::move(in.tracking);  // the matte the commands read
            output_->publishProcessed(std::move(package));
        }
    }

    void publishStatus() {
        statusDirty_ = false;
        const auto stats = output_->stats();
        EngineStatus s;
        {
            std::scoped_lock lock(stateMutex_);
            s = status_;
        }
        s.camera     = cameraStatus();
        s.cameraMode = camera_ ? camera_->currentMode() : std::nullopt;
        s.captureFps = camera_ ? camera_->deliveredFrameRate() : 0.f;
        s.droppedFrames =
            detail::droppedFrames(delivered_.load(std::memory_order_relaxed), stats.cameraFrames);
        s.requestedSource = router_.source();
        s.effectiveSource = stats.effectiveSource;
        s.outputFault     = stats.processed == output::ProcessedState::Latched    ? OutputFault::Latched
                            : stats.processed == output::ProcessedState::Degraded ? OutputFault::Degraded
                                                                                  : OutputFault::None;
        if (s.requestedSource == output::OutputSource::Clean) s.outputFault = OutputFault::None;
        s.presence           = compositor_->presence();
        s.hasBackgroundPlate = compositor_->hasBackgroundPlate();
        s.outputFps       = stats.outputFps;
        s.tracking        = tracking_ ? tracking_->status() : tracking::TrackingStatus{};
        {
            std::scoped_lock lock(stateMutex_);
            s.virtualCamera          = vcamState_;
            s.lastVirtualCameraError = vcamError_;
        }
        if (vcamSink_ && (s.virtualCamera == VirtualCameraState::Idle || s.virtualCamera == VirtualCameraState::Streaming)) {
            const auto v = vcamSink_->status();
            s.virtualCamera = v.streaming ? VirtualCameraState::Streaming : VirtualCameraState::Idle;
            s.virtualCameraFormat =
                v.streaming ? std::format("{} {}x{} at {} fps", v.request.format == vcam::transport::PixelFormat::NV12 ? "NV12" : "RGB32",
                                          v.request.width, v.request.height,
                                          v.request.fpsNumerator / std::max(1u, v.request.fpsDenominator))
                            : std::string();
        }
        s.virtualCameraConnected = s.virtualCamera == VirtualCameraState::Streaming;
        if (const auto now = steady_clock::now(); now >= nextStatsLog_) {
            nextStatsLog_ = now + std::chrono::seconds{10};
            log::info("engine: camera {} {:.1f} fps, output {:.1f} fps, late ticks {}, dropped {}; "
                      "effects {} ({} frames, {} repeated, {} missed); "
                      "tracking {:.1f} Hz, {:.1f} ms latency (p95 {:.1f}), {:.1f} ms inference; virtual camera {}",
                      statusName(s.camera), s.captureFps, s.outputFps, stats.lateTicks, s.droppedFrames,
                      s.outputFault == OutputFault::None ? "ok" : s.outputFault == OutputFault::Degraded ? "degraded" : "latched",
                      stats.processedPackages, stats.processedRepeats, stats.processedMisses,
                      s.tracking.rateHz, s.tracking.latencyMs, s.tracking.latencyP95Ms, s.tracking.inferenceMs,
                      s.virtualCamera == VirtualCameraState::Streaming ? s.virtualCameraFormat
                      : s.virtualCamera == VirtualCameraState::Idle    ? std::string("idle")
                                                                       : std::string("off"));
        }
        {
            std::scoped_lock lock(stateMutex_);
            status_ = s;
        }
        statusSubs_.invoke(s);
    }

    EngineOptions                         options_;
    std::unique_ptr<gpu::GpuDevice>       device_;
    output::OutputRouter                  router_;
    std::unique_ptr<output::PreviewSink>  preview_;
    std::unique_ptr<output::OutputEngine> output_;
    std::unique_ptr<tracking::ITrackingEngine> tracking_;  // fed by output_'s frame tap
    std::unique_ptr<output::VirtualCameraSink> vcamSink_;   // fed by output_
    std::unique_ptr<vcam::VirtualCamera>       virtualCamera_;  // control thread

    // Effects (M3). The compositor's compose() and the deferred context belong to compose_.
    std::unique_ptr<compositor::Compositor>    compositor_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext3> composeContext_;
    LatestValue<vfx::LayerStack>               layersLive_;  // published by the control thread
    std::thread                                compose_;
    std::atomic<bool>                          composeRunning_{false};
    VirtualCameraState                         vcamState_ = VirtualCameraState::Off;  // stateMutex_
    std::string                                vcamError_;                             // stateMutex_

    // Control thread and its queue.
    mutable std::mutex              queueMutex_;
    mutable std::condition_variable queueCv_;
    mutable std::deque<Task>        queue_;
    bool                            stopping_ = false;
    std::thread                     control_;
    std::thread::id                 controlId_;
    std::unique_ptr<capture::DeviceWatcher> watcher_;

    // Owned by the control thread.
    std::unique_ptr<capture::ICameraSource>  camera_;
    std::optional<capture::CameraDeviceInfo> selected_;
    std::optional<capture::CameraMode>       wantedMode_;  // set only by setCameraMode
    capture::CameraStatus                    idleStatus_ = capture::CameraStatus::Stopped;  // when camera_ is null
    steady_clock::time_point                 lastOpenAttempt_{};
    bool                                     preferFrameRate_ = true;
    bool                                     statusDirty_     = true;
    steady_clock::time_point                 nextStatsLog_    = steady_clock::now() + std::chrono::seconds{3};

    gesture::GestureRecognizer                      recognizer_;
    gesture::GestureMapper                          mapper_;
    std::shared_ptr<const tracking::TrackingResult> lastTracking_;
    static constexpr std::chrono::milliseconds      kGesturePoll{10};

    std::atomic<std::uint64_t> delivered_{0};  // camera frames received (capture thread)
    std::uint64_t              composeErrors_ = 0;  // compose thread

    // Shared with the UI.
    mutable std::mutex                    stateMutex_;
    EngineStatus                          status_;
    vfx::LayerStack                       layerStack_;
    std::vector<gesture::GestureMapping>  mappings_;
    vfx::EffectRegistry                   registry_;  // read-only after construction
    detail::CallbackList<EngineStatus>    statusSubs_;
    detail::CallbackList<vfx::LayerStack> layerSubs_;
    detail::CallbackList<gesture::GestureEvent> gestureSubs_;
};

}  // namespace

Result<std::unique_ptr<EngineController>> createEngine(std::unique_ptr<gpu::GpuDevice> device,
                                                       const EngineOptions& options) {
    if (!device) return makeError(ErrorCode::InvalidArgument, "createEngine needs a GPU device");
    auto pipeline = std::make_unique<Pipeline>(std::move(device), options);
    if (auto r = pipeline->init(); !r) return std::unexpected(r.error());
    log::info("engine: started");
    return pipeline;
}

}  // namespace danji::app
