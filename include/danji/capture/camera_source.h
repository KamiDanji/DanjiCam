// Danji Cam — camera capture boundary (FR-06, FR-07).
// Contract header: see docs/api/capture.md. Implementation: src/capture (Media Foundation, ADR-0004).
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_frame.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace danji::capture {

enum class CameraEncoding : std::uint8_t { MJPEG, NV12, YUY2, Other };

struct CameraMode {
    Size2D         size{};
    FrameRate      rate{};
    CameraEncoding encoding = CameraEncoding::Other;
    friend constexpr bool operator==(const CameraMode&, const CameraMode&) = default;
};

struct CameraDeviceInfo {
    std::wstring symbolicLink;   // stable device identity
    std::wstring friendlyName;
    std::uint16_t usbVendorId  = 0;
    std::uint16_t usbProductId = 0;
    [[nodiscard]] bool isLogitech() const noexcept { return usbVendorId == 0x046D; }
};

enum class CameraControl : std::uint8_t {
    Exposure, ExposureAuto, WhiteBalance, WhiteBalanceAuto, Focus, FocusAuto,
    Zoom, Pan, Tilt, Brightness, Contrast, Gain, PowerLineFrequency,
};

struct ControlRange {
    std::int32_t min = 0, max = 0, step = 1, defaultValue = 0;
};

enum class CameraStatus : std::uint8_t { Stopped, Starting, Running, Lost, Busy, Error };

// Called on the capture thread for every decoded/converted frame.
// MUST NOT block. The frame is GPU-resident on the engine D3D11 device.
using FrameCallback  = std::function<void(gpu::GpuFramePtr)>;
using StatusCallback = std::function<void(CameraStatus, const Error*)>;

// One opened camera device. Owned by app::Pipeline. Not thread-safe except
// where noted; call from the control thread.
class ICameraSource {
public:
    virtual ~ICameraSource() = default;

    [[nodiscard]] virtual const CameraDeviceInfo& device() const noexcept = 0;
    [[nodiscard]] virtual std::vector<CameraMode> supportedModes() const = 0;

    // Starts streaming in `mode`. Frames are delivered to onFrame until stop().
    virtual Result<void> start(const CameraMode& mode, FrameCallback onFrame,
                               StatusCallback onStatus) = 0;
    // Switches mode without tearing down consumers (output holds last frame meanwhile).
    virtual Result<void> switchMode(const CameraMode& mode) = 0;
    virtual void stop() noexcept = 0;

    [[nodiscard]] virtual std::optional<ControlRange> controlRange(CameraControl) const = 0;
    virtual Result<void> setControl(CameraControl, std::int32_t value) = 0;
    [[nodiscard]] virtual Result<std::int32_t> control(CameraControl) const = 0;

    [[nodiscard]] virtual CameraStatus status() const noexcept = 0;  // thread-safe
};

}  // namespace danji::capture
