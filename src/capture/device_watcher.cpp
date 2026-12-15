#include <danji/capture/device_watcher.h>

#include <windows.h>

#include <cfgmgr32.h>
#include <initguid.h>
#include <ks.h>
#include <ksmedia.h>

namespace danji::capture {
namespace {

class CmDeviceWatcher final : public DeviceWatcher {
public:
    explicit CmDeviceWatcher(DeviceChangeCallback onChange) : onChange_(std::move(onChange)) {}
    ~CmDeviceWatcher() override {
        // CM_Unregister_Notification waits for callbacks in progress to finish.
        if (handle_ != nullptr) ::CM_Unregister_Notification(handle_);
    }
    CmDeviceWatcher(const CmDeviceWatcher&) = delete;
    CmDeviceWatcher& operator=(const CmDeviceWatcher&) = delete;

    Result<void> registerFor() {
        CM_NOTIFY_FILTER filter{};
        filter.cbSize = sizeof(filter);
        filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
        filter.u.DeviceInterface.ClassGuid = KSCATEGORY_VIDEO_CAMERA;
        const CONFIGRET cr = ::CM_Register_Notification(&filter, this, &CmDeviceWatcher::callback, &handle_);
        if (cr != CR_SUCCESS) {
            return makeError(ErrorCode::Platform, "CM_Register_Notification failed", static_cast<std::int64_t>(cr));
        }
        return {};
    }

private:
    static DWORD CALLBACK callback(HCMNOTIFICATION, PVOID context, CM_NOTIFY_ACTION action,
                                   PCM_NOTIFY_EVENT_DATA data, DWORD) {
        auto* self = static_cast<CmDeviceWatcher*>(context);
        if (data == nullptr || data->FilterType != CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE) return ERROR_SUCCESS;
        const std::wstring link(data->u.DeviceInterface.SymbolicLink);
        if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL) self->onChange_(DeviceChange::Arrived, link);
        else if (action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL) self->onChange_(DeviceChange::Removed, link);
        return ERROR_SUCCESS;
    }

    DeviceChangeCallback onChange_;
    HCMNOTIFICATION      handle_ = nullptr;
};

}  // namespace

Result<std::unique_ptr<DeviceWatcher>> DeviceWatcher::create(DeviceChangeCallback onChange) {
    auto watcher = std::make_unique<CmDeviceWatcher>(std::move(onChange));
    if (auto r = watcher->registerFor(); !r) return std::unexpected(r.error());
    return std::unique_ptr<DeviceWatcher>(std::move(watcher));
}

}  // namespace danji::capture
