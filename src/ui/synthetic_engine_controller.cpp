// Danji Cam — Standalone synthetic EngineController implementation.
#include "synthetic_engine_controller.h"

#include <utility>

namespace danji::ui {

SyntheticEngineController::SyntheticEngineController() {
    vfx::registerBuiltinEffects(registry_);

    cameras_.push_back(capture::CameraDeviceInfo{
        .symbolicLink = L"danji://synthetic-brio-4k",
        .friendlyName = L"Danji Synthetic Camera (Brio 4K)",
        .usbVendorId  = 0x046D,
        .usbProductId = 0x085E,
    });

    modes_ = {
        capture::CameraMode{.size = {1920, 1080}, .rate = {60, 1}, .encoding = capture::CameraEncoding::NV12},
        capture::CameraMode{.size = {3840, 2160}, .rate = {30, 1}, .encoding = capture::CameraEncoding::MJPEG},
        capture::CameraMode{.size = {1280, 720}, .rate = {60, 1}, .encoding = capture::CameraEncoding::NV12},
    };

    controls_ = {
        {capture::CameraControl::PreferFrameRate, 1},
        {capture::CameraControl::ExposureAuto, 1},
        {capture::CameraControl::Exposure, -5},
        {capture::CameraControl::WhiteBalanceAuto, 1},
        {capture::CameraControl::WhiteBalance, 4800},
        {capture::CameraControl::Brightness, 128},
        {capture::CameraControl::Contrast, 128},
    };

    gestures_ = gesture::builtinGestures();

    status_.camera                    = capture::CameraStatus::Running;
    status_.cameraMode                = modes_.front();
    status_.captureFps                = 60.f;
    status_.requestedSource           = output::OutputSource::Processed;
    status_.effectiveSource           = output::OutputSource::Processed;
    status_.outputFault               = app::OutputFault::None;
    status_.virtualCameraConnected    = true;
    status_.virtualCamera             = app::VirtualCameraState::Streaming;
    status_.virtualCameraFormat       = "NV12 1920x1080 at 60 fps";
    status_.outputFps                 = 60.f;
    status_.gpuFrameMs                = 1.8f;
    status_.governorLevel             = "High";
    status_.emergencyHotkey           = app::HotkeyBinding{.modifiers = 0x0003, .virtualKey = '0'};
    status_.emergencyHotkeyRegistered = true;
    status_.emergencyHotkeyDisplay    = "Ctrl+Alt+0";
    status_.presence                  = compositor::PresenceState::Visible;
    status_.hasBackgroundPlate        = false;

    // Seed two starter layers so the studio opens with an active composition.
    auto addStarter = [this](std::string id, std::string_view typeId) {
        if (const auto* desc = registry_.findDescriptor(typeId)) {
            vfx::Layer layer;
            layer.id         = std::move(id);
            layer.effectType = desc->typeId;
            layer.enabled    = true;
            layer.opacity    = 1.f;
            layer.blend      = desc->defaultBlend;
            layer.anchor     = desc->defaultAnchor;
            for (const auto& spec : desc->parameters) {
                layer.params.emplace(spec.id, spec.defaultValue);
            }
            layerStack_.layers.push_back(std::move(layer));
        }
    };
    addStarter("layer_1", "danji.soft_bloom");
    addStarter("layer_2", "danji.heart_particles");

    // Seed starter gesture mappings using M2.5 catalog IDs (never maps Emergency Clean per ADR-0010).
    gestureMappings_ = {
        gesture::GestureMapping{
            .gesture       = {"builtin.peace"},
            .phase         = gesture::GesturePhase::Begin,
            .minConfidence = 0.75f,
            .cooldown      = std::chrono::milliseconds(600),
            .action        = gesture::TriggerEffect{.layerId = "layer_2"},
        },
        gesture::GestureMapping{
            .gesture       = {"builtin.fist"},
            .phase         = gesture::GesturePhase::Begin,
            .minConfidence = 0.80f,
            .cooldown      = std::chrono::milliseconds(1000),
            .action        = gesture::Disappear{},
        },
        gesture::GestureMapping{
            .gesture       = {"builtin.open_palm"},
            .phase         = gesture::GesturePhase::Hold,
            .minConfidence = 0.78f,
            .cooldown      = std::chrono::milliseconds(1000),
            .action        = gesture::Reappear{},
        },
    };
}

std::vector<capture::CameraDeviceInfo> SyntheticEngineController::cameras() const {
    std::scoped_lock lock(mutex_);
    return cameras_;
}

Result<void> SyntheticEngineController::selectCamera(const std::wstring& symbolicLink) {
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        bool found = false;
        for (const auto& cam : cameras_) {
            if (cam.symbolicLink == symbolicLink) {
                found = true;
                break;
            }
        }
        if (!found) {
            return makeError(ErrorCode::NotFound, "Camera not found");
        }
        status_.camera = capture::CameraStatus::Running;
        snap           = status_;
    }
    notifyStatus(snap);
    return {};
}

