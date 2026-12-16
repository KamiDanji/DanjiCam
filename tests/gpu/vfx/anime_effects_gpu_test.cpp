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
#include <cstdlib>
#include <new>

namespace {
thread_local std::uint64_t tVfxAllocations = 0;
}  // namespace

// Counting replacements for the danji_vfx_gpu_tests executable only (danji_vfx links
// statically, so every C++ heap allocation inside IEffect::render() is counted).
void* operator new(std::size_t size) {
    ++tVfxAllocations;
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc{};
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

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
    double      centroidX      = 0.0;
    double      centroidY      = 0.0;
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
    double     weightSum = 0.0;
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
                const double w = static_cast<double>(a);
                stats.centroidX += w * ((static_cast<double>(x) + 0.5) / static_cast<double>(size.width));
                stats.centroidY += w * ((static_cast<double>(y) + 0.5) / static_cast<double>(size.height));
                weightSum += w;
            }
        }
    }
    immCtx.Unmap(staging.Get(), 0);
    if (weightSum > 0.0) {
        stats.centroidX /= weightSum;
        stats.centroidY /= weightSum;
    }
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
    ASSERT_EQ(allDescriptors.size(), 16U);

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

TEST(AnimeEffectsGpuTest, AnchoredEffectsFollowTrackingPositionAndFallbackCleanly) {
    auto deviceRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                             .debugLayer = false,
                                             .videoSupport = false});
    ASSERT_TRUE(deviceRes.has_value()) << deviceRes.error().message;
    auto& gpuDevice = **deviceRes;

    constexpr Size2D kSize{160, 90};
    gpu::TexturePool pool(gpuDevice.device(), 2);
    auto outFrame = pool.acquire(gpu::TextureDesc{.size = kSize, .format = gpu::PixelFormat::RGBA16F},
                                 FrameId{10}, Clock::now());
    ASSERT_TRUE(outFrame.has_value());

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> outRtv;
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateRenderTargetView((*outFrame)->texture.Get(), nullptr, &outRtv));

    Microsoft::WRL::ComPtr<ID3D11DeviceContext3> deferredCtx;
    ASSERT_HRESULT_SUCCEEDED(gpuDevice.device().CreateDeferredContext3(0, &deferredCtx));

    EffectRegistry registry;
    registerBuiltinEffects(registry);

    auto blush = registry.create("danji.anime_blush");
    ASSERT_NE(blush, nullptr);
    ASSERT_TRUE(blush->prepare(gpuDevice.device(), kSize).has_value());

    const float clearColor[4] = {0.f, 0.f, 0.f, 0.f};
    auto renderOnce = [&](IEffect& fx, const Anchor& anchor,
                          const tracking::TrackingResult* tracking) -> PixelStats {
        deferredCtx->ClearRenderTargetView(outRtv.Get(), clearColor);
        EffectRenderContext ctx{};
        ctx.context    = deferredCtx.Get();
        ctx.target     = outRtv.Get();
        ctx.targetSize = kSize;
        ctx.tracking   = tracking;
        ctx.outputTime = Clock::now();
        ctx.deltaTime  = std::chrono::milliseconds(16);
        ctx.frameIndex = 1;
        ctx.quality    = QualityTier::High;
        ctx.anchor     = anchor;
        fx.render(ctx);

        Microsoft::WRL::ComPtr<ID3D11CommandList> cmdList;
        EXPECT_HRESULT_SUCCEEDED(deferredCtx->FinishCommandList(FALSE, &cmdList));
        gpuDevice.immediateContext().ExecuteCommandList(cmdList.Get(), FALSE);
        return inspectRgba16fTarget(gpuDevice.device(), gpuDevice.immediateContext(),
                                    *(*outFrame)->texture.Get(), kSize);
    };

    // Build a synthetic 478-point Face Mesh on the LEFT side of the frame.
    auto makeFaceTracking = [](float cx, float cy, float rollRad) {
        tracking::TrackingResult tr{};
        tracking::Subject        sub{};
        tracking::Face           face{};
        face.landmarks.resize(478);
        for (auto& lm : face.landmarks) {
            lm = tracking::Landmark{.x = cx, .y = cy, .z = 0.f, .confidence = 0.95f};
        }
        face.landmarks[1]   = tracking::Landmark{.x = cx, .y = cy, .z = 0.f, .confidence = 0.99f};
        face.landmarks[234] = tracking::Landmark{.x = cx - 0.12f, .y = cy, .z = 0.f, .confidence = 0.95f};
        face.landmarks[454] = tracking::Landmark{.x = cx + 0.12f, .y = cy, .z = 0.f, .confidence = 0.95f};
        face.roll           = rollRad;
        sub.face            = std::move(face);
        tr.subject          = std::move(sub);
        return tr;
    };

    const auto leftFace  = makeFaceTracking(0.24f, 0.36f, 0.22f);
    const auto rightFace = makeFaceTracking(0.76f, 0.58f, -0.22f);

    const Anchor faceAnchor{.kind = AnchorKind::Face, .index = 0};
    const PixelStats leftStats  = renderOnce(*blush, faceAnchor, &leftFace);
    const PixelStats rightStats = renderOnce(*blush, faceAnchor, &rightFace);
    const PixelStats nullStats  = renderOnce(*blush, faceAnchor, nullptr);

    EXPECT_EQ(leftStats.nonFiniteCount, 0U);
    EXPECT_EQ(rightStats.nonFiniteCount, 0U);
    EXPECT_EQ(nullStats.nonFiniteCount, 0U);
    EXPECT_GT(leftStats.visiblePixels, 0U);
    EXPECT_GT(rightStats.visiblePixels, 0U);
    EXPECT_GT(nullStats.visiblePixels, 0U);

    // Centroid must track from left half to right half, and fallback near center when untracked.
    EXPECT_LT(leftStats.centroidX, 0.38);
    EXPECT_GT(rightStats.centroidX, 0.62);
    EXPECT_GT(nullStats.centroidX, 0.42);
    EXPECT_LT(nullStats.centroidX, 0.58);

    blush->release();

    // Verify hand-anchored particle effect falls back cleanly with null tracking and follows RightHand.
    auto sparkles = registry.create("danji.starlight_sparkle");
    ASSERT_NE(sparkles, nullptr);
    ASSERT_TRUE(sparkles->prepare(gpuDevice.device(), kSize).has_value());

    tracking::TrackingResult handTracking{};
    tracking::Subject        handSub{};
    tracking::Hand           rHand{};
    rHand.handedness = tracking::Handedness::Right;
    for (auto& lm : rHand.landmarks) {
        lm = tracking::Landmark{.x = 0.78f, .y = 0.40f, .z = 0.f, .confidence = 0.9f};
    }
    handSub.rightHand    = rHand;
    handTracking.subject = handSub;

    const Anchor handAnchor{.kind = AnchorKind::RightHand, .index = 8};
    const PixelStats handFallback = renderOnce(*sparkles, handAnchor, nullptr);
    EXPECT_EQ(handFallback.nonFiniteCount, 0U);

    // Run 3 frames with tracked RightHand + burst to confirm visible finite sparkles.
    PixelStats handTracked{};
    for (std::uint64_t f = 0; f < 3; ++f) {
        deferredCtx->ClearRenderTargetView(outRtv.Get(), clearColor);
        EffectRenderContext ctx{};
        ctx.context           = deferredCtx.Get();
        ctx.target            = outRtv.Get();
        ctx.targetSize        = kSize;
        ctx.tracking          = &handTracking;
        ctx.outputTime        = Clock::now();
        ctx.deltaTime         = std::chrono::milliseconds(16);
        ctx.frameIndex        = f + 1;
        ctx.triggerGeneration = 1;
        ctx.quality           = QualityTier::High;
        ctx.anchor            = handAnchor;
        sparkles->render(ctx);

        Microsoft::WRL::ComPtr<ID3D11CommandList> cmdList;
        ASSERT_HRESULT_SUCCEEDED(deferredCtx->FinishCommandList(FALSE, &cmdList));
        gpuDevice.immediateContext().ExecuteCommandList(cmdList.Get(), FALSE);
        handTracked = inspectRgba16fTarget(gpuDevice.device(), gpuDevice.immediateContext(),
                                           *(*outFrame)->texture.Get(), kSize);
    }
    EXPECT_EQ(handTracked.nonFiniteCount, 0U);
    EXPECT_GT(handTracked.visiblePixels, 0U);
    EXPECT_GT(handTracked.centroidX, 0.55);

    sparkles->release();
    EXPECT_EQ(gpuDevice.removedReason(), S_OK);
}

