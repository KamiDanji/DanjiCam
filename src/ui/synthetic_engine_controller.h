// Danji Cam — Standalone synthetic EngineController adapter for UI development & tests.
// Implements danji::app::EngineController until M1/M3's real app::Pipeline lands.
#pragma once

#include <danji/app/engine_controller.h>
#include <danji/vfx/registry.h>

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace danji::ui {

class SyntheticEngineController final : public app::EngineController {
public:
    SyntheticEngineController();

    // ---- Camera (FR-06, FR-07) ----
    [[nodiscard]] std::vector<capture::CameraDeviceInfo> cameras() const override;
    Result<void> selectCamera(const std::wstring& symbolicLink) override;
    [[nodiscard]] std::vector<capture::CameraMode> cameraModes() const override;
    Result<void> setCameraMode(const capture::CameraMode& mode) override;
    [[nodiscard]] std::optional<capture::ControlRange> cameraControlRange(
        capture::CameraControl control) const override;
    [[nodiscard]] Result<std::int32_t> cameraControl(capture::CameraControl control) const override;
    Result<void> setCameraControl(capture::CameraControl control, std::int32_t value) override;

    // ---- Output and emergency toggle (FR-20, EM-01..04) ----
    void         setOutputSource(output::OutputSource source) override;
    Result<void> setEmergencyHotkey(const app::HotkeyBinding& binding) override;

    // ---- Effects and layers (FR-11, FR-13) ----
    [[nodiscard]] std::vector<vfx::EffectDescriptor> availableEffects() const override;
    [[nodiscard]] vfx::LayerStack                    layerStack() const override;
    void                                             setLayerStack(vfx::LayerStack stack) override;
    [[nodiscard]] Subscription onLayerStackChanged(
        std::function<void(const vfx::LayerStack&)> callback) override;
    void triggerEffect(const std::string& layerId) override;

    // ---- Gestures (FR-10) ----
    [[nodiscard]] std::vector<gesture::GestureDescriptor> availableGestures() const override;
    [[nodiscard]] std::vector<gesture::GestureMapping>    gestureMappings() const override;
    void setGestureMappings(std::vector<gesture::GestureMapping> mappings) override;

    // ---- Disappearance (FR-12) ----
    void         requestDisappear() override;
    void         requestReappear() override;
    Result<void> captureBackgroundPlate() override;
    void         clearBackgroundPlate() override;

    // ---- Preview (PROVISIONAL, P7) ----
    void                                      setPreviewEnabled(bool enabled) override;
    [[nodiscard]] Result<app::PreviewSurface> previewSurface() const override;
    [[nodiscard]] std::optional<app::PreviewFrame> latestPreviewFrame() const override;

    // ---- Tracking in the Studio (M2.6) ----
    [[nodiscard]] std::shared_ptr<const tracking::TrackingResult> latestTracking() const override;
    [[nodiscard]] Subscription onGestureEvent(
        std::function<void(const gesture::GestureEvent&)> callback) override;

    // ---- Status ----
    [[nodiscard]] app::EngineStatus status() const override;
    [[nodiscard]] Subscription onStatusChanged(
        std::function<void(const app::EngineStatus&)> callback) override;

    // ---- Prototype / test helpers ----
    void updateTelemetry(float fps, float gpuFrameMs);
    void setVirtualCameraConnected(bool connected);
    void simulateVirtualCameraState(app::VirtualCameraState state, std::string format = {},
                                    std::string error = {});
    void simulateOutputFault(app::OutputFault fault, std::string message);
    void simulateTrackingStatus(const tracking::TrackingStatus& tracking);
    void simulateTrackingResult(std::shared_ptr<const tracking::TrackingResult> result);
    void simulateGestureEvent(const gesture::GestureEvent& event);
    [[nodiscard]] bool previewEnabled() const noexcept;
    [[nodiscard]] std::uint64_t triggerCount() const noexcept;

private:
    void notifyStatus(const app::EngineStatus& snapshot);
    void notifyLayerStack(const vfx::LayerStack& snapshot);

    mutable std::mutex mutex_;

    vfx::EffectRegistry registry_;
    vfx::LayerStack     layerStack_;

    std::vector<capture::CameraDeviceInfo>        cameras_;
    std::vector<capture::CameraMode>              modes_;
    std::map<capture::CameraControl, std::int32_t> controls_;
    std::vector<gesture::GestureDescriptor>       gestures_;
    std::vector<gesture::GestureMapping>          gestureMappings_;

    app::EngineStatus status_{};
    bool              previewEnabled_ = true;
    std::uint64_t     triggerCount_   = 0;

    std::uint64_t nextSubId_ = 1;
    std::shared_ptr<const tracking::TrackingResult> latestTracking_;
    std::map<std::uint64_t, std::function<void(const app::EngineStatus&)>>     statusSubs_;
    std::map<std::uint64_t, std::function<void(const vfx::LayerStack&)>>       layerSubs_;
    std::map<std::uint64_t, std::function<void(const gesture::GestureEvent&)>> gestureSubs_;
};

}  // namespace danji::ui
