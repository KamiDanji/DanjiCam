// Cross-device D3D11 shared-texture NT-handle + ID3D11Fence interop tests (P7, Issue #22).
// Creates two independent D3D11_1 WARP devices (simulating Engine + Qt Quick RHI),
// verifies the contract's RGBA8_sRGB -> RGBA8 typeless-family byte copy, rejects
// format/size mismatches, and tests end-to-end interop with danji::output::PreviewSink.
#include "shared_texture_consumer.h"

#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>
#include <danji/output/preview_sink.h>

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

    bool init(ID3D11Device5& engineDevice, Size2D size, std::uint64_t generation,
              gpu::PixelFormat fmt = gpu::PixelFormat::RGBA8_sRGB) {
        surface.size       = size;
        surface.format     = fmt;
        surface.generation = generation;

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width            = size.width;
        desc.Height           = size.height;
        desc.MipLevels        = 1;
        desc.ArraySize        = 1;
        desc.Format           = gpu::toDxgiFormat(surface.format);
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

        surface.textures = texHandles;
        surface.fence    = fenceHandle;
        return true;
    }
};

Microsoft::WRL::ComPtr<ID3D11Texture2D> makeUiTexture(ID3D11Device5& dev, Size2D size,
                                                      DXGI_FORMAT fmt) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width            = size.width;
    desc.Height           = size.height;
    desc.MipLevels        = 1;
    desc.ArraySize        = 1;
    desc.Format           = fmt;
    desc.SampleDesc.Count = 1;
    desc.Usage            = D3D11_USAGE_DEFAULT;
    desc.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    EXPECT_HRESULT_SUCCEEDED(dev.CreateTexture2D(&desc, nullptr, &tex));
    return tex;
}

TEST(SharedTextureConsumerTest, CrossDeviceNtHandleFenceCopyAndMismatchRejectionOnWarp) {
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

    // Generation 1: 160x90 shared ring using the contract's RGBA8_sRGB format.
    EnginePreviewProducer prod1;
    ASSERT_TRUE(prod1.init(engineDev.device(), Size2D{160, 90}, 1U));
    ASSERT_EQ(prod1.surface.format, gpu::PixelFormat::RGBA8_sRGB);

    SharedTextureConsumer consumer;
    auto opened = consumer.openSurface(uiDev.device(), prod1.surface);
    ASSERT_TRUE(opened.has_value()) << opened.error().message;
    EXPECT_TRUE(consumer.isOpen());
    EXPECT_EQ(consumer.generation(), 1U);
    EXPECT_EQ(consumer.surfaceFormat(), DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);

    // Qt Quick RHI destination texture: R8G8B8A8_UNORM (same R8G8B8A8_TYPELESS family).
    auto uiDstValid = makeUiTexture(uiDev.device(), Size2D{160, 90}, DXGI_FORMAT_R8G8B8A8_UNORM);
    ASSERT_NE(uiDstValid, nullptr);

    for (std::uint32_t slot = 0; slot < app::kPreviewSlots; ++slot) {
        const std::uint64_t fv = slot + 1U;
        ASSERT_HRESULT_SUCCEEDED(engineDev.immediateContext().Signal(prod1.fence.Get(), fv));
        engineDev.immediateContext().Flush();

        app::PreviewFrame frame{.slot = slot, .fenceValue = fv, .generation = 1U};
        EXPECT_TRUE(consumer.copyFrame(uiDev.immediateContext(), frame, *uiDstValid.Get()));
    }

    // Issue #22: incompatible DXGI format family (BGRA8 vs RGBA8_sRGB) must return false.
    auto uiDstWrongFormat =
        makeUiTexture(uiDev.device(), Size2D{160, 90}, DXGI_FORMAT_B8G8R8A8_UNORM);
    ASSERT_NE(uiDstWrongFormat, nullptr);
    app::PreviewFrame validFrame{.slot = 0, .fenceValue = 1, .generation = 1U};
    EXPECT_FALSE(consumer.copyFrame(uiDev.immediateContext(), validFrame, *uiDstWrongFormat.Get()));

    // Mismatched dimensions must return false.
    auto uiDstWrongSize =
        makeUiTexture(uiDev.device(), Size2D{320, 180}, DXGI_FORMAT_R8G8B8A8_UNORM);
    ASSERT_NE(uiDstWrongSize, nullptr);
    EXPECT_FALSE(consumer.copyFrame(uiDev.immediateContext(), validFrame, *uiDstWrongSize.Get()));

    // Mismatched generation or out-of-range slot must return false.
    app::PreviewFrame staleFrame{.slot = 0, .fenceValue = 1, .generation = 2U};
    EXPECT_FALSE(consumer.copyFrame(uiDev.immediateContext(), staleFrame, *uiDstValid.Get()));
    app::PreviewFrame badSlot{.slot = static_cast<std::uint32_t>(app::kPreviewSlots),
                              .fenceValue = 1,
                              .generation = 1U};
    EXPECT_FALSE(consumer.copyFrame(uiDev.immediateContext(), badSlot, *uiDstValid.Get()));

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

TEST(SharedTextureConsumerTest, InteroperatesEndToEndWithRealPreviewSinkOnWarp) {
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

    constexpr Size2D kSize{160, 90};
    auto sinkRes = output::PreviewSink::create(engineDev, kSize);
    ASSERT_TRUE(sinkRes.has_value()) << sinkRes.error().message;
    auto& sink = **sinkRes;

    ASSERT_TRUE(sink.open(output::OutputFormat{.size = kSize, .rate = {60, 1},
                                               .format = gpu::PixelFormat::RGBA16F})
                    .has_value());

    // Push a pooled RGBA16F working frame through PreviewSink on the Engine device.
    gpu::TexturePool pool(engineDev.device(), 2);
    auto frameRes = pool.acquire(
        gpu::TextureDesc{.size = kSize, .format = gpu::PixelFormat::RGBA16F},
        FrameId{1}, Clock::now());
    ASSERT_TRUE(frameRes.has_value()) << frameRes.error().message;

    sink.push(**frameRes, output::OutputFrameInfo{.sequence = 1, .outputTime = Clock::now()});

    const auto handles = sink.surface();
    const auto latest  = sink.latest();
    ASSERT_TRUE(latest.has_value());

    app::PreviewSurface surface{};
    surface.textures   = handles.textures;
    surface.fence      = handles.fence;
    surface.size       = handles.size;
    surface.format     = gpu::PixelFormat::RGBA8_sRGB;
    surface.generation = handles.generation;

    app::PreviewFrame pframe{};
    pframe.slot       = latest->slot;
    pframe.fenceValue = latest->fenceValue;
    pframe.generation = latest->generation;
    pframe.info       = latest->info;

    // UI device opens PreviewSink's real NT handles and copies into Qt's RGBA8 UNORM texture.
    SharedTextureConsumer consumer;
    ASSERT_TRUE(consumer.openSurface(uiDev.device(), surface).has_value());

    auto uiDst = makeUiTexture(uiDev.device(), kSize, DXGI_FORMAT_R8G8B8A8_UNORM);
    ASSERT_NE(uiDst, nullptr);
    EXPECT_TRUE(consumer.copyFrame(uiDev.immediateContext(), pframe, *uiDst.Get()));

    consumer.release();
    sink.close();
    EXPECT_EQ(engineDev.removedReason(), S_OK);
    EXPECT_EQ(uiDev.removedReason(), S_OK);
}

}  // namespace
}  // namespace danji::ui
