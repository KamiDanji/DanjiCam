// Danji Cam — camera capture boundary (FR-06, FR-07).
// Contract header: see docs/api/capture.md. Implementation: src/capture (Media Foundation, ADR-0004).
#pragma once

#include <danji/core/types.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace danji::capture {

enum class CameraEncoding : std::uint8_t { MJPEG, NV12, YUY2, Other };

struct CameraMode {
    Size2D         size{};
    FrameRate      rate{};
    CameraEncoding encoding = CameraEncoding::Other;  // best native encoding offered at this size/rate
    friend constexpr bool operator==(const CameraMode&, const CameraMode&) = default;
};

struct CameraDeviceInfo {
    std::wstring  symbolicLink;   // stable device identity
    std::wstring  friendlyName;
    std::uint16_t usbVendorId  = 0;
    std::uint16_t usbProductId = 0;
    [[nodiscard]] bool isLogitech() const noexcept { return usbVendorId == 0x046D; }
};

enum class CameraControl : std::uint8_t {
    Exposure, ExposureAuto, WhiteBalance, WhiteBalanceAuto, Focus, FocusAuto,
    Zoom, Pan, Tilt, Brightness, Contrast, Gain, PowerLineFrequency,
    // 0/1. When on, the camera never lengthens exposure past the frame period:
    // auto-exposure priority off, manual exposure of floor(log2(1 / fps)) seconds.
    // P1: the Brio's auto exposure drops "60 fps" modes to 15-40 fps in room light.
    // The previous exposure settings are restored when this is turned off or the
    // camera is closed, because camera settings persist for every app.
    PreferFrameRate,
};

struct ControlRange {
    std::int32_t min = 0, max = 0, step = 1, defaultValue = 0;
};

enum class CameraStatus : std::uint8_t { Stopped, Starting, Running, Lost, Busy, Error };

// One NV12 camera frame in system memory, as Windows Frame Server delivers it
// (ADR-0004, P1). The planes stay valid while the CameraFramePtr is alive; it
// keeps the underlying Media Foundation buffer locked, so no copy is made.
// Hold frames briefly: the camera has a small pool of buffers (M1_PLAN: at most 2).
struct CameraFrame {
    FrameId          id{};
    Timestamp        captureTime{};  // exposure time in the Clock (QPC) domain
    Size2D           size{};
    std::uint32_t    pitch = 0;      // bytes per row, both planes
    const std::byte* y  = nullptr;   // size.height rows
    const std::byte* uv = nullptr;   // size.height / 2 rows of interleaved U, V
};
using CameraFramePtr = std::shared_ptr<const CameraFrame>;

// Called on the capture thread for every frame. MUST NOT block.
using FrameCallback  = std::function<void(CameraFramePtr)>;
// Called on the capture thread (or inside start()/stop()) on every status change.
using StatusCallback = std::function<void(CameraStatus, const Error*)>;

// One opened camera device. Owned by app::Pipeline. Not thread-safe except
// where noted; call from the control thread.
class ICameraSource {
public:
    virtual ~ICameraSource() = default;

    [[nodiscard]] virtual const CameraDeviceInfo& device() const noexcept = 0;
    // Distinct size/rate combinations, largest and fastest first.
    [[nodiscard]] virtual std::vector<CameraMode> supportedModes() const = 0;

    // Starts streaming in `mode` (size and rate are matched; encoding is ignored).
    // Frames go to onFrame until stop(). The callbacks must outlive stop().
    virtual Result<void> start(const CameraMode& mode, FrameCallback onFrame,
                               StatusCallback onStatus) = 0;
    // Restarts streaming in another mode with the same callbacks. Consumers keep
    // the last frame meanwhile (FR-07).
    virtual Result<void> switchMode(const CameraMode& mode) = 0;
    // Stops streaming. No callback runs after it returns. Safe to call twice.
    virtual void stop() noexcept = 0;

    [[nodiscard]] virtual std::optional<ControlRange> controlRange(CameraControl) const = 0;
    virtual Result<void> setControl(CameraControl, std::int32_t value) = 0;
    [[nodiscard]] virtual Result<std::int32_t> control(CameraControl) const = 0;

    [[nodiscard]] virtual CameraStatus status() const noexcept = 0;            // thread-safe
    [[nodiscard]] virtual std::optional<CameraMode> currentMode() const = 0;
    // Frames per second actually delivered over the last second (thread-safe).
    // Lower than the mode's rate usually means the camera is lengthening exposure.
    [[nodiscard]] virtual float deliveredFrameRate() const noexcept = 0;
};

// Video capture devices present now. The calling thread must have COM initialized.
[[nodiscard]] Result<std::vector<CameraDeviceInfo>> enumerateCameras();

// Opens a device through Media Foundation (Frame Server). Fails with DeviceRemoved
// if it is gone. The calling thread must have COM initialized.
[[nodiscard]] Result<std::unique_ptr<ICameraSource>> openCamera(const CameraDeviceInfo& device);

// A camera that renders a moving NV12 test pattern on its own thread, for tests
// and for running without hardware.
[[nodiscard]] std::unique_ptr<ICameraSource> makeSyntheticCamera(std::vector<CameraMode> modes);

}  // namespace danji::capture