TEST(AnimeEffectsGpuTest, SteadyStateMultiLayerStackStressAndResizeOnWarp) {
    auto deviceRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                             .debugLayer = false,
                                             .videoSupport = false});
    ASSERT_TRUE(deviceRes.has_value()) << deviceRes.error().message;
    auto& gpuDevice = **deviceRes;

    constexpr Size2D kSmall{160, 90};
    constexpr Size2D kLarge{320, 180};
    gpu::TexturePool pool(gpuDevice.device(), 4);

    auto makeTarget = [&](Size2D sz, std::uint64_t fid) {
        auto frame = pool.acquire(gpu::TextureDesc{.size = sz, .format = gpu::PixelFormat::RGBA16F},
                                  FrameId{fid}, Clock::now());
        EXPECT_TRUE(frame.has_value());
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
        EXPECT_HRESULT_SUCCEEDED(
            gpuDevice.device().CreateRenderTargetView((*frame)->texture.Get(), nullptr, &rtv));
        return std::pair{std::move(*frame), std::move(rtv)};
    };

    auto [smallFrame, smallRtv] = makeTarget(kSmall, 100);
    auto [largeFrame, largeRtv] = makeTarget(kLarge, 101);
    auto [sceneFrame, sceneRtv] = makeTarget(kSmall, 102);

    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sceneSrv;
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateShaderResourceView(sceneFrame->texture.Get(), nullptr, &sceneSrv));
    const float hdrColor[4] = {1.1f, 0.9f, 1.05f, 1.0f};
    gpuDevice.immediateContext().ClearRenderTargetView(sceneRtv.Get(), hdrColor);

    Microsoft::WRL::ComPtr<ID3D11DeviceContext3> deferredCtx;
    ASSERT_HRESULT_SUCCEEDED(gpuDevice.device().CreateDeferredContext3(0, &deferredCtx));

    EffectRegistry registry;
    registerBuiltinEffects(registry);

    const std::array<std::string_view, 4> kStackIds = {
        "danji.soft_bloom", "danji.neon_aura", "danji.heart_particles", "danji.magic_circle"};
    std::vector<std::unique_ptr<IEffect>> stack;
    std::vector<Anchor>                   anchors;
    for (auto id : kStackIds) {
        auto fx = registry.create(id);
        ASSERT_NE(fx, nullptr);
        ASSERT_TRUE(fx->prepare(gpuDevice.device(), kSmall).has_value());
        const auto* desc = registry.findDescriptor(id);
        ASSERT_NE(desc, nullptr);
        stack.push_back(std::move(fx));
        anchors.push_back(desc->defaultAnchor);
    }

    const float clearColor[4] = {0.f, 0.f, 0.f, 0.f};
    const auto  baseTime      = Clock::now();

    auto runFrames = [&](ID3D11RenderTargetView* rtv, Size2D sz, std::uint64_t startFrame,
                         std::uint64_t count) {
        for (std::uint64_t i = 0; i < count; ++i) {
            const std::uint64_t f = startFrame + i;
            deferredCtx->ClearRenderTargetView(rtv, clearColor);
            for (std::size_t idx = 0; idx < stack.size(); ++idx) {
                EffectRenderContext ctx{};
                ctx.context           = deferredCtx.Get();
                ctx.sceneBelow        = sceneSrv.Get();
                ctx.cameraSrv         = sceneSrv.Get();
                ctx.target            = rtv;
                ctx.targetSize        = sz;
                ctx.outputTime        = baseTime + std::chrono::milliseconds(16 * f);
                ctx.deltaTime         = std::chrono::milliseconds(16);
                ctx.frameIndex        = f;
                ctx.triggerGeneration = (f % 3 == 0) ? (f / 3) : 0U;
                ctx.timeSinceTrigger  = std::chrono::milliseconds(16 * (f % 3));
                ctx.quality           = static_cast<QualityTier>(f % 3);
                ctx.anchor            = anchors[idx];
                stack[idx]->render(ctx);
            }
            Microsoft::WRL::ComPtr<ID3D11CommandList> cmdList;
            ASSERT_HRESULT_SUCCEEDED(deferredCtx->FinishCommandList(FALSE, &cmdList));
            gpuDevice.immediateContext().ExecuteCommandList(cmdList.Get(), FALSE);
        }
    };

    // 1. Steady-state 6 frames at initial size.
    runFrames(smallRtv.Get(), kSmall, 1, 6);
    const PixelStats stats1 = inspectRgba16fTarget(
        gpuDevice.device(), gpuDevice.immediateContext(), *smallFrame->texture.Get(), kSmall);
    EXPECT_EQ(stats1.nonFiniteCount, 0U);
    EXPECT_GT(stats1.visiblePixels, 0U);

    // 2. Dynamic resize transition (simulating 1080p -> 4K mode switch) + reset.
    for (auto& fx : stack) {
        ASSERT_TRUE(fx->resize(gpuDevice.device(), kLarge).has_value());
        fx->reset();
    }
    runFrames(largeRtv.Get(), kLarge, 10, 4);
    const PixelStats stats2 = inspectRgba16fTarget(
        gpuDevice.device(), gpuDevice.immediateContext(), *largeFrame->texture.Get(), kLarge);
    EXPECT_EQ(stats2.nonFiniteCount, 0U);
    EXPECT_GT(stats2.visiblePixels, 0U);

    for (auto& fx : stack) {
        fx->release();
    }
    EXPECT_EQ(gpuDevice.removedReason(), S_OK);
}