std::vector<capture::CameraMode> SyntheticEngineController::cameraModes() const {
    std::scoped_lock lock(mutex_);
    return modes_;
}

Result<void> SyntheticEngineController::setCameraMode(const capture::CameraMode& mode) {
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        status_.cameraMode = mode;
        status_.captureFps = static_cast<float>(mode.rate.fps());
        snap               = status_;
    }
    notifyStatus(snap);
    return {};
}

std::optional<capture::ControlRange> SyntheticEngineController::cameraControlRange(
    capture::CameraControl control) const {
    switch (control) {
        case capture::CameraControl::PreferFrameRate:
        case capture::CameraControl::ExposureAuto:
        case capture::CameraControl::WhiteBalanceAuto:
            return capture::ControlRange{.min = 0, .max = 1, .step = 1, .defaultValue = 1};
        case capture::CameraControl::Exposure:
            return capture::ControlRange{.min = -11, .max = -2, .step = 1, .defaultValue = -5};
        case capture::CameraControl::WhiteBalance:
            return capture::ControlRange{.min = 2800, .max = 6500, .step = 100, .defaultValue = 4800};
        case capture::CameraControl::Brightness:
        case capture::CameraControl::Contrast:
            return capture::ControlRange{.min = 0, .max = 255, .step = 1, .defaultValue = 128};
        default:
            return std::nullopt;
    }
}

Result<std::int32_t> SyntheticEngineController::cameraControl(capture::CameraControl control) const {
    std::scoped_lock lock(mutex_);
    const auto it = controls_.find(control);
    if (it == controls_.end()) {
        return makeError(ErrorCode::Unsupported, "Camera control not supported");
    }
    return it->second;
}

Result<void> SyntheticEngineController::setCameraControl(capture::CameraControl control,
                                                         std::int32_t value) {
    const auto range = cameraControlRange(control);
    if (!range) {
        return makeError(ErrorCode::Unsupported, "Camera control not supported");
    }
    if (value < range->min || value > range->max) {
        return makeError(ErrorCode::InvalidArgument, "Camera control value out of range");
    }
    std::scoped_lock lock(mutex_);
    controls_[control] = value;
    return {};
}

void SyntheticEngineController::setOutputSource(output::OutputSource source) {
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        status_.requestedSource = source;
        if (source == output::OutputSource::Processed) {
            // Per docs/api/app.md: selecting Processed clears a Latched fault.
            status_.outputFault = app::OutputFault::None;
            status_.lastFault.clear();
            status_.effectiveSource = output::OutputSource::Processed;
        } else {
            status_.effectiveSource = output::OutputSource::Clean;
        }
        snap = status_;
    }
    notifyStatus(snap);
}

Result<void> SyntheticEngineController::setEmergencyHotkey(const app::HotkeyBinding& binding) {
    if (binding.virtualKey == 0) {
        return makeError(ErrorCode::InvalidArgument, "Hotkey virtualKey must be non-zero");
    }
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        status_.emergencyHotkey           = binding;
        status_.emergencyHotkeyRegistered = true;
        snap                              = status_;
    }
    notifyStatus(snap);
    return {};
}

