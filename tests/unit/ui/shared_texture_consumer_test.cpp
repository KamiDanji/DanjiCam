// Cross-device D3D11 shared-texture NT-handle + ID3D11Fence interop tests (P7, ARCHITECTURE §4.10).
// Creates two independent D3D11_1 WARP devices (simulating Engine + Qt Quick RHI),
// publishes 3 shared NT-handle textures + a shared fence from the Engine device,
// and verifies SharedTextureConsumer opens, GPU-waits, copies, and reopens across generations.
#include "shared_texture_consumer.h"

#include <danji/gpu/gpu_device.h>

#include <dxgi1_2.h>
#include <gtest/gtest.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>

namespace danji::ui {
namespace {

struct EnginePreviewProducer {
    std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, app::kPreviewSlots> textures;
    std::array<HANDLE, app::kPreviewSlots>                                  texHandles{};
    Microsoft::WRL::ComPtr<ID3D11Fence>                                     fence;
    HANDLE                                                                  fenceHandle = nullptr;
    app::PreviewSurface                                                     surface{};

    ~EnginePreviewProducer() {
        for (HANDLE& h : texHandles) {
            if (h != nullptr) {
                CloseHandle(h);
                h = nullptr;
            }
        }
        if (fenceHandle != nullptr) {
            CloseHandle(fenceHandle);
            fenceHandle = nullptr;
        }
    }

    bool init(ID3D11Device5& engineDevice, Size2D size, std::uint64_t generation) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width            = size.width;
        desc.Height           = size.height;
        desc.MipLevels        = 1;
        desc.ArraySize        = 1;
        desc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage            = D3D11_USAGE_DEFAULT;
        desc.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags        = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;

        for (std::size_t i = 0; i < app::kPreviewSlots; ++i) {
            if (FAILED(engineDevice.CreateTexture2D(&desc, nullptr, &textures[i]))) return false;
            Microsoft::WRL::ComPtr<IDXGIResource1> res1;
            if (FAILED(textures[i].As(&res1))) return false;
            if (FAILED(res1->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ, nullptr,
                                                &texHandles[i]))) {
                return false;
            }
        }

        if (FAILED(engineDevice.CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&fence)))) {
            return false;
        }
        if (FAILED(fence->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &fenceHandle))) {
            return false;
        }

        surface.textures   = texHandles;
        surface.fence      = fenceHandle;
        surface.size       = size;
        surface.format     = gpu::PixelFormat::RGBA8_sRGB;
        surface.generation = generation;
        return true;
    }
};

TEST(SharedTextureConsumerTest, CrossDeviceNtHandleFenceCopyAndGenerationReopenOnWarp) {
    auto engineDevRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                                .debugLayer = false,
                                                .videoSupport = false});
    ASSERT_TRUE(engineDevRes.has_value()) << engineDevRes.error().message;

    auto uiDevRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                            .debugLayer = false,
                                            .videoSupport = false});
    ASSERT_TRUE(uiDevRes.has_value()) << uiDevRes.error().message;

    auto& engineDev = **engineDevRes;
    auto& uiDev     = **uiDevRes;

    // Generation 1: 160x90 shared ring + fence.
    EnginePreviewProducer prod1;
    ASSERT_TRUE(prod1.init(engineDev.device(), Size2D{160, 90}, 1U));

    SharedTextureConsumer consumer;
    auto opened = consumer.openSurface(uiDev.device(), prod1.surface);
    ASSERT_TRUE(opened.has_value()) << opened.error().message;
    EXPECT_TRUE(consumer.isOpen());
    EXPECT_EQ(consumer.generation(), 1U);

    // Destination texture on UI's D3D11 device (simulating QQuickRhiItem::colorTexture()).
    D3D11_TEXTURE2D_DESC dstDesc{};
    dstDesc.Width            = 160;
    dstDesc.Height           = 90;
    dstDesc.MipLevels        = 1;
    dstDesc.ArraySize        = 1;
    dstDesc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    dstDesc.SampleDesc.Count = 1;
    dstDesc.Usage            = D3D11_USAGE_DEFAULT;
    dstDesc.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> uiDst;
    ASSERT_HRESULT_SUCCEEDED(uiDev.device().CreateTexture2D(&dstDesc, nullptr, &uiDst));

    // Engine signals fence values 1..3 across all 3 slots; UI GPU-waits and copies each slot.
    for (std::uint32_t slot = 0; slot < app::kPreviewSlots; ++slot) {
        const std::uint64_t fv = slot + 1U;
        ASSERT_HRESULT_SUCCEEDED(engineDev.immediateContext().Signal(prod1.fence.Get(), fv));
        engineDev.immediateContext().Flush();

        app::PreviewFrame frame{};
        frame.slot       = slot;
        frame.fenceValue = fv;
        frame.generation = 1U;
        EXPECT_TRUE(consumer.copyFrame(uiDev.immediateContext(), frame, *uiDst.Get()));
    }

    // Mismatched generation or out-of-range slot must cleanly return false.
    app::PreviewFrame staleFrame{.slot = 0, .fenceValue = 1, .generation = 2U};
    EXPECT_FALSE(consumer.copyFrame(uiDev.immediateContext(), staleFrame, *uiDst.Get()));
    app::PreviewFrame badSlot{.slot = static_cast<std::uint32_t>(app::kPreviewSlots),
                              .fenceValue = 1,
                              .generation = 1U};
    EXPECT_FALSE(consumer.copyFrame(uiDev.immediateContext(), badSlot, *uiDst.Get()));

    // Generation 2: resize to 320x180 and reopen on UI device.
    EnginePreviewProducer prod2;
    ASSERT_TRUE(prod2.init(engineDev.device(), Size2D{320, 180}, 2U));
    ASSERT_TRUE(consumer.openSurface(uiDev.device(), prod2.surface).has_value());
    EXPECT_EQ(consumer.generation(), 2U);
    EXPECT_EQ(consumer.surfaceSize().width, 320U);

    consumer.release();
    EXPECT_FALSE(consumer.isOpen());
    EXPECT_EQ(engineDev.removedReason(), S_OK);
    EXPECT_EQ(uiDev.removedReason(), S_OK);
}

}  // namespace
}  // namespace danji::ui
