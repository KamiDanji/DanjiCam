// Danji Cam — the only API the Qt UI uses to drive the engine (ADR-0008).
// Contract header: see docs/api/app.md. Qt-free; the UI adapts it to QML.
#pragma once

#include <danji/capture/camera_source.h>
#include <danji/compositor/compositor.h>
#include <danji/core/subscription.h>
#include <danji/core/types.h>
#include <danji/gesture/gesture.h>
#include <danji/gpu/gpu_frame.h>
#include <danji/output/output.h>
#include <danji/tracking/tracking_engine.h>
#include <danji/vfx/effect.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace danji::app {

// Automatic fallback state of the Processed path (ARCHITECTURE §7.4). Distinct
// from the user's emergency toggle, which is OutputSource::Clean in `requestedSource`.
enum class OutputFault : std::uint8_t {
    None,      // Processed is healthy (or Clean was requested by the user)
    Degraded,  // transient: Clean is emitted for some ticks, recovers by itself
    Latched,   // Clean is held until the user selects Processed again
};

// The "Danji Cam" virtual camera (FR-14, M4).
enum class VirtualCameraState : std::uint8_t {
    Off,           // disabled (EngineOptions::virtualCamera = false)
    NotInstalled,  // danjicam_vcam.dll is not registered: run the installer / tools/vcam/register.ps1
    Busy,          // another Danji Cam feeds the camera
    Idle,          // installed and ready; no app is watching
    Streaming,     // an app (Discord, ...) is receiving frames; see virtualCameraFormat
    Error,         // see lastVirtualCameraError
};

// A global hotkey: MOD_* flags (MOD_CONTROL, MOD_ALT, MOD_SHIFT, MOD_WIN) plus a virtual-key code.
struct HotkeyBinding {
    std::uint32_t modifiers = 0;
    std::uint32_t virtualKey = 0;
    friend constexpr bool operator==(const HotkeyBinding&, const HotkeyBinding&) = default;
};

struct EngineStatus {
    // Camera
    capture::CameraStatus              camera = capture::CameraStatus::Stopped;
    std::optional<capture::CameraMode> cameraMode;
    float                              captureFps = 0.f;
    std::uint64_t                      droppedFrames = 0;  // camera frames evicted unprocessed

    // Output (EM-01..04). The UI always shows effectiveSource (EM acceptance criterion 5).
    output::OutputSource requestedSource = output::OutputSource::Processed;
    output::OutputSource effectiveSource = output::OutputSource::Processed;
    OutputFault          outputFault = OutputFault::None;
    std::string          lastFault;                 // human-readable; empty when None
    bool                 virtualCameraConnected = false;  // == (virtualCamera == Streaming)
    VirtualCameraState   virtualCamera = VirtualCameraState::Off;
    std::string          virtualCameraFormat;     // while streaming, e.g. "NV12 1920x1080 at 60 fps"
    std::string          lastVirtualCameraError;
    float                outputFps = 0.f;
    float                gpuFrameMs = 0.f;
    std::string          governorLevel;

    // Emergency hotkey (EM-03, ADR-0011). On a conflict the UI warns and offers a rebind.
    HotkeyBinding emergencyHotkey{};             // the configured binding
    bool          emergencyHotkeyRegistered = false;
    std::string   emergencyHotkeyDisplay;         // e.g. "Ctrl+Alt+0"

    // Tracking (FR-09, M2.4): state, provider, rate and latency.
    tracking::TrackingStatus tracking{};

    // Disappearance (FR-12)
    compositor::PresenceState presence = compositor::PresenceState::Visible;
    bool                      hasBackgroundPlate = false;
};

// ---- Live preview (ARCHITECTURE §4.10) — PROVISIONAL until prototype P7 ----
// The engine renders the post-router output into a small ring of shared
// textures and signals a shared fence. The UI opens the handles once per
// `generation` on its own D3D11 device (OpenSharedResource1 / OpenSharedFence),
// then each UI frame: polls latestPreviewFrame(), GPU-waits on the fence value,
// and copies the slot into its own texture right away. The engine does not
// rewrite a slot until kPreviewSlots - 1 newer frames have been published.
inline constexpr std::size_t kPreviewSlots = 3;

struct PreviewSurface {
    std::array<HANDLE, kPreviewSlots> textures{};  // shared NT handles; engine-owned
    HANDLE           fence = nullptr;              // shared NT handle of an ID3D11Fence; engine-owned
    Size2D           size{};
    // R8G8B8A8_UNORM_SRGB: same typeless family as QQuickRhiItem's RGBA8 color
    // buffer, so the UI can CopyResource it (Qt has no BGRA option; #22). The
    // bytes are sRGB-encoded, which is what the UI's non-sRGB RGBA8 buffer shows.
    gpu::PixelFormat format = gpu::PixelFormat::RGBA8_sRGB;
    std::uint64_t    generation = 0;               // changes on device loss / resize; reopen then
};

