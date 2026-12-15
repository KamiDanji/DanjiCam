// GPU tests for HeartParticleEffect on the WARP D3D11_1 adapter (ADR-0013).
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>
#include <danji/vfx/registry.h>

#include <gtest/gtest.h>
#include <wrl/client.h>

#include <chrono>

namespace danji::vfx {
namespace {

TEST(HeartParticleEffectGpuTest, PreparesRendersBurstAndRecoversFromReleaseOnWarp) {
    auto deviceRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                             .debugLayer = false,
                                             .videoSupport = false});
    ASSERT_TRUE(deviceRes.has_value()) << deviceRes.error().message;
    auto& gpuDevice = **deviceRes;

    EffectRegistry registry;
    registerBuiltinEffects(registry);
    auto effect = registry.create("danji.heart_particles");
    ASSERT_NE(effect, nullptr);

    constexpr Size2D kSize{320, 180};
    auto prep = effect->prepare(gpuDevice.device(), kSize);
    ASSERT_TRUE(prep.has_value()) << prep.error().message;

    // Acquire a pooled RGBA16F render target (same working format as the compositor).
    gpu::TexturePool pool(gpuDevice.device(), 2);
    const gpu::TextureDesc desc{.size = kSize, .format = gpu::PixelFormat::RGBA16F};
    auto frameRes = pool.acquire(desc, FrameId{1}, Clock::now());
    ASSERT_TRUE(frameRes.has_value()) << frameRes.error().message;

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateRenderTargetView((*frameRes)->texture.Get(), nullptr, &rtv));

    tracking::TrackingResult tracking{};
    tracking::Subject subject{};
    tracking::Face face{};
    face.landmarks.push_back(tracking::Landmark{.x = 0.5f, .y = 0.4f, .z = 0.f, .confidence = 0.95f});
    subject.face = std::move(face);
    tracking.subject = std::move(subject);

    ParamMap params;
    params.emplace("emission_rate", 60.f);
    params.emplace("burst_count", std::int32_t{48});
    params.emplace("glow_intensity", 1.5f);

    const float clearColor[4] = {0.f, 0.f, 0.f, 0.f};
    const auto baseTime = Clock::now();

    Microsoft::WRL::ComPtr<ID3D11DeviceContext3> deferredCtx;
    ASSERT_HRESULT_SUCCEEDED(gpuDevice.device().CreateDeferredContext3(0, &deferredCtx));

    // Render across QualityTiers on a deferred context and trigger a one-shot burst.
    const QualityTier tiers[3] = {QualityTier::Low, QualityTier::Medium, QualityTier::High};
    for (std::uint64_t i = 0; i < 6; ++i) {
        deferredCtx->ClearRenderTargetView(rtv.Get(), clearColor);

        EffectRenderContext ctx{};
        ctx.context           = deferredCtx.Get();
        ctx.target            = rtv.Get();
        ctx.targetSize        = kSize;
        ctx.tracking          = &tracking;
        ctx.outputTime        = baseTime + std::chrono::milliseconds(16 * i);
        ctx.deltaTime         = std::chrono::milliseconds(16);
        ctx.frameIndex        = i + 1;
        ctx.triggerGeneration = (i == 2) ? 1U : 0U;
        if (i >= 2) {
            ctx.timeSinceTrigger = std::chrono::milliseconds(16 * (i - 2));
        }
        ctx.quality = tiers[i % 3];
        ctx.anchor  = Anchor{.kind = AnchorKind::Face, .index = 0};
        ctx.params  = &params;

        effect->render(ctx);

        Microsoft::WRL::ComPtr<ID3D11CommandList> cmdList;
        ASSERT_HRESULT_SUCCEEDED(deferredCtx->FinishCommandList(FALSE, &cmdList));
        gpuDevice.immediateContext().ExecuteCommandList(cmdList.Get(), FALSE);
    }

    // Exercise resize(), reset(), and device-loss recovery (release -> prepare).
    EXPECT_TRUE(effect->resize(gpuDevice.device(), Size2D{640, 360}).has_value());
    effect->reset();
    effect->release();

    // Rendering while released must safely no-op.
    EffectRenderContext noopCtx{};
    noopCtx.context    = deferredCtx.Get();
    noopCtx.target     = rtv.Get();
    noopCtx.targetSize = kSize;
    effect->render(noopCtx);

    // Re-prepare after simulated device loss.
    auto reprep = effect->prepare(gpuDevice.device(), kSize);
    ASSERT_TRUE(reprep.has_value()) << reprep.error().message;
    effect->release();
    EXPECT_EQ(gpuDevice.removedReason(), S_OK);
}

}  // namespace
}  // namespace danji::vfx
