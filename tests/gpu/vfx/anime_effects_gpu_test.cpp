// GPU tests for the complete 10-effect built-in anime VFX collection on WARP D3D11_1 (ADR-0013).
// Verifies deferred-context recording, resize/reset/device-loss recovery, and performs
// test-only staging readback to verify finite (zero NaN/Inf) non-zero RGBA16F pixels.
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>
#include <danji/vfx/registry.h>

#include <gtest/gtest.h>
#include <wrl/client.h>

#include <chrono>
#include <cmath>
#include <cstdint>

namespace danji::vfx {
namespace {

// Minimal IEEE-754 binary16 -> float decoder for RGBA16F pixel verification in tests.
float halfToFloat(std::uint16_t h) noexcept {
    const std::uint32_t sign = (h & 0x8000U) >> 15U;
    const std::uint32_t exp  = (h & 0x7C00U) >> 10U;
    const std::uint32_t frac = (h & 0x03FFU);
    if (exp == 0U) {
        return (sign ? -1.f : 1.f) * std::ldexp(static_cast<float>(frac), -24);
    }
    if (exp == 31U) {
        return frac == 0U ? (sign ? -INFINITY : INFINITY) : NAN;
    }
    return (sign ? -1.f : 1.f) * std::ldexp(static_cast<float>(frac | 0x0400U),
                                            static_cast<int>(exp) - 25);
}

struct PixelStats {
    std::size_t nonFiniteCount = 0;
    std::size_t visiblePixels  = 0;
};

PixelStats inspectRgba16fTarget(ID3D11Device5& device, ID3D11DeviceContext4& immCtx,
                                ID3D11Texture2D& gpuTex, Size2D size) {
    D3D11_TEXTURE2D_DESC stDesc{};
    stDesc.Width            = size.width;
    stDesc.Height           = size.height;
    stDesc.MipLevels        = 1;
    stDesc.ArraySize        = 1;
    stDesc.Format           = DXGI_FORMAT_R16G16B16A16_FLOAT;
    stDesc.SampleDesc.Count = 1;
    stDesc.Usage            = D3D11_USAGE_STAGING;
    stDesc.CPUAccessFlags   = D3D11_CPU_ACCESS_READ;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    EXPECT_HRESULT_SUCCEEDED(device.CreateTexture2D(&stDesc, nullptr, &staging));
    immCtx.CopyResource(staging.Get(), &gpuTex);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    EXPECT_HRESULT_SUCCEEDED(immCtx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));

    PixelStats stats{};
    const auto* base = static_cast<const std::uint8_t*>(mapped.pData);
    for (std::uint32_t y = 0; y < size.height; ++y) {
        const auto* row = reinterpret_cast<const std::uint16_t*>(base + y * mapped.RowPitch);
        for (std::uint32_t x = 0; x < size.width; ++x) {
            const float r = halfToFloat(row[x * 4 + 0]);
            const float g = halfToFloat(row[x * 4 + 1]);
            const float b = halfToFloat(row[x * 4 + 2]);
            const float a = halfToFloat(row[x * 4 + 3]);
            if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b) || !std::isfinite(a)) {
                ++stats.nonFiniteCount;
            } else if (a > 0.01f && (r > 0.001f || g > 0.001f || b > 0.001f)) {
                ++stats.visiblePixels;
            }
        }
    }
    immCtx.Unmap(staging.Get(), 0);
    return stats;
}

