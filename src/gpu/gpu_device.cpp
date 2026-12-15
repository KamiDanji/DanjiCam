#include <danji/core/log.h>
#include <danji/gpu/gpu_device.h>

#include <dxgi1_6.h>

#include <array>

using Microsoft::WRL::ComPtr;

namespace danji::gpu {
namespace {

constexpr std::array kFeatureLevels{D3D_FEATURE_LEVEL_11_1};

Result<ComPtr<IDXGIAdapter1>> findHighPerformanceAdapter() {
    ComPtr<IDXGIFactory6> factory;
    if (const HRESULT hr = ::CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)); FAILED(hr)) {
        return makeHResultError(hr, "CreateDXGIFactory2");
    }
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT hr = factory->EnumAdapterByGpuPreference(
            i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
        if (hr == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(hr)) {
            return makeHResultError(hr, "EnumAdapterByGpuPreference");
        }
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
            return adapter;
        }
    }
    return makeError(ErrorCode::NotFound, "no hardware GPU adapter found");
}

HRESULT createDevice(IDXGIAdapter1* adapter, UINT flags, ComPtr<ID3D11Device>& device,
                     ComPtr<ID3D11DeviceContext>& context, D3D_FEATURE_LEVEL& level) {
    const D3D_DRIVER_TYPE driver = adapter != nullptr ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP;
    return ::D3D11CreateDevice(adapter, driver, nullptr, flags, kFeatureLevels.data(),
                               static_cast<UINT>(kFeatureLevels.size()), D3D11_SDK_VERSION,
                               &device, &level, &context);
}

AdapterInfo describe(ID3D11Device& device) {
    AdapterInfo info;
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter1> adapter1;
    if (SUCCEEDED(device.QueryInterface(IID_PPV_ARGS(&dxgiDevice))) &&
        SUCCEEDED(dxgiDevice->GetAdapter(&adapter)) && SUCCEEDED(adapter.As(&adapter1))) {
        DXGI_ADAPTER_DESC1 desc{};
        adapter1->GetDesc1(&desc);
        info.description = desc.Description;
        info.vendorId = desc.VendorId;
        info.deviceId = desc.DeviceId;
        info.dedicatedVideoMemory = desc.DedicatedVideoMemory;
        info.luid = desc.AdapterLuid;
        info.software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
    }
    return info;
}

}  // namespace

GpuDevice::~GpuDevice() = default;

Result<std::unique_ptr<GpuDevice>> GpuDevice::create(const DeviceOptions& options) {
    ComPtr<IDXGIAdapter1> adapter;
    if (options.adapter == AdapterPreference::HighPerformance) {
        auto found = findHighPerformanceAdapter();
        if (!found) {
            return std::unexpected(std::move(found.error()));
        }
        adapter = std::move(*found);
    }

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    if (options.videoSupport) {
        flags |= D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    }

    ComPtr<ID3D11Device> baseDevice;
    ComPtr<ID3D11DeviceContext> baseContext;
    D3D_FEATURE_LEVEL level{};
    bool debugLayer = false;
    HRESULT hr = E_FAIL;
    if (options.debugLayer) {
        hr = createDevice(adapter.Get(), flags | D3D11_CREATE_DEVICE_DEBUG, baseDevice, baseContext, level);
        debugLayer = SUCCEEDED(hr);
        if (!debugLayer) {
            log::warn("D3D11 debug layer unavailable (hr=0x{:08X}); continuing without it",
                      static_cast<std::uint32_t>(hr));
        }
    }
    if (!debugLayer) {
        hr = createDevice(adapter.Get(), flags, baseDevice, baseContext, level);
    }
    if (FAILED(hr)) {
        return makeHResultError(hr, "D3D11CreateDevice (feature level 11_1)");
    }

    auto result = std::unique_ptr<GpuDevice>(new GpuDevice());
    if (hr = baseDevice.As(&result->device_); FAILED(hr)) {
        return makeHResultError(hr, "ID3D11Device5 is required (shared fences, ADR-0003)");
    }
    if (hr = baseContext.As(&result->context_); FAILED(hr)) {
        return makeHResultError(hr, "ID3D11DeviceContext4 is required");
    }

    if (options.videoSupport) {
        // Media Foundation uses the device from its own threads.
        ComPtr<ID3D11Multithread> multithread;
        if (SUCCEEDED(baseContext.As(&multithread))) {
            multithread->SetMultithreadProtected(TRUE);
        }
    }

    result->adapter_ = describe(*baseDevice.Get());
    result->featureLevel_ = level;
    result->debugLayer_ = debugLayer;
    return result;
}

}  // namespace danji::gpu
