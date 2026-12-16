// The "Danji Cam" camera as Windows lists it (ADR-0005): created by the app with
// MFCreateVirtualCamera, System lifetime, so it stays listed after the app exits
// and clients see the offline frame instead of an error (P3). The media source
// DLL must be registered first (tools/vcam/register.ps1, elevated).
// Create and destroy it on one COM MTA thread (the engine's control thread).
#pragma once

#include <danji/core/types.h>

#include <memory>
#include <string>

namespace danji::vcam {

// Path of the registered danjicam_vcam.dll (HKLM), empty if not registered or missing.
[[nodiscard]] std::wstring registeredSourcePath();

struct VirtualCameraOptions {
    std::wstring nameSuffix;  // tests: matches TransportWriterOptions::nameSuffix
};

class VirtualCamera {
public:
    // NotFound if the source is not registered ("not installed").
    [[nodiscard]] static Result<std::unique_ptr<VirtualCamera>> create(const VirtualCameraOptions& options = {});
    // Releases the app's handle; the camera stays listed (System lifetime).
    ~VirtualCamera();
    VirtualCamera(const VirtualCamera&) = delete;
    VirtualCamera& operator=(const VirtualCamera&) = delete;

    // Unlists a System-lifetime camera (uninstall, tools). `clsid` defaults to ours;
    // the registration script also removes the P3/P4 prototype's.
    [[nodiscard]] static Result<void> remove(const std::wstring& clsid = {});

private:
    VirtualCamera() = default;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace danji::vcam
