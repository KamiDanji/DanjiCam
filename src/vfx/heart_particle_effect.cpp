// Danji Cam — GPU Heart Particle Effect implementation (Direct3D 11 + HLSL SM 5.0).
#include "heart_particle_effect.h"

#include "generated_heart_particles_hlsl.h"
#include "shader_compiler.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>

namespace danji::vfx {
namespace {

// Must match HeartParticle in resources/shaders/vfx/heart_particles.hlsl.
struct alignas(16) GpuHeartParticle {
    float pos[2];
    float vel[2];
    float age;
    float lifetime;
    float size;
    float rotation;
    float spin;
    float swayPhase;
    float colorMix;
    float pad;
};
static_assert(sizeof(GpuHeartParticle) == 48);

// Must match cbuffer HeartSimParams in resources/shaders/vfx/heart_particles.hlsl.
struct alignas(16) HeartSimParamsCb {
    float         primaryColor[4];
    float         secondaryColor[4];
    float         anchorPos[2];
    float         targetSize[2];
    float         deltaTime;
    float         elapsedTime;
    float         emissionRate;
    float         baseSize;
    float         riseSpeed;
    float         spread;
    float         glowIntensity;
    float         swayAmplitude;
    std::uint32_t maxParticles;
    std::uint32_t frameIndex;
    std::uint32_t burstCount;
    std::uint32_t resetFlag;
};
static_assert(sizeof(HeartSimParamsCb) % 16 == 0);

float getFloatParam(const ParamMap* params, std::string_view key, float fallback) noexcept {
    if (params == nullptr) {
        return fallback;
    }
    const auto it = params->find(key);
    if (it == params->end()) {
        return fallback;
    }
    if (const auto* f = std::get_if<float>(&it->second)) {
        return *f;
    }
    if (const auto* i = std::get_if<std::int32_t>(&it->second)) {
        return static_cast<float>(*i);
    }
    return fallback;
}

std::uint32_t getIntParam(const ParamMap* params, std::string_view key,
                          std::uint32_t fallback) noexcept {
    if (params == nullptr) {
        return fallback;
    }
    const auto it = params->find(key);
    if (it == params->end()) {
        return fallback;
    }
    if (const auto* i = std::get_if<std::int32_t>(&it->second)) {
        return static_cast<std::uint32_t>(std::max(0, *i));
    }
    if (const auto* f = std::get_if<float>(&it->second)) {
        return static_cast<std::uint32_t>(std::max(0.f, *f));
    }
    return fallback;
}

std::array<float, 4> getColorParam(const ParamMap* params, std::string_view key,
                                   std::array<float, 4> fallback) noexcept {
    if (params == nullptr) {
        return fallback;
    }
    const auto it = params->find(key);
    if (it == params->end()) {
        return fallback;
    }
    if (const auto* c = std::get_if<std::array<float, 4>>(&it->second)) {
        return *c;
    }
    return fallback;
}

float srgbToLinear(float c) noexcept {
    const float clamped = std::clamp(c, 0.f, 1.f);
    return clamped <= 0.04045f ? (clamped / 12.92f) : std::pow((clamped + 0.055f) / 1.055f, 2.4f);
}

std::array<float, 2> resolveAnchorPosition(const Anchor& anchor,
                                           const tracking::TrackingResult* tracking) noexcept {
    // Default studio anchor: gently centered below mid-frame so hearts float upward.
    constexpr std::array<float, 2> kDefaultPos{0.5f, 0.68f};

    if (tracking == nullptr || !tracking->subject.has_value()) {
        return kDefaultPos;
    }
    const auto& subject = *tracking->subject;

    auto validLandmark = [](const tracking::Landmark& lm) noexcept {
        return lm.confidence > 0.2f;
    };

    switch (anchor.kind) {
        case AnchorKind::Face:
            if (subject.face && !subject.face->landmarks.empty()) {
                const auto& lm = subject.face->landmarks.front();
                if (validLandmark(lm)) {
                    return {std::clamp(lm.x, 0.f, 1.f), std::clamp(lm.y, 0.f, 1.f)};
                }
            }
            if (subject.body) {
                const auto& nose = subject.body->joints[static_cast<std::size_t>(
                    tracking::BodyJoint::Nose)];
                if (validLandmark(nose)) {
                    return {std::clamp(nose.x, 0.f, 1.f), std::clamp(nose.y, 0.f, 1.f)};
                }
            }
            return kDefaultPos;

        case AnchorKind::LeftHand:
            if (subject.leftHand) {
                const std::size_t idx =
                    std::min<std::size_t>(anchor.index, tracking::kHandLandmarkCount - 1);
                const auto& lm = subject.leftHand->landmarks[idx];
                if (validLandmark(lm)) {
                    return {std::clamp(lm.x, 0.f, 1.f), std::clamp(lm.y, 0.f, 1.f)};
                }
            }
            return kDefaultPos;

        case AnchorKind::RightHand:
            if (subject.rightHand) {
                const std::size_t idx =
                    std::min<std::size_t>(anchor.index, tracking::kHandLandmarkCount - 1);
                const auto& lm = subject.rightHand->landmarks[idx];
                if (validLandmark(lm)) {
                    return {std::clamp(lm.x, 0.f, 1.f), std::clamp(lm.y, 0.f, 1.f)};
                }
            }
            return kDefaultPos;

        case AnchorKind::BodyJoint:
            if (subject.body) {
                const std::size_t idx = std::min<std::size_t>(
                    anchor.index, static_cast<std::size_t>(tracking::BodyJoint::Count) - 1);
                const auto& lm = subject.body->joints[idx];
                if (validLandmark(lm)) {
                    return {std::clamp(lm.x, 0.f, 1.f), std::clamp(lm.y, 0.f, 1.f)};
                }
            }
            return kDefaultPos;

        case AnchorKind::Screen:
        case AnchorKind::Silhouette:
        default:
            return kDefaultPos;
    }
}

std::uint32_t particleCapForQuality(QualityTier quality) noexcept {
    switch (quality) {
        case QualityTier::Low: return HeartParticleEffect::kMaxParticlesLow;
        case QualityTier::Medium: return HeartParticleEffect::kMaxParticlesMedium;
        case QualityTier::High:
        default: return HeartParticleEffect::kMaxParticlesHigh;
    }
}

}  // namespace

EffectDescriptor HeartParticleEffect::descriptor() {
    EffectDescriptor desc;
    desc.typeId          = std::string(kTypeId);
    desc.displayName     = "Heart Particles";
    desc.category        = "Particles";
    desc.description     = "GPU-simulated glowing anime hearts with buoyancy, gentle sway, and one-shot burst triggers.";
    desc.defaultBlend    = BlendMode::Add;
    desc.defaultAnchor   = Anchor{.kind = AnchorKind::Face, .index = 0};
    desc.supportsTrigger = true;
    desc.parameters      = HeartParticleEffect().parameters();
    return desc;
}

std::vector<ParamSpec> HeartParticleEffect::parameters() const {
    return {
        ParamSpec{
            .id           = "emission_rate",
            .displayName  = "Emission Rate",
            .group        = "Emission",
            .defaultValue = 28.f,
            .hint         = ParamHint::Default,
            .min          = 0.f,
            .max          = 160.f,
            .step         = 1.f,
            .animatable   = true,
        },
        ParamSpec{
            .id           = "burst_count",
            .displayName  = "Burst Count",
            .group        = "Emission",
            .defaultValue = std::int32_t{36},
            .hint         = ParamHint::Integer,
            .min          = 4.f,
            .max          = 128.f,
            .step         = 1.f,
            .animatable   = false,
        },
        ParamSpec{
            .id           = "heart_size",
            .displayName  = "Heart Size",
            .group        = "Appearance",
            .defaultValue = 0.036f,
            .hint         = ParamHint::Default,
            .min          = 0.01f,
            .max          = 0.12f,
            .step         = 0.002f,
            .animatable   = true,
        },
        ParamSpec{
            .id           = "primary_color",
            .displayName  = "Primary Color",
            .group        = "Appearance",
            .defaultValue = std::array<float, 4>{1.0f, 0.28f, 0.56f, 1.0f},
            .hint         = ParamHint::Color,
            .animatable   = true,
        },
        ParamSpec{
            .id           = "secondary_color",
            .displayName  = "Secondary Color",
            .group        = "Appearance",
            .defaultValue = std::array<float, 4>{1.0f, 0.62f, 0.82f, 1.0f},
            .hint         = ParamHint::Color,
            .animatable   = true,
        },
        ParamSpec{
            .id           = "glow_intensity",
            .displayName  = "Glow Intensity",
            .group        = "Appearance",
            .defaultValue = 1.35f,
            .hint         = ParamHint::Default,
            .min          = 0.f,
            .max          = 3.f,
            .step         = 0.05f,
            .animatable   = true,
        },
        ParamSpec{
            .id           = "rise_speed",
            .displayName  = "Rise Speed",
            .group        = "Motion",
            .defaultValue = 0.24f,
            .hint         = ParamHint::Default,
            .min          = 0.02f,
            .max          = 0.90f,
            .step         = 0.01f,
            .animatable   = true,
        },
        ParamSpec{
            .id           = "spread",
            .displayName  = "Spread",
            .group        = "Motion",
            .defaultValue = 0.42f,
            .hint         = ParamHint::Default,
            .min          = 0.05f,
            .max          = 1.0f,
            .step         = 0.01f,
            .animatable   = true,
        },
        ParamSpec{
            .id           = "sway_amplitude",
            .displayName  = "Sway",
            .group        = "Motion",
            .defaultValue = 0.06f,
            .hint         = ParamHint::Default,
            .min          = 0.f,
            .max          = 0.25f,
            .step         = 0.005f,
            .animatable   = true,
        },
    };
}

Result<void> HeartParticleEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    release();
    outputSize_ = outputSize;

