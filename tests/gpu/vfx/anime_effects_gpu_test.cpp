// GPU tests for the complete built-in anime VFX collection on WARP D3D11_1 (ADR-0013).
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>
#include <danji/vfx/registry.h>

#include <gtest/gtest.h>
#include <wrl/client.h>

#include <chrono>

namespace danji::vfx {
namespace {

TEST(AnimeEffectsGpuTest, EveryBuiltinEffectPreparesRendersResizesAndRecoversOnWarp) {
    auto deviceRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                             .debugLayer = false,
                                             .videoSupport = false});
    ASSERT_TRUE(deviceRes.has_value()) << deviceRes.error().message;
    auto& gpuDevice = **deviceRes;

    constexpr Size2D kSize{320, 180};
    gpu::TexturePool pool(gpuDevice.device(), 4);

    // Pooled targets for output, sceneBelow, and segmentation matte.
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
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sceneSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> segSrv;
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateRenderTargetView((*outFrame)->texture.Get(), nullptr, &outRtv));
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateShaderResourceView((*sceneFrame)->texture.Get(), nullptr, &sceneSrv));
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateShaderResourceView((*segFrame)->texture.Get(), nullptr, &segSrv));

    tracking::TrackingResult tracking{};
    tracking::Subject subject{};
    tracking::Face face{};
    face.landmarks.push_back(tracking::Landmark{.x = 0.5f, .y = 0.42f, .z = 0.f, .confidence = 0.95f});
    subject.face = std::move(face);
    tracking.subject = std::move(subject);

    EffectRegistry registry;
    registerBuiltinEffects(registry);
    const auto allDescriptors = registry.descriptors();
    ASSERT_EQ(allDescriptors.size(), 7U);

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

        // Render 4 frames on a deferred context covering QualityTiers + trigger burst.
        for (std::uint64_t f = 0; f < 4; ++f) {
            deferredCtx->ClearRenderTargetView(outRtv.Get(), clearColor);

            EffectRenderContext ctx{};
            ctx.context           = deferredCtx.Get();
            ctx.sceneBelow        = sceneSrv.Get();
            ctx.cameraSrv         = sceneSrv.Get();
            ctx.segmentationSrv   = segSrv.Get();
            ctx.target            = outRtv.Get();
            ctx.targetSize        = kSize;
            ctx.tracking          = &tracking;
            ctx.outputTime        = baseTime + std::chrono::milliseconds(16 * f);
            ctx.deltaTime         = std::chrono::milliseconds(16);
            ctx.frameIndex        = f + 1;
            ctx.triggerGeneration = (f == 1) ? 1U : 0U;
            ctx.quality           = (f == 0) ? QualityTier::Low
                                             : (f == 1 ? QualityTier::Medium : QualityTier::High);
            ctx.anchor            = desc.defaultAnchor;
            ctx.params            = &params;

            effect->render(ctx);

            Microsoft::WRL::ComPtr<ID3D11CommandList> cmdList;
            ASSERT_HRESULT_SUCCEEDED(deferredCtx->FinishCommandList(FALSE, &cmdList));
            gpuDevice.immediateContext().ExecuteCommandList(cmdList.Get(), FALSE);
        }

        EXPECT_TRUE(effect->resize(gpuDevice.device(), Size2D{640, 360}).has_value());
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