TEST(AnimeEffectsGpuTest, NeonAuraFollows256x256R8PersonMatteOnWarp) {
    auto deviceRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                             .debugLayer = false,
                                             .videoSupport = false});
    ASSERT_TRUE(deviceRes.has_value()) << deviceRes.error().message;
    auto& gpuDevice = **deviceRes;

    constexpr Size2D kOutSize{160, 90};
    constexpr UINT   kMatteW = 256;
    constexpr UINT   kMatteH = 256;

    // Build an M2.3b-conforming 256x256 R8_UNORM matte (1 = person on left side, 0 = background).
    std::vector<std::uint8_t> mattePixels(kMatteW * kMatteH, 0U);
    for (UINT y = 0; y < kMatteH; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kMatteH);
        for (UINT x = 0; x < kMatteW; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kMatteW);
            const float dx = u - 0.28f;
            const float dy = v - 0.50f;
            if (dx * dx + dy * dy <= 0.14f * 0.14f) {
                mattePixels[y * kMatteW + x] = 255U;
            }
        }
    }

    D3D11_TEXTURE2D_DESC matteDesc{};
    matteDesc.Width            = kMatteW;
    matteDesc.Height           = kMatteH;
    matteDesc.MipLevels        = 1;
    matteDesc.ArraySize        = 1;
    matteDesc.Format           = DXGI_FORMAT_R8_UNORM;
    matteDesc.SampleDesc.Count = 1;
    matteDesc.Usage            = D3D11_USAGE_IMMUTABLE;
    matteDesc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData{.pSysMem = mattePixels.data(), .SysMemPitch = kMatteW};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> matteTex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> matteSrv;
    ASSERT_HRESULT_SUCCEEDED(gpuDevice.device().CreateTexture2D(&matteDesc, &initData, &matteTex));
    ASSERT_HRESULT_SUCCEEDED(gpuDevice.device().CreateShaderResourceView(matteTex.Get(), nullptr, &matteSrv));

    gpu::TexturePool pool(gpuDevice.device(), 2);
    auto outFrame = pool.acquire(gpu::TextureDesc{.size = kOutSize, .format = gpu::PixelFormat::RGBA16F},
                                 FrameId{200}, Clock::now());
    ASSERT_TRUE(outFrame.has_value());
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> outRtv;
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateRenderTargetView((*outFrame)->texture.Get(), nullptr, &outRtv));

    Microsoft::WRL::ComPtr<ID3D11DeviceContext3> deferredCtx;
    ASSERT_HRESULT_SUCCEEDED(gpuDevice.device().CreateDeferredContext3(0, &deferredCtx));

    EffectRegistry registry;
    registerBuiltinEffects(registry);
    auto aura = registry.create("danji.neon_aura");
    ASSERT_NE(aura, nullptr);
    ASSERT_TRUE(aura->prepare(gpuDevice.device(), kOutSize).has_value());

    const float clearColor[4] = {0.f, 0.f, 0.f, 0.f};
    deferredCtx->ClearRenderTargetView(outRtv.Get(), clearColor);

    EffectRenderContext ctx{};
    ctx.context         = deferredCtx.Get();
    ctx.segmentationSrv = matteSrv.Get();
    ctx.target          = outRtv.Get();
    ctx.targetSize      = kOutSize;
    ctx.outputTime      = Clock::now();
    ctx.deltaTime       = std::chrono::milliseconds(16);
    ctx.frameIndex      = 1;
    ctx.quality         = QualityTier::High;
    ctx.anchor          = Anchor{.kind = AnchorKind::Silhouette, .index = 0};
    aura->render(ctx);

    Microsoft::WRL::ComPtr<ID3D11CommandList> cmdList;
    ASSERT_HRESULT_SUCCEEDED(deferredCtx->FinishCommandList(FALSE, &cmdList));
    gpuDevice.immediateContext().ExecuteCommandList(cmdList.Get(), FALSE);

    const PixelStats stats = inspectRgba16fTarget(
        gpuDevice.device(), gpuDevice.immediateContext(), *(*outFrame)->texture.Get(), kOutSize);
    EXPECT_EQ(stats.nonFiniteCount, 0U);
    EXPECT_GT(stats.visiblePixels, 0U);
    // Aura rim must track the left-side matte silhouette (around u = 0.28).
    EXPECT_LT(stats.centroidX, 0.42);

    aura->release();
    EXPECT_EQ(gpuDevice.removedReason(), S_OK);
}

