// GPU tests for thread-safe WIC-to-D3D11 AssetStore (LatestValue snapshots)
// and CustomSpriteEffect on a deferred context (WARP D3D11_1).
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>
#include <danji/vfx/asset_store.h>
#include <danji/vfx/registry.h>

#include <gtest/gtest.h>
#include <objbase.h>
#include <wrl/client.h>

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

struct ComScope {
    bool active = false;
    ComScope() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        active = (hr == S_OK || hr == S_FALSE);
    }
    ~ComScope() {
        if (active) CoUninitialize();
    }
};

TEST(AssetStoreGpuTest, ImportsPngWithWicSnapshotsSafelyAcrossRemoveAndRendersOnDeferredCtx) {
    ComScope com;

    auto deviceRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                             .debugLayer = false,
                                             .videoSupport = false});
    ASSERT_TRUE(deviceRes.has_value()) << deviceRes.error().message;
    auto& gpuDevice = **deviceRes;

    Microsoft::WRL::ComPtr<ID3D11DeviceContext3> deferredCtx;
    ASSERT_HRESULT_SUCCEEDED(gpuDevice.device().CreateDeferredContext3(0, &deferredCtx));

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
    EXPECT_FALSE(store.importImage(gpuDevice.device(), "C:/does_not_exist_12345.png").has_value());

    // Import valid PNG via WIC -> D3D11 RGBA8_sRGB SRV.
    auto imported = store.importImage(gpuDevice.device(), tmpPath);
    ASSERT_TRUE(imported.has_value()) << imported.error().message;
    EXPECT_EQ(imported->size.width, 1U);
    EXPECT_EQ(imported->size.height, 1U);
    EXPECT_EQ(store.list().size(), 1U);

    // Compose thread captures an immutable snapshot for the frame.
    const AssetSnapshot inFlightSnapshot = store.captureSnapshot();
    ASSERT_NE(inFlightSnapshot.resolveTexture(imported->id), nullptr);

    // Render CustomSpriteEffect on a deferred context using the captured snapshot.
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
    ctx.context    = deferredCtx.Get();
    ctx.target     = rtv.Get();
    ctx.targetSize = kSize;
    ctx.assets     = &inFlightSnapshot;
    ctx.deltaTime  = std::chrono::milliseconds(16);
    ctx.params     = &params;
    spriteEffect->render(ctx);

    Microsoft::WRL::ComPtr<ID3D11CommandList> cmdList;
    ASSERT_HRESULT_SUCCEEDED(deferredCtx->FinishCommandList(FALSE, &cmdList));
    gpuDevice.immediateContext().ExecuteCommandList(cmdList.Get(), FALSE);
    spriteEffect->release();

    // Simulate GPU device loss -> releaseGpuResources -> reloadAll.
    store.releaseGpuResources();
    EXPECT_EQ(store.captureSnapshot().resolveTexture(imported->id), nullptr);
    // The earlier in-flight snapshot still holds its SRV alive safely until dropped!
    EXPECT_NE(inFlightSnapshot.resolveTexture(imported->id), nullptr);

    ASSERT_TRUE(store.reloadAll(gpuDevice.device()).has_value());
    EXPECT_NE(store.captureSnapshot().resolveTexture(imported->id), nullptr);

    EXPECT_TRUE(store.remove(imported->id));
    EXPECT_EQ(store.captureSnapshot().resolveTexture(imported->id), nullptr);
    EXPECT_TRUE(store.list().empty());
    EXPECT_EQ(gpuDevice.removedReason(), S_OK);
}

}  // namespace
}  // namespace danji::vfx
