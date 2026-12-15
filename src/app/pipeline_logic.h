// Danji Cam — pure helpers of the engine pipeline, unit-tested without hardware.
#pragma once

#include <danji/app/engine_controller.h>
#include <danji/capture/camera_source.h>
#include <danji/output/output.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace danji::app::detail {

inline constexpr std::wstring_view kSyntheticCameraLink = L"synthetic://camera";

// The mode a camera opens in when the user has not picked one:
// 1. the output size at least at the output rate; 2. the output size at any rate;
// 3. the fastest mode no taller than the output; 4. the first mode.
// `modes` is ordered largest and fastest first (ICameraSource::supportedModes).
[[nodiscard]] std::optional<capture::CameraMode> pickDefaultMode(const std::vector<capture::CameraMode>& modes,
                                                                 const output::OutputFormat& output);

// The mode in `modes` with the size and rate of `wanted` (encoding ignored).
[[nodiscard]] std::optional<capture::CameraMode> findMode(const std::vector<capture::CameraMode>& modes,
                                                          const capture::CameraMode& wanted);

// The mode to open: the user's `wanted` mode when the camera offers it, otherwise
// the default. The wanted mode is kept by the caller across reopens.
[[nodiscard]] std::optional<capture::CameraMode> chooseMode(const std::vector<capture::CameraMode>& modes,
                                                            const std::optional<capture::CameraMode>& wanted,
                                                            const output::OutputFormat& output);

// Device-interface paths differ in case between Media Foundation and the
// configuration manager, so they are compared without case.
[[nodiscard]] bool sameDevice(std::wstring_view a, std::wstring_view b) noexcept;

// The real camera to open at start: the first Logitech device, otherwise the first one.
[[nodiscard]] std::optional<capture::CameraDeviceInfo> pickDefaultCamera(
    const std::vector<capture::CameraDeviceInfo>& cameras);

// Ctrl+Alt+0 (ADR-0011) and its display text.
[[nodiscard]] HotkeyBinding defaultEmergencyHotkey() noexcept;
[[nodiscard]] std::string hotkeyDisplay(const HotkeyBinding& binding);

[[nodiscard]] std::string utf8(std::wstring_view wide);

// Camera frames the output thread replaced before uploading them.
[[nodiscard]] std::uint64_t droppedFrames(std::uint64_t delivered, std::uint64_t uploaded) noexcept;

}  // namespace danji::app::detail