TEST(AnimeEffectsGpuTest, AllBuiltinEffectsAllocateZeroHeapMemoryInRender) {
    {  // Verify the counting operator new is active in this binary.
        const auto before = tVfxAllocations;
        auto probe = std::make_unique<int>(42);
        ASSERT_GT(tVfxAllocations, before);
    }

    auto deviceRes = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp,
                                             .debugLayer = false,
                                             .videoSupport = false});
    ASSERT_TRUE(deviceRes.has_value()) << deviceRes.error().message;
    auto& gpuDevice = **deviceRes;

    constexpr Size2D kSize{160, 90};
    gpu::TexturePool pool(gpuDevice.device(), 3);
    auto outFrame = pool.acquire(gpu::TextureDesc{.size = kSize, .format = gpu::PixelFormat::RGBA16F},
                                 FrameId{300}, Clock::now());
    auto sceneFrame = pool.acquire(gpu::TextureDesc{.size = kSize, .format = gpu::PixelFormat::RGBA16F},
                                   FrameId{301}, Clock::now());
    auto segFrame = pool.acquire(gpu::TextureDesc{.size = kSize, .format = gpu::PixelFormat::R8},
                                 FrameId{302}, Clock::now());
    ASSERT_TRUE(outFrame.has_value() && sceneFrame.has_value() && segFrame.has_value());

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> outRtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sceneSrv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> segSrv;
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateRenderTargetView((*outFrame)->texture.Get(), nullptr, &outRtv));
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateShaderResourceView((*sceneFrame)->texture.Get(), nullptr, &sceneSrv));
    ASSERT_HRESULT_SUCCEEDED(
        gpuDevice.device().CreateShaderResourceView((*segFrame)->texture.Get(), nullptr, &segSrv));

    Microsoft::WRL::ComPtr<ID3D11DeviceContext3> deferredCtx;
    ASSERT_HRESULT_SUCCEEDED(gpuDevice.device().CreateDeferredContext3(0, &deferredCtx));

    tracking::TrackingResult tracking{};
    tracking.sourceSize = kSize;
    tracking::Subject sub{};
    tracking::Face    face{};
    face.landmarks.resize(478);
    for (auto& lm : face.landmarks) {
        lm = tracking::Landmark{.x = 0.5f, .y = 0.42f, .z = 0.f, .confidence = 0.95f};
    }
    face.landmarks[33]  = tracking::Landmark{.x = 0.43f, .y = 0.40f, .z = 0.f, .confidence = 0.95f};
    face.landmarks[263] = tracking::Landmark{.x = 0.57f, .y = 0.40f, .z = 0.f, .confidence = 0.95f};
    face.expressions[static_cast<std::size_t>(tracking::Expression::MouthSmileLeft)]  = 0.6f;
    face.expressions[static_cast<std::size_t>(tracking::Expression::MouthSmileRight)] = 0.6f;
    sub.face         = std::move(face);
    tracking.subject = std::move(sub);

    EffectRegistry registry;
    registerBuiltinEffects(registry);
    const auto allDescriptors = registry.descriptors();
    ASSERT_EQ(allDescriptors.size(), 16U);

    const auto baseTime = Clock::now();
    for (const auto& desc : allDescriptors) {
        SCOPED_TRACE(desc.typeId);
        auto effect = registry.create(desc.typeId);
        ASSERT_NE(effect, nullptr);
        ASSERT_TRUE(effect->prepare(gpuDevice.device(), kSize).has_value());

        ParamMap params;
        for (const auto& spec : desc.parameters) {
            params.emplace(spec.id, spec.defaultValue);
        }

        EffectRenderContext ctx{};
        ctx.context         = deferredCtx.Get();
        ctx.sceneBelow      = sceneSrv.Get();
        ctx.cameraSrv       = sceneSrv.Get();
        ctx.segmentationSrv = segSrv.Get();
        ctx.target          = outRtv.Get();
        ctx.targetSize      = kSize;
        ctx.tracking        = &tracking;
        ctx.deltaTime       = std::chrono::milliseconds(16);
        ctx.quality         = QualityTier::High;
        ctx.anchor          = desc.defaultAnchor;
        ctx.params          = &params;

        // Warm up 1 frame, then assert strictly 0 C++ heap allocations across 5 steady-state frames.
        for (std::uint64_t f = 0; f < 6; ++f) {
            ctx.frameIndex        = f + 1;
            ctx.outputTime        = baseTime + std::chrono::milliseconds(16 * f);
            ctx.triggerGeneration = (f == 2) ? 1U : 0U;
            if (f >= 2) {
                ctx.timeSinceTrigger = std::chrono::milliseconds(16 * (f - 2));
            }

            const auto allocsBefore = tVfxAllocations;
            effect->render(ctx);
            const auto allocsAfter = tVfxAllocations;
            if (f >= 1) {
                EXPECT_EQ(allocsAfter, allocsBefore)
                    << "ADR-0012 violation: IEffect::render() allocated heap memory on frame " << f;
            }

            Microsoft::WRL::ComPtr<ID3D11CommandList> cmdList;
            ASSERT_HRESULT_SUCCEEDED(deferredCtx->FinishCommandList(FALSE, &cmdList));
            gpuDevice.immediateContext().ExecuteCommandList(cmdList.Get(), FALSE);
        }

        effect->release();
    }
    EXPECT_EQ(gpuDevice.removedReason(), S_OK);
}

}  // namespace
}  // namespace danji::vfx