std::vector<vfx::EffectDescriptor> SyntheticEngineController::availableEffects() const {
    std::scoped_lock lock(mutex_);
    return registry_.descriptors();
}

vfx::LayerStack SyntheticEngineController::layerStack() const {
    std::scoped_lock lock(mutex_);
    return layerStack_;
}

void SyntheticEngineController::setLayerStack(vfx::LayerStack stack) {
    vfx::LayerStack snap;
    {
        std::scoped_lock lock(mutex_);
        layerStack_ = std::move(stack);
        snap        = layerStack_;
    }
    notifyLayerStack(snap);
}

Subscription SyntheticEngineController::onLayerStackChanged(
    std::function<void(const vfx::LayerStack&)> callback) {
    if (!callback) return {};
    std::uint64_t id = 0;
    {
        std::scoped_lock lock(mutex_);
        id = nextSubId_++;
        layerSubs_.emplace(id, std::move(callback));
    }
    return Subscription([this, id] {
        std::scoped_lock lock(mutex_);
        layerSubs_.erase(id);
    });
}

void SyntheticEngineController::triggerEffect(const std::string& /*layerId*/) {
    std::scoped_lock lock(mutex_);
    ++triggerCount_;
}

std::vector<gesture::GestureDescriptor> SyntheticEngineController::availableGestures() const {
    std::scoped_lock lock(mutex_);
    return gestures_;
}

std::vector<gesture::GestureMapping> SyntheticEngineController::gestureMappings() const {
    std::scoped_lock lock(mutex_);
    return gestureMappings_;
}

void SyntheticEngineController::setGestureMappings(std::vector<gesture::GestureMapping> mappings) {
    std::scoped_lock lock(mutex_);
    gestureMappings_ = std::move(mappings);
}

void SyntheticEngineController::requestDisappear() {
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        status_.presence = compositor::PresenceState::Disappeared;
        snap             = status_;
    }
    notifyStatus(snap);
}

void SyntheticEngineController::requestReappear() {
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        status_.presence = compositor::PresenceState::Visible;
        snap             = status_;
    }
    notifyStatus(snap);
}

Result<void> SyntheticEngineController::captureBackgroundPlate() {
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        status_.hasBackgroundPlate = true;
        snap                       = status_;
    }
    notifyStatus(snap);
    return {};
}

void SyntheticEngineController::clearBackgroundPlate() {
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        status_.hasBackgroundPlate = false;
        snap                       = status_;
    }
    notifyStatus(snap);
}

void SyntheticEngineController::setPreviewEnabled(bool enabled) {
    std::scoped_lock lock(mutex_);
    previewEnabled_ = enabled;
}

Result<app::PreviewSurface> SyntheticEngineController::previewSurface() const {
    return makeError(ErrorCode::Unsupported,
                     "Shared D3D11 PreviewSurface is provided by app::Pipeline after P7");
}

std::optional<app::PreviewFrame> SyntheticEngineController::latestPreviewFrame() const {
    return std::nullopt;
}

app::EngineStatus SyntheticEngineController::status() const {
    std::scoped_lock lock(mutex_);
    return status_;
}

Subscription SyntheticEngineController::onStatusChanged(
    std::function<void(const app::EngineStatus&)> callback) {
    if (!callback) return {};
    std::uint64_t id = 0;
    {
        std::scoped_lock lock(mutex_);
        id = nextSubId_++;
        statusSubs_.emplace(id, std::move(callback));
    }
    return Subscription([this, id] {
        std::scoped_lock lock(mutex_);
        statusSubs_.erase(id);
    });
}

void SyntheticEngineController::updateTelemetry(float fps, float gpuFrameMs) {
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        status_.outputFps  = fps;
        status_.gpuFrameMs = gpuFrameMs;
        snap               = status_;
    }
    notifyStatus(snap);
}