    auto csBlob = compileHlsl(kHeartParticlesHlsl, "heart_particles.hlsl", "CSMain", "cs_5_0");
    if (!csBlob) {
        return std::unexpected(csBlob.error());
    }
    auto vsBlob = compileHlsl(kHeartParticlesHlsl, "heart_particles.hlsl", "VSMain", "vs_5_0");
    if (!vsBlob) {
        return std::unexpected(vsBlob.error());
    }
    auto psBlob = compileHlsl(kHeartParticlesHlsl, "heart_particles.hlsl", "PSMain", "ps_5_0");
    if (!psBlob) {
        return std::unexpected(psBlob.error());
    }

    HRESULT hr = device.CreateComputeShader((*csBlob)->GetBufferPointer(),
                                            (*csBlob)->GetBufferSize(), nullptr, &computeShader_);
    if (FAILED(hr)) {
        release();
        return makeError(ErrorCode::Platform, "CreateComputeShader failed", hr);
    }

    hr = device.CreateVertexShader((*vsBlob)->GetBufferPointer(), (*vsBlob)->GetBufferSize(),
                                   nullptr, &vertexShader_);
    if (FAILED(hr)) {
        release();
        return makeError(ErrorCode::Platform, "CreateVertexShader failed", hr);
    }

    hr = device.CreatePixelShader((*psBlob)->GetBufferPointer(), (*psBlob)->GetBufferSize(),
                                  nullptr, &pixelShader_);
    if (FAILED(hr)) {
        release();
        return makeError(ErrorCode::Platform, "CreatePixelShader failed", hr);
    }

