#include <danji/vcam/virtual_camera.h>
#include <danji/vcam/virtual_camera_ids.h>

#include <windows.h>
#include <mfapi.h>
#include <mfvirtualcamera.h>
#include <wrl/client.h>

#include <filesystem>

namespace danji::vcam {

using Microsoft::WRL::ComPtr;

std::wstring registeredSourcePath() {
    const std::wstring key = std::wstring(L"Software\\Classes\\CLSID\\") + kSourceClsid + L"\\InprocServer32";
    wchar_t path[MAX_PATH] = {};
    DWORD   bytes = sizeof(path);
    if (::RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, path, &bytes) !=
        ERROR_SUCCESS) {
        return {};
    }
    std::error_code ec;
    return std::filesystem::exists(path, ec) ? std::wstring(path) : std::wstring();
}

struct VirtualCamera::Impl {
    ComPtr<IMFVirtualCamera> camera;
    bool                     mfStarted = false;
    ~Impl() {
        if (camera) camera->Shutdown();  // System lifetime: stays listed
        camera.Reset();
        if (mfStarted) ::MFShutdown();
    }
};

namespace {

Result<ComPtr<IMFVirtualCamera>> createCamera(const wchar_t* clsid) {
    ComPtr<IMFVirtualCamera> camera;
    const HRESULT hr = ::MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_System,
                                               MFVirtualCameraAccess_CurrentUser, kFriendlyName, clsid, nullptr, 0,
                                               &camera);
    if (FAILED(hr)) return makeHResultError(hr, "MFCreateVirtualCamera");
    return camera;
}

}  // namespace

Result<std::unique_ptr<VirtualCamera>> VirtualCamera::create(const VirtualCameraOptions& options) {
    if (registeredSourcePath().empty()) {
        return makeError(ErrorCode::NotFound, "the virtual camera is not installed (run tools/vcam/register.ps1)");
    }
    std::unique_ptr<VirtualCamera> self(new VirtualCamera());
    self->impl_ = std::make_unique<Impl>();
    if (const HRESULT hr = ::MFStartup(MF_VERSION); FAILED(hr)) return makeHResultError(hr, "MFStartup");
    self->impl_->mfStarted = true;
    auto camera = createCamera(kSourceClsid);
    if (!camera) return std::unexpected(camera.error());
    self->impl_->camera = std::move(*camera);
    IMFVirtualCamera& c = *self->impl_->camera.Get();

    DWORD session = 0;
    ::ProcessIdToSessionId(::GetCurrentProcessId(), &session);
    GUID key{};
    HRESULT hr = ::CLSIDFromString(kSessionAttribute, &key);
    if (SUCCEEDED(hr)) hr = c.SetUINT32(key, session);
    if (SUCCEEDED(hr) && !options.nameSuffix.empty()) {
        hr = ::CLSIDFromString(kNameSuffixAttribute, &key);
        if (SUCCEEDED(hr)) hr = c.SetString(key, options.nameSuffix.c_str());
    }
    if (FAILED(hr)) return makeHResultError(hr, "virtual camera attributes");
    if (hr = c.Start(nullptr); FAILED(hr)) return makeHResultError(hr, "IMFVirtualCamera::Start");
    return self;
}

VirtualCamera::~VirtualCamera() = default;

Result<void> VirtualCamera::remove(const std::wstring& clsid) {
    if (const HRESULT hr = ::MFStartup(MF_VERSION); FAILED(hr)) return makeHResultError(hr, "MFStartup");
    auto camera = createCamera(clsid.empty() ? kSourceClsid : clsid.c_str());
    HRESULT hr = camera ? (*camera)->Remove() : S_OK;
    if (camera) (*camera)->Shutdown();
    const Result<void> result = !camera ? Result<void>(std::unexpected(camera.error()))
                              : FAILED(hr) ? Result<void>(makeHResultError(hr, "IMFVirtualCamera::Remove"))
                                           : Result<void>();
    if (camera) camera->Reset();
    ::MFShutdown();
    return result;
}

}  // namespace danji::vcam