void SyntheticEngineController::setVirtualCameraConnected(bool connected) {
    simulateVirtualCameraState(
        connected ? app::VirtualCameraState::Streaming : app::VirtualCameraState::Idle,
        connected ? "NV12 1920x1080 at 60 fps" : std::string{});
}

void SyntheticEngineController::simulateVirtualCameraState(app::VirtualCameraState state,
                                                           std::string             format,
                                                           std::string             error) {
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        status_.virtualCamera          = state;
        status_.virtualCameraConnected = (state == app::VirtualCameraState::Streaming);
        status_.virtualCameraFormat    = std::move(format);
        status_.lastVirtualCameraError = std::move(error);
        snap                           = status_;
    }
    notifyStatus(snap);
}

void SyntheticEngineController::simulateOutputFault(app::OutputFault fault, std::string message) {
    app::EngineStatus snap;
    {
        std::scoped_lock lock(mutex_);
        status_.outputFault = fault;
        status_.lastFault   = std::move(message);
        if (fault != app::OutputFault::None) {
            status_.effectiveSource = output::OutputSource::Clean;
        } else {
            status_.effectiveSource = status_.requestedSource;
        }
        snap = status_;
    }
    notifyStatus(snap);
}

void SyntheticEngineController::simulateTrackingStatus(const tracking::TrackingStatus& tracking) {
    app::EngineStatus snap;
    {
        std::scoped_lock lk(mutex_);
        status_.tracking = tracking;
        snap             = status_;
    }
    notifyStatus(snap);
}

std::shared_ptr<const tracking::TrackingResult> SyntheticEngineController::latestTracking() const {
    std::scoped_lock lk(mutex_);
    return latestTracking_;
}

Subscription SyntheticEngineController::onGestureEvent(
    std::function<void(const gesture::GestureEvent&)> callback) {
    std::uint64_t id = 0;
    {
        std::scoped_lock lk(mutex_);
        id = nextSubId_++;
        gestureSubs_.emplace(id, std::move(callback));
    }
    return Subscription([this, id] {
        std::scoped_lock lk(mutex_);
        gestureSubs_.erase(id);
    });
}

void SyntheticEngineController::simulateTrackingResult(
    std::shared_ptr<const tracking::TrackingResult> result) {
    std::scoped_lock lk(mutex_);
    latestTracking_ = std::move(result);
}

void SyntheticEngineController::simulateGestureEvent(const gesture::GestureEvent& event) {
    std::vector<std::function<void(const gesture::GestureEvent&)>> callbacks;
    {
        std::scoped_lock lk(mutex_);
        callbacks.reserve(gestureSubs_.size());
        for (const auto& [_, cb] : gestureSubs_) {
            callbacks.push_back(cb);
        }
    }
    for (const auto& cb : callbacks) {
        if (cb) cb(event);
    }
}

bool SyntheticEngineController::previewEnabled() const noexcept {
    std::scoped_lock lock(mutex_);
    return previewEnabled_;
}

std::uint64_t SyntheticEngineController::triggerCount() const noexcept {
    std::scoped_lock lock(mutex_);
    return triggerCount_;
}

void SyntheticEngineController::notifyStatus(const app::EngineStatus& snapshot) {
    std::vector<std::function<void(const app::EngineStatus&)>> subs;
    {
        std::scoped_lock lock(mutex_);
        subs.reserve(statusSubs_.size());
        for (const auto& [_, fn] : statusSubs_) {
            subs.push_back(fn);
        }
    }
    for (const auto& fn : subs) {
        fn(snapshot);
    }
}

void SyntheticEngineController::notifyLayerStack(const vfx::LayerStack& snapshot) {
    std::vector<std::function<void(const vfx::LayerStack&)>> subs;
    {
        std::scoped_lock lock(mutex_);
        subs.reserve(layerSubs_.size());
        for (const auto& [_, fn] : layerSubs_) {
            subs.push_back(fn);
        }
    }
    for (const auto& fn : subs) {
        fn(snapshot);
    }
}

}  // namespace danji::ui
