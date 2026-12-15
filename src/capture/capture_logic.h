// Pure capture logic (no Media Foundation), unit-tested in tests/unit/capture.
#pragma once

#include <danji/capture/camera_source.h>

#include <array>
#include <atomic>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace danji::capture::detail {

// One native media type of the camera's video stream.
struct NativeType {
    Size2D         size{};
    FrameRate      rate{};
    CameraEncoding encoding = CameraEncoding::Other;
};

// Encoding preference for capture: Frame Server's decoded NV12 first (ADR-0004),
// then YUY2 (the source reader converts it), then MJPEG (MF decodes in process).
[[nodiscard]] int encodingRank(CameraEncoding e) noexcept;

// Distinct size/rate combinations with the best encoding offered for each,
// sorted by pixel count, then frame rate, both descending.
[[nodiscard]] std::vector<CameraMode> collapseModes(std::span<const NativeType> types);

// Index of the native type to select for `mode`: same size and rate (rates
// compared as fps within 0.5%), best encoding. nullopt if none matches.
[[nodiscard]] std::optional<std::size_t> pickNativeType(std::span<const NativeType> types,
                                                        const CameraMode& mode);

// Longest exposure that fits one frame period, in the camera's log2-seconds
// units: floor(log2(1 / fps)). 60 fps -> -6 (15.6 ms), 30 fps -> -5 (31.3 ms).
[[nodiscard]] int frameRateExposure(FrameRate rate) noexcept;

// Mean of a sparse grid of Y samples (0-255): cheap enough for every few frames.
[[nodiscard]] float meanLuma(const std::byte* y, std::uint32_t pitch, Size2D size) noexcept;

// Auto exposure capped at the frame period (PreferFrameRate). With manual
// exposure the Brio stops managing gain, so the source runs this loop itself.
struct ExposureSetting {
    long exposure = 0;  // log2 seconds
    long gain = 0;
    friend constexpr bool operator==(const ExposureSetting&, const ExposureSetting&) = default;
};
struct ExposureLimits {
    long exposureMin = 0, exposureMax = 0;  // exposureMax = the frame-period cap
    long gainMin = 0, gainMax = 0;
};
inline constexpr float kTargetLuma = 110.f;
// One step toward `target`. Too dark: longer exposure up to the cap, then more
// gain. Too bright: less gain, then shorter exposure. nullopt inside the dead
// band or when the limits are reached.
[[nodiscard]] std::optional<ExposureSetting> autoExposureStep(ExposureSetting current, const ExposureLimits& limits,
                                                              float meanLuma, float target = kTargetLuma) noexcept;

// USB IDs from a device symbolic link ("...usb#vid_046d&pid_085e&..."). 0 if absent.
struct UsbIds {
    std::uint16_t vendor = 0;
    std::uint16_t product = 0;
};
[[nodiscard]] UsbIds parseUsbIds(std::wstring_view symbolicLink) noexcept;

// Media Foundation system time (QPC in 100 ns units) to the engine clock.
// MSVC's steady_clock is QPC-based with the same epoch, so this is exact.
[[nodiscard]] Timestamp fromMfTime(long long hundredNs) noexcept;

// Delivered frame rate over the last second. record() on one thread,
// fps() from any thread. No allocation.
class FrameRateMeter {
public:
    void record(Timestamp arrival) noexcept;
    void reset() noexcept;
    [[nodiscard]] float fps() const noexcept { return fps_.load(std::memory_order_relaxed); }

private:
    static constexpr std::size_t kSlots = 256;  // > 1 s of frames at up to 240 fps
    std::array<Timestamp, kSlots> arrivals_{};
    std::size_t                   head_ = 0;
    std::size_t                   count_ = 0;
    std::atomic<float>            fps_{0.f};
};

}  // namespace danji::capture::detail
