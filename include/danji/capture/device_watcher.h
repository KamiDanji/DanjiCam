// Danji Cam — camera arrival and removal notifications (FR-06, ARCHITECTURE §10).
#pragma once

#include <danji/core/types.h>

#include <functional>
#include <memory>
#include <string>

namespace danji::capture {

enum class DeviceChange : std::uint8_t { Arrived, Removed };

// Called on a system thread pool thread. MUST NOT block; post to the control thread.
// `symbolicLink` matches CameraDeviceInfo::symbolicLink (compare case-insensitively).
using DeviceChangeCallback = std::function<void(DeviceChange, const std::wstring& symbolicLink)>;

// Watches video camera interfaces (KSCATEGORY_VIDEO_CAMERA) while alive.
// Destruction waits for any callback in progress.
class DeviceWatcher {
public:
    [[nodiscard]] static Result<std::unique_ptr<DeviceWatcher>> create(DeviceChangeCallback onChange);
    virtual ~DeviceWatcher() = default;
};

}  // namespace danji::capture