    // Constant buffer (dynamic, updated once per frame with MAP_WRITE_DISCARD).
    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth      = sizeof(HeartSimParamsCb);
    cbDesc.Usage          = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device.CreateBuffer(&cbDesc, nullptr, &simParamsCb_);
    if (FAILED(hr)) {
        release();
        return makeError(ErrorCode::Platform, "CreateBuffer (HeartSimParamsCb) failed", hr);
    }

    // GPU structured buffer for up to kMaxParticlesHigh particles (zero-initialized).
    std::vector<GpuHeartParticle> initial(kMaxParticlesHigh);
    std::memset(initial.data(), 0, initial.size() * sizeof(GpuHeartParticle));

    D3D11_BUFFER_DESC sbDesc{};
    sbDesc.ByteWidth           = static_cast<UINT>(initial.size() * sizeof(GpuHeartParticle));
    sbDesc.Usage               = D3D11_USAGE_DEFAULT;
    sbDesc.BindFlags           = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
    sbDesc.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    sbDesc.StructureByteStride = sizeof(GpuHeartParticle);

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = initial.data();
    hr = device.CreateBuffer(&sbDesc, &initData, &particleBuffer_);
    if (FAILED(hr)) {
        release();
        return makeError(ErrorCode::Platform, "CreateBuffer (HeartParticle) failed", hr);
    }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
    uavDesc.Format              = DXGI_FORMAT_UNKNOWN;
    uavDesc.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
    uavDesc.Buffer.FirstElement = 0;
    uavDesc.Buffer.NumElements  = kMaxParticlesHigh;
    hr = device.CreateUnorderedAccessView(particleBuffer_.Get(), &uavDesc, &particleUav_);
    if (FAILED(hr)) {
        release();
        return makeError(ErrorCode::Platform, "CreateUnorderedAccessView failed", hr);
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format               = DXGI_FORMAT_UNKNOWN;
    srvDesc.ViewDimension        = D3D11_SRV_DIMENSION_BUFFER;
    srvDesc.Buffer.FirstElement  = 0;
    srvDesc.Buffer.NumElements   = kMaxParticlesHigh;
    hr = device.CreateShaderResourceView(particleBuffer_.Get(), &srvDesc, &particleSrv_);
    if (FAILED(hr)) {
        release();
        return makeError(ErrorCode::Platform, "CreateShaderResourceView failed", hr);
    }

    // Premultiplied-alpha blending into the layer's RGBA16F target.
    D3D11_BLEND_DESC blendDesc{};
    blendDesc.RenderTarget[0].BlendEnable           = TRUE;
    blendDesc.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = device.CreateBlendState(&blendDesc, &blendState_);
    if (FAILED(hr)) {
        release();
        return makeError(ErrorCode::Platform, "CreateBlendState failed", hr);
    }

    D3D11_RASTERIZER_DESC rastDesc{};
    rastDesc.FillMode        = D3D11_FILL_SOLID;
    rastDesc.CullMode        = D3D11_CULL_NONE;
    rastDesc.DepthClipEnable = FALSE;
    hr = device.CreateRasterizerState(&rastDesc, &rasterState_);
    if (FAILED(hr)) {
        release();
        return makeError(ErrorCode::Platform, "CreateRasterizerState failed", hr);
    }

    D3D11_DEPTH_STENCIL_DESC dsDesc{};
    dsDesc.DepthEnable   = FALSE;
    dsDesc.StencilEnable = FALSE;
    hr = device.CreateDepthStencilState(&dsDesc, &depthState_);
    if (FAILED(hr)) {
        release();
        return makeError(ErrorCode::Platform, "CreateDepthStencilState failed", hr);
    }

    elapsedSeconds_        = 0.f;
    lastTriggerGeneration_ = 0;
    needsReset_            = true;
    prepared_              = true;
    return {};
}

Result<void> HeartParticleEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    outputSize_ = outputSize;
    return {};
}

