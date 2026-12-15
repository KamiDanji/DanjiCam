// Danji Cam — the only API the Qt UI uses to drive the engine (ADR-0008).
// Contract header: see docs/api/app.md. Qt-free; the UI adapts it to QML.
#pragma once

#include <danji/capture/camera_source.h>
#include <danji/compositor/compositor.h>
#include <danji/core/types.h>
#include <danji/gesture/gesture.h>
#include <danji/output/output.h>
#include <danji/vfx/effect.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace danji::app {

struct EngineStatus {
    capture::CameraStatus        camera = capture::CameraStatus::Stopped;
    std::optional<capture::CameraMode> cameraMode;
    output::OutputSource         requestedSource = output::OutputSource::Processed;
    output::OutputSource         effectiveSource = output::OutputSource::Processed;
    compositor::PresenceState    presence = compositor::PresenceState::Visible;
    bool                         virtualCameraConnected = false;
    float                        outputFps = 0.f;
    float                        gpuFrameMs = 0.f;
    std::string                  governorLevel;
};

// Thread-safe facade. Commands are queued to the engine; status is a snapshot.
class EngineController {
public:
    virtual ~EngineController() = default;

    [[nodiscard]] virtual std::vector<capture::CameraDeviceInfo> cameras() const = 0;
    virtual Result<void> selectCamera(const std::wstring& symbolicLink) = 0;
    virtual Result<void> setCameraMode(const capture::CameraMode& mode) = 0;

    virtual void setOutputSource(output::OutputSource source) = 0;  // emergency toggle path
    virtual void setLayerStack(vfx::LayerStack stack) = 0;
    virtual void setGestureMappings(std::vector<gesture::GestureMapping> mappings) = 0;
    virtual void requestDisappear() = 0;
    virtual void requestReappear() = 0;
    virtual Result<void> captureBackgroundPlate() = 0;

    [[nodiscard]] virtual EngineStatus status() const = 0;
    // Invoked on an engine thread; the UI must marshal to its own thread.
    virtual void onStatusChanged(std::function<void(const EngineStatus&)> callback) = 0;
};

}  // namespace danji::app