TEST(AnimeEffectsGpuTest, EveryBuiltinEffectPreparesRendersPixelsAndRecoversOnWarp) {
    auto deviceRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                             .debugLayer = false,
                                             .videoSupport = false});
    ASSERT_TRUE(deviceRes.has_value()) << deviceRes.error().message;
    auto& gpuDevice = **deviceRes;

    constexpr Size2D kSize{160, 90};
    gpu::TexturePool pool(gpuDevice.device(), 4);

    auto outFrame = pool.acquire(gpu::TextureDesc{.size = kSize, .format = gpu::PixelFormat::RGBA16F},
                                 FrameId{1}, Clock::now());
    ASSERT_TRUE(outFrame.has_value());
    auto sceneFrame = pool.acquire(gpu::TextureDesc{.size = kSize, .format = gpu::PixelFormat::RGBA16F},
                                   FrameId{2}, Clock::now());
    ASSERT_TRUE(sceneFrame.has_value());
    auto segFrame = pool.acquire(gpu::TextureDesc{.size = kSize, .format = gpu::PixelFormat::R8},
                                 FrameId{3}, Clock::now());
    ASSERT_TRUE(segFrame.has_value());

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> outRtv;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> sceneRtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sceneSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> segSrv;
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateRenderTargetView((*outFrame)->texture.Get(), nullptr, &outRtv));
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateRenderTargetView((*sceneFrame)->texture.Get(), nullptr, &sceneRtv));
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateShaderResourceView((*sceneFrame)->texture.Get(), nullptr, &sceneSrv));
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateShaderResourceView((*segFrame)->texture.Get(), nullptr, &segSrv));

    // Seed sceneBelow with HDR studio brightness so SoftBloom and ChromaticGlitch have real input.
    const float hdrSceneColor[4] = {1.2f, 0.95f, 1.15f, 1.0f};
    gpuDevice.immediateContext().ClearRenderTargetView(sceneRtv.Get(), hdrSceneColor);

    tracking::TrackingResult tracking{};
    tracking::Subject subject{};
    tracking::Face face{};
    face.landmarks.push_back(tracking::Landmark{.x = 0.5f, .y = 0.42f, .z = 0.f, .confidence = 0.95f});
    subject.face = std::move(face);
    tracking.subject = std::move(subject);

    EffectRegistry registry;
    registerBuiltinEffects(registry);
    const auto allDescriptors = registry.descriptors();
    ASSERT_EQ(allDescriptors.size(), 10U);

    const float clearColor[4] = {0.f, 0.f, 0.f, 0.f};
    const auto baseTime = Clock::now();

    Microsoft::WRL::ComPtr<ID3D11DeviceContext3> deferredCtx;
    ASSERT_HRESULT_SUCCEEDED(gpuDevice.device().CreateDeferredContext3(0, &deferredCtx));

    for (const auto& desc : allDescriptors) {
        SCOPED_TRACE(desc.typeId);
        auto effect = registry.create(desc.typeId);
        ASSERT_NE(effect, nullptr);

        auto prep = effect->prepare(gpuDevice.device(), kSize);
        ASSERT_TRUE(prep.has_value()) << prep.error().message;

        ParamMap params;
        for (const auto& spec : desc.parameters) {
            params.emplace(spec.id, spec.defaultValue);
        }

        // Render 4 frames on a deferred context covering QualityTiers + burst trigger.
        for (std::uint64_t f = 0; f < 4; ++f) {
            deferredCtx->ClearRenderTargetView(outRtv.Get(), clearColor);

            EffectRenderContext ctx{};
            ctx.context           = deferredCtx.Get();
            ctx.sceneBelow        = sceneSrv.Get();
            ctx.cameraSrv         = sceneSrv.Get();
            // Exercise neon_aura's fallback silhouette on the last frame so it draws visible pixels
            // even with an empty R8 segmentation texture.
            ctx.segmentationSrv   = (f < 2) ? segSrv.Get() : nullptr;
            ctx.target            = outRtv.Get();
            ctx.targetSize        = kSize;
            ctx.tracking          = &tracking;
            ctx.outputTime        = baseTime + std::chrono::milliseconds(16 * f);
            ctx.deltaTime         = std::chrono::milliseconds(16);
            ctx.frameIndex        = f + 1;
            ctx.triggerGeneration = (f == 1) ? 1U : 0U;
            if (f >= 1) {
                ctx.timeSinceTrigger = std::chrono::milliseconds(16 * (f - 1));
            }
            ctx.quality = (f == 0) ? QualityTier::Low
                                   : (f == 1 ? QualityTier::Medium : QualityTier::High);
            ctx.anchor  = desc.defaultAnchor;
            ctx.params  = &params;

            effect->render(ctx);

            Microsoft::WRL::ComPtr<ID3D11CommandList> cmdList;
            ASSERT_HRESULT_SUCCEEDED(deferredCtx->FinishCommandList(FALSE, &cmdList));
            gpuDevice.immediateContext().ExecuteCommandList(cmdList.Get(), FALSE);
        }

        const PixelStats stats = inspectRgba16fTarget(
            gpuDevice.device(), gpuDevice.immediateContext(), *(*outFrame)->texture.Get(), kSize);
        EXPECT_EQ(stats.nonFiniteCount, 0U) << "Shader produced NaN/Inf in RGBA16F target";
        // CustomSpriteEffect intentionally skips drawing when asset_id is empty (tested in AssetStoreGpuTest).
        if (desc.typeId != "danji.custom_sprite") {
            EXPECT_GT(stats.visiblePixels, 0U) << "Shader rendered zero visible pixels";
        }

        EXPECT_TRUE(effect->resize(gpuDevice.device(), Size2D{320, 180}).has_value());
        effect->reset();
        effect->release();

        // Re-prepare after simulated device loss.
        auto reprep = effect->prepare(gpuDevice.device(), kSize);
        ASSERT_TRUE(reprep.has_value()) << reprep.error().message;
        effect->release();
    }

    EXPECT_EQ(gpuDevice.removedReason(), S_OK);
}

}  // namespace
}  // namespace danji::vfx