void HeartParticleEffect::reset() noexcept {
    elapsedSeconds_ = 0.f;
    needsReset_     = true;
}

void HeartParticleEffect::render(const EffectRenderContext& ctx) {
    if (!prepared_ || ctx.context == nullptr || ctx.target == nullptr) {
        return;
    }

    const Size2D targetSize =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : outputSize_;
    if (targetSize.width == 0 || targetSize.height == 0) {
        return;
    }

    const float rawDt = std::chrono::duration<float>(ctx.deltaTime).count();
    const float dt    = std::clamp(rawDt > 0.f ? rawDt : (1.f / 60.f), 0.0001f, 0.1f);
    elapsedSeconds_ += dt;

    const std::uint32_t maxParticles = particleCapForQuality(ctx.quality);
    std::uint32_t       burstCount   = 0;
    if (ctx.triggerGeneration != lastTriggerGeneration_) {
        lastTriggerGeneration_ = ctx.triggerGeneration;
        burstCount =
            std::min(getIntParam(ctx.params, "burst_count", 36U), maxParticles);
    }

    const auto primarySrgb =
        getColorParam(ctx.params, "primary_color", {1.0f, 0.28f, 0.56f, 1.0f});
    const auto secondarySrgb =
        getColorParam(ctx.params, "secondary_color", {1.0f, 0.62f, 0.82f, 1.0f});
    const auto anchorPos = resolveAnchorPosition(ctx.anchor, ctx.tracking);

    HeartSimParamsCb cb{};
    cb.primaryColor[0]   = srgbToLinear(primarySrgb[0]);
    cb.primaryColor[1]   = srgbToLinear(primarySrgb[1]);
    cb.primaryColor[2]   = srgbToLinear(primarySrgb[2]);
    cb.primaryColor[3]   = 1.f;
    cb.secondaryColor[0] = srgbToLinear(secondarySrgb[0]);
    cb.secondaryColor[1] = srgbToLinear(secondarySrgb[1]);
    cb.secondaryColor[2] = srgbToLinear(secondarySrgb[2]);
    cb.secondaryColor[3] = 1.f;
    cb.anchorPos[0]      = anchorPos[0];
    cb.anchorPos[1]      = anchorPos[1];
    cb.targetSize[0]     = static_cast<float>(targetSize.width);
    cb.targetSize[1]     = static_cast<float>(targetSize.height);
    cb.deltaTime         = dt;
    cb.elapsedTime       = elapsedSeconds_;
    cb.emissionRate      = getFloatParam(ctx.params, "emission_rate", 28.f);
    cb.baseSize          = getFloatParam(ctx.params, "heart_size", 0.036f);
    cb.riseSpeed         = getFloatParam(ctx.params, "rise_speed", 0.24f);
    cb.spread            = getFloatParam(ctx.params, "spread", 0.42f);
    cb.glowIntensity     = getFloatParam(ctx.params, "glow_intensity", 1.35f);
    cb.swayAmplitude     = getFloatParam(ctx.params, "sway_amplitude", 0.06f);
    cb.maxParticles      = maxParticles;
    cb.frameIndex        = static_cast<std::uint32_t>(ctx.frameIndex);
    cb.burstCount        = burstCount;
    cb.resetFlag         = needsReset_ ? 1U : 0U;
    needsReset_          = false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx.context->Map(simParamsCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        return;
    }
    std::memcpy(mapped.pData, &cb, sizeof(cb));
    ctx.context->Unmap(simParamsCb_.Get(), 0);

    // 1. Compute pass: simulate GPU particles.
    ID3D11ShaderResourceView* nullSrv = nullptr;
    ctx.context->VSSetShaderResources(0, 1, &nullSrv);

    ID3D11Buffer*              cbPtr  = simParamsCb_.Get();
    ID3D11UnorderedAccessView* uavPtr = particleUav_.Get();
    ctx.context->CSSetShader(computeShader_.Get(), nullptr, 0);
    ctx.context->CSSetConstantBuffers(0, 1, &cbPtr);
    ctx.context->CSSetUnorderedAccessViews(0, 1, &uavPtr, nullptr);

    const UINT groupCount = (maxParticles + 63U) / 64U;
    ctx.context->Dispatch(groupCount, 1, 1);

    // Unbind UAV before binding the same structured buffer as VS SRV.
    ID3D11UnorderedAccessView* nullUav = nullptr;
    ctx.context->CSSetUnorderedAccessViews(0, 1, &nullUav, nullptr);
    ctx.context->CSSetShader(nullptr, nullptr, 0);

    // 2. Render pass: draw instanced SDF heart quads into ctx.target.
    D3D11_VIEWPORT viewport{};
    viewport.Width    = static_cast<float>(targetSize.width);
    viewport.Height   = static_cast<float>(targetSize.height);
    viewport.MinDepth = 0.f;
    viewport.MaxDepth = 1.f;

    ID3D11RenderTargetView* rtv = ctx.target;
    ctx.context->OMSetRenderTargets(1, &rtv, nullptr);
    ctx.context->RSSetViewports(1, &viewport);
    ctx.context->RSSetState(rasterState_.Get());
    ctx.context->OMSetDepthStencilState(depthState_.Get(), 0);
    const float blendFactor[4] = {0.f, 0.f, 0.f, 0.f};
    ctx.context->OMSetBlendState(blendState_.Get(), blendFactor, 0xFFFFFFFFU);

    ctx.context->IASetInputLayout(nullptr);
    ctx.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D11ShaderResourceView* srvPtr = particleSrv_.Get();
    ctx.context->VSSetShader(vertexShader_.Get(), nullptr, 0);
    ctx.context->VSSetConstantBuffers(0, 1, &cbPtr);
    ctx.context->VSSetShaderResources(0, 1, &srvPtr);

    ctx.context->PSSetShader(pixelShader_.Get(), nullptr, 0);
    ctx.context->PSSetConstantBuffers(0, 1, &cbPtr);

    ctx.context->DrawInstanced(6, maxParticles, 0, 0);

    // Cleanly unbind SRV to avoid hazards with subsequent passes.
    ctx.context->VSSetShaderResources(0, 1, &nullSrv);
}

void HeartParticleEffect::release() noexcept {
    depthState_.Reset();
    rasterState_.Reset();
    blendState_.Reset();
    particleSrv_.Reset();
    particleUav_.Reset();
    particleBuffer_.Reset();
    simParamsCb_.Reset();
    pixelShader_.Reset();
    vertexShader_.Reset();
    computeShader_.Reset();
    prepared_   = false;
    needsReset_ = true;
}

}  // namespace danji::vfx