struct PreviewFrame {
    std::uint32_t           slot = 0;        // index into PreviewSurface::textures
    std::uint64_t           fenceValue = 0;  // GPU-wait for this before reading the slot
    std::uint64_t           generation = 0;  // must match the opened PreviewSurface
    output::OutputFrameInfo info{};          // includes requested/effective source
};

// Thread-safe facade. Commands are queued to the engine; queries return snapshots.
// Every callback runs on an engine thread; the UI marshals to its own thread.
// Destroying the returned Subscription guarantees the callback no longer runs.
class EngineController {
public:
    virtual ~EngineController() = default;

    // ---- Camera (FR-06, FR-07) ----
    // Includes the synthetic test camera when the developer setting enables it.
    [[nodiscard]] virtual std::vector<capture::CameraDeviceInfo> cameras() const = 0;
    virtual Result<void> selectCamera(const std::wstring& symbolicLink) = 0;
    // Modes offered by the selected camera; empty when no camera is selected.
    [[nodiscard]] virtual std::vector<capture::CameraMode> cameraModes() const = 0;
    virtual Result<void> setCameraMode(const capture::CameraMode& mode) = 0;
    // nullopt range = unsupported by the selected camera.
    // Locking exposure/white balance = set *Auto to 0, then set the value.
    [[nodiscard]] virtual std::optional<capture::ControlRange> cameraControlRange(
        capture::CameraControl control) const = 0;
    [[nodiscard]] virtual Result<std::int32_t> cameraControl(capture::CameraControl control) const = 0;
    virtual Result<void> setCameraControl(capture::CameraControl control, std::int32_t value) = 0;

    // ---- Output and emergency toggle (FR-20, EM-01..04) ----
    // UI path of the emergency toggle. Selecting Processed also clears a Latched fault.
    virtual void setOutputSource(output::OutputSource source) = 0;
    // Re-registers the global hotkey. Fails with DeviceBusy if another app holds it;
    // the previous binding then stays active.
    virtual Result<void> setEmergencyHotkey(const HotkeyBinding& binding) = 0;

    // ---- Effects and layers (FR-11, FR-13) ----
    [[nodiscard]] virtual std::vector<vfx::EffectDescriptor> availableEffects() const = 0;
    [[nodiscard]] virtual vfx::LayerStack layerStack() const = 0;
    virtual void setLayerStack(vfx::LayerStack stack) = 0;
    // Fires for every change, including gesture actions and preset switches.
    [[nodiscard]] virtual Subscription onLayerStackChanged(
        std::function<void(const vfx::LayerStack&)> callback) = 0;
    // Same as the TriggerEffect gesture action, for manual trigger buttons.
    virtual void triggerEffect(const std::string& layerId) = 0;

    // ---- Gestures (FR-10) ----
    [[nodiscard]] virtual std::vector<gesture::GestureDescriptor> availableGestures() const = 0;
    [[nodiscard]] virtual std::vector<gesture::GestureMapping> gestureMappings() const = 0;
    virtual void setGestureMappings(std::vector<gesture::GestureMapping> mappings) = 0;

    // ---- Tracking in the Studio (FR-09, FR-10, M2.6) ----
    // The newest tracking result, or null (tracking off, loading, or no result
    // yet). Non-blocking, an O(1) pointer copy: call it once per UI frame and skip
    // the work when the pointer has not changed. Conventions: docs/api/tracking.md.
    // `segmentation` lives on the engine's GPU device; the UI must not use it.
    // Defaults let controllers without tracking (the synthetic one) leave it out.
    [[nodiscard]] virtual std::shared_ptr<const tracking::TrackingResult> latestTracking() const {
        return nullptr;
    }
    // Begin and End events of every recognized gesture (not Hold), in capture
    // order, whether or not a mapping uses them. Called on the engine's control
    // thread: the callback must not block (post to the UI thread).
    [[nodiscard]] virtual Subscription onGestureEvent(std::function<void(const gesture::GestureEvent&)> callback) {
        (void)callback;
        return {};
    }

    // ---- Disappearance (FR-12) ----
    virtual void requestDisappear() = 0;
    virtual void requestReappear() = 0;
    virtual Result<void> captureBackgroundPlate() = 0;
    virtual void clearBackgroundPlate() = 0;

    // ---- Preview (PROVISIONAL, P7) ----
    // Pausing preview (e.g. window minimized while gaming, FR-17) stops its GPU work;
    // the virtual camera output is unaffected.
    virtual void setPreviewEnabled(bool enabled) = 0;
    [[nodiscard]] virtual Result<PreviewSurface> previewSurface() const = 0;
    // Cheap, non-blocking; call from the UI render thread once per UI frame.
    [[nodiscard]] virtual std::optional<PreviewFrame> latestPreviewFrame() const = 0;

    // ---- Status ----
    [[nodiscard]] virtual EngineStatus status() const = 0;
    [[nodiscard]] virtual Subscription onStatusChanged(
        std::function<void(const EngineStatus&)> callback) = 0;
};

}  // namespace danji::app
