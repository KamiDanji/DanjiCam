// GPU tests for WIC-to-D3D11 AssetStore (IAssetResolver) and CustomSpriteEffect on WARP.
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>
#include <danji/vfx/asset_store.h>
#include <danji/vfx/registry.h>

#include <gtest/gtest.h>
#include <wrl/client.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace danji::vfx {
namespace {

// Minimal valid 1x1 RGBA opaque pink PNG.
constexpr std::uint8_t kMinimal1x1Png[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,  // PNG signature
    0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,  // IHDR chunk
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,  // 1x1
    0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89,
    0x00, 0x00, 0x00, 0x0D, 0x49, 0x44, 0x41, 0x54,  // IDAT chunk
    0x78, 0x9C, 0x63, 0xF8, 0x4F, 0x93, 0xFF, 0x1F, 0x00, 0x05, 0x83, 0x02, 0x5D,
    0x61, 0x1E, 0x9F, 0x56,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44,  // IEND chunk
    0xAE, 0x42, 0x60, 0x82,
};

TEST(AssetStoreGpuTest, ImportsPngWithWicResolvesSrvRendersSpriteAndReloadsOnWarp) {
    auto deviceRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                             .debugLayer = false,
                                             .videoSupport = false});
    ASSERT_TRUE(deviceRes.has_value()) << deviceRes.error().message;
    auto& gpuDevice = **deviceRes;

    const auto tmpPath = std::filesystem::temp_directory_path() / "danjicam_test_sprite.png";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(out.is_open());
        out.write(reinterpret_cast<const char*>(kMinimal1x1Png),
                  static_cast<std::streamsize>(sizeof(kMinimal1x1Png)));
    }
    struct Cleanup {
        std::filesystem::path p;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(p, ec);
        }
    } cleanup{tmpPath};

    AssetStore store;
    // Reject missing and unsupported files.
    EXPECT_FALSE(store.importImage(gpuDevice.device(), "C:/does_not_exist_12345.png").has_value());

    // Import valid PNG via WIC -> D3D11 RGBA8_sRGB SRV.
    auto imported = store.importImage(gpuDevice.device(), tmpPath);
    ASSERT_TRUE(imported.has_value()) << imported.error().message;
    EXPECT_EQ(imported->size.width, 1U);
    EXPECT_EQ(imported->size.height, 1U);
    EXPECT_NE(store.resolveTexture(imported->id), nullptr);
    EXPECT_EQ(store.list().size(), 1U);

    // Render CustomSpriteEffect using ctx.assets = &store.
    EffectRegistry registry;
    registerBuiltinEffects(registry);
    auto spriteEffect = registry.create("danji.custom_sprite");
    ASSERT_NE(spriteEffect, nullptr);

    constexpr Size2D kSize{160, 90};
    ASSERT_TRUE(spriteEffect->prepare(gpuDevice.device(), kSize).has_value());

    gpu::TexturePool pool(gpuDevice.device(), 2);
    auto targetFrame = pool.acquire(gpu::TextureDesc{.size = kSize, .format = gpu::PixelFormat::RGBA16F},
                                    FrameId{1}, Clock::now());
    ASSERT_TRUE(targetFrame.has_value());

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateRenderTargetView((*targetFrame)->texture.Get(), nullptr, &rtv));

    ParamMap params;
    params.emplace("asset_id", imported->id);
    params.emplace("scale", 0.35f);

    EffectRenderContext ctx{};
    ctx.context    = &gpuDevice.immediateContext();
    ctx.target     = rtv.Get();
    ctx.targetSize = kSize;
    ctx.assets     = &store;
    ctx.deltaTime  = std::chrono::milliseconds(16);
    ctx.params     = &params;
    spriteEffect->render(ctx);
    spriteEffect->release();

    // Simulate GPU device loss -> releaseGpuResources -> reloadAll.
    store.releaseGpuResources();
    EXPECT_EQ(store.resolveTexture(imported->id), nullptr);
    ASSERT_TRUE(store.reloadAll(gpuDevice.device()).has_value());
    EXPECT_NE(store.resolveTexture(imported->id), nullptr);

    EXPECT_TRUE(store.remove(imported->id));
    EXPECT_EQ(store.resolveTexture(imported->id), nullptr);
    EXPECT_TRUE(store.list().empty());
    EXPECT_EQ(gpuDevice.removedReason(), S_OK);
}

}  // namespace
}  // namespace danji::vfx
