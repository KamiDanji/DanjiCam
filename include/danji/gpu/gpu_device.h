// Danji Cam — the single engine D3D11 device (ADR-0003).
// Contract header: see docs/api/gpu.md.
#pragma once

#include <danji/core/types.h>

#include <d3d11_4.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <string>

namespace danji::gpu {

enum class AdapterPreference : std::uint8_t {
    HighPerformance,  // the high-performance hardware adapter; fails if none
    Warp,             // software rasterizer (tests, CI, fallback)
};

struct DeviceOptions {
    AdapterPreference adapter = AdapterPreference::HighPerformance;
    // D3D11 debug layer. Falls back silently when the SDK layers are not installed.
    bool debugLayer = false;
    // D3D11_CREATE_DEVICE_VIDEO_SUPPORT + multithread protection, required to share
    // the device with Media Foundation (IMFDXGIDeviceManager, ADR-0004).
    bool videoSupport = true;
};

struct AdapterInfo {
    std::wstring  description;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint64_t dedicatedVideoMemory = 0;
    LUID          luid{};
    bool          software = false;
};

// Owns the device and its immediate context. Created once by app::Pipeline;
// recreated after device loss (ARCHITECTURE §10). Not copyable or movable.
class GpuDevice {
public:
    [[nodiscard]] static Result<std::unique_ptr<GpuDevice>> create(const DeviceOptions& options);

    GpuDevice(const GpuDevice&) = delete;
    GpuDevice& operator=(const GpuDevice&) = delete;
    ~GpuDevice();

    [[nodiscard]] ID3D11Device5& device() const noexcept { return *device_.Get(); }
    // Output thread only (ARCHITECTURE §5).
    [[nodiscard]] ID3D11DeviceContext4& immediateContext() const noexcept { return *context_.Get(); }

    [[nodiscard]] const AdapterInfo& adapter() const noexcept { return adapter_; }
    [[nodiscard]] D3D_FEATURE_LEVEL featureLevel() const noexcept { return featureLevel_; }
    [[nodiscard]] bool debugLayerEnabled() const noexcept { return debugLayer_; }

    // Thread-safe. Returns the removal reason once the device is lost, S_OK before.
    [[nodiscard]] HRESULT removedReason() const noexcept { return device_->GetDeviceRemovedReason(); }

private:
    GpuDevice() = default;

    Microsoft::WRL::ComPtr<ID3D11Device5>        device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext4> context_;
    AdapterInfo                                  adapter_;
    D3D_FEATURE_LEVEL                            featureLevel_ = D3D_FEATURE_LEVEL_11_1;
    bool                                         debugLayer_ = false;
};

}  // namespace danji::gpu
