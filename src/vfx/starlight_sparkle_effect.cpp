// Danji Cam — GPU Starlight Sparkles Effect implementation (Direct3D 11 + HLSL SM 5.0).
#include "starlight_sparkle_effect.h"

#include "generated_starlight_sparkles_hlsl.h"
#include "shader_compiler.h"
#include "vfx_param_helpers.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>

namespace danji::vfx {
namespace {

struct alignas(16) GpuSparkle {
    float pos[2];
    float vel[2];
    float age;
    float lifetime;
    float size;
    float twinklePhase;
};
static_assert(sizeof(GpuSparkle) == 32);

struct alignas(16) SparkleParamsCb {
    float         starColor[4];
    float         anchorPos[2];
    float         targetSize[2];
    float         deltaTime;
    float         elapsedTime;
    float         twinkleSpeed;
    std::uint32_t targetCount;
    std::uint32_t maxParticles;
    std::uint32_t frameIndex;
    std::uint32_t burstCount;
    std::uint32_t resetFlag;
};
static_assert(sizeof(SparkleParamsCb) % 16 == 0);

}  // namespace

EffectDescriptor StarlightSparkleEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Starlight Sparkles",
        .category        = "Particles",
        .description     = "Four-point anime twinkle stars anchored to face or hands.",
        .defaultBlend    = BlendMode::Add,
        .defaultAnchor   = Anchor{.kind = AnchorKind::RightHand, .index = 8},
        .supportsTrigger = true,
        .parameters      = StarlightSparkleEffect().parameters(),
    };
}

std::vector<ParamSpec> StarlightSparkleEffect::parameters() const {
    return {
        ParamSpec{.id = "sparkle_count", .displayName = "Sparkle Count", .group = "Emission",
                  .defaultValue = std::int32_t{40}, .hint = ParamHint::Integer,
                  .min = 8.f, .max = 200.f, .step = 4.f},
        ParamSpec{.id = "twinkle_speed", .displayName = "Twinkle Speed", .group = "Motion",
                  .defaultValue = 1.4f, .min = 0.2f, .max = 4.f, .step = 0.1f},
        ParamSpec{.id = "star_color", .displayName = "Star Color", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{1.0f, 0.92f, 0.55f, 1.0f},
                  .hint = ParamHint::Color},
    };
}

Result<void> StarlightSparkleEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    release();
    outputSize_ = outputSize;

    auto cs = compileHlsl(kStarlightSparklesHlsl, "starlight_sparkles.hlsl", "CSMain", "cs_5_0");
    if (!cs) return std::unexpected(cs.error());
    auto vs = compileHlsl(kStarlightSparklesHlsl, "starlight_sparkles.hlsl", "VSMain", "vs_5_0");
    if (!vs) return std::unexpected(vs.error());
    auto ps = compileHlsl(kStarlightSparklesHlsl, "starlight_sparkles.hlsl", "PSMain", "ps_5_0");
    if (!ps) return std::unexpected(ps.error());

    HRESULT hr = device.CreateComputeShader((*cs)->GetBufferPointer(), (*cs)->GetBufferSize(),
                                            nullptr, &computeShader_);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateComputeShader failed", hr); }
    hr = device.CreateVertexShader((*vs)->GetBufferPointer(), (*vs)->GetBufferSize(),
                                   nullptr, &vertexShader_);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateVertexShader failed", hr); }
    hr = device.CreatePixelShader((*ps)->GetBufferPointer(), (*ps)->GetBufferSize(),
                                  nullptr, &pixelShader_);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreatePixelShader failed", hr); }

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth      = sizeof(SparkleParamsCb);
    cbDesc.Usage          = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device.CreateBuffer(&cbDesc, nullptr, &paramsCb_);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateBuffer (SparkleCB) failed", hr); }

    std::vector<GpuSparkle> init(kMaxParticlesHigh);
    std::memset(init.data(), 0, init.size() * sizeof(GpuSparkle));
    D3D11_BUFFER_DESC sbDesc{};
    sbDesc.ByteWidth           = static_cast<UINT>(init.size() * sizeof(GpuSparkle));
    sbDesc.Usage               = D3D11_USAGE_DEFAULT;
    sbDesc.BindFlags           = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
    sbDesc.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    sbDesc.StructureByteStride = sizeof(GpuSparkle);
    D3D11_SUBRESOURCE_DATA initData{.pSysMem = init.data()};
    hr = device.CreateBuffer(&sbDesc, &initData, &sparkleBuffer_);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateBuffer (SparkleSB) failed", hr); }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
    uavDesc.Format             = DXGI_FORMAT_UNKNOWN;
    uavDesc.ViewDimension      = D3D11_UAV_DIMENSION_BUFFER;
    uavDesc.Buffer.NumElements = kMaxParticlesHigh;
    hr = device.CreateUnorderedAccessView(sparkleBuffer_.Get(), &uavDesc, &sparkleUav_);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateUAV failed", hr); }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format             = DXGI_FORMAT_UNKNOWN;
    srvDesc.ViewDimension      = D3D11_SRV_DIMENSION_BUFFER;
    srvDesc.Buffer.NumElements = kMaxParticlesHigh;
    hr = device.CreateShaderResourceView(sparkleBuffer_.Get(), &srvDesc, &sparkleSrv_);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateSRV failed", hr); }

    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable           = TRUE;
    bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = device.CreateBlendState(&bd, &blendState_);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateBlendState failed", hr); }

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    hr = device.CreateRasterizerState(&rd, &rasterState_);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateRasterizerState failed", hr); }

    D3D11_DEPTH_STENCIL_DESC ds{};
    hr = device.CreateDepthStencilState(&ds, &depthState_);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateDepthStencilState failed", hr); }

    elapsedSeconds_        = 0.f;
    lastTriggerGeneration_ = 0;
    needsReset_            = true;
    prepared_              = true;
    return {};
}

Result<void> StarlightSparkleEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    outputSize_ = outputSize;
    return {};
}

void StarlightSparkleEffect::reset() noexcept {
    elapsedSeconds_ = 0.f;
    needsReset_     = true;
}

void StarlightSparkleEffect::render(const EffectRenderContext& ctx) {
    if (!prepared_ || ctx.context == nullptr || ctx.target == nullptr) return;
    const Size2D sz = (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : outputSize_;
    if (sz.width == 0 || sz.height == 0) return;

    const float rawDt = std::chrono::duration<float>(ctx.deltaTime).count();
    const float dt    = std::clamp(rawDt > 0.f ? rawDt : (1.f / 60.f), 0.0001f, 0.1f);
    elapsedSeconds_ += dt;

    const std::uint32_t cap = detail::particleCap(ctx.quality, kMaxParticlesLow, kMaxParticlesMedium, kMaxParticlesHigh);
    std::uint32_t burst = 0;
    if (ctx.triggerGeneration != lastTriggerGeneration_) {
        lastTriggerGeneration_ = ctx.triggerGeneration;
        burst = std::min(36U, cap);
    }

    const auto col    = detail::getColorParam(ctx.params, "star_color", {1.0f, 0.92f, 0.55f, 1.0f});
    const auto anchor = detail::resolveAnchorPosition(ctx.anchor, ctx.tracking, {0.5f, 0.45f});

    SparkleParamsCb cb{};
    cb.starColor[0]  = detail::srgbToLinear(col[0]);
    cb.starColor[1]  = detail::srgbToLinear(col[1]);
    cb.starColor[2]  = detail::srgbToLinear(col[2]);
    cb.starColor[3]  = 1.f;
    cb.anchorPos[0]  = anchor[0];
    cb.anchorPos[1]  = anchor[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.deltaTime     = dt;
    cb.elapsedTime   = elapsedSeconds_;
    cb.twinkleSpeed  = detail::getFloatParam(ctx.params, "twinkle_speed", 1.4f);
    cb.targetCount   = std::min(detail::getIntParam(ctx.params, "sparkle_count", 40U), cap);
    cb.maxParticles  = cap;
    cb.frameIndex    = static_cast<std::uint32_t>(ctx.frameIndex);
    cb.burstCount    = burst;
    cb.resetFlag     = needsReset_ ? 1U : 0U;
    needsReset_      = false;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx.context->Map(paramsCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
    std::memcpy(mapped.pData, &cb, sizeof(cb));
    ctx.context->Unmap(paramsCb_.Get(), 0);

    ID3D11ShaderResourceView*  nullSrv = nullptr;
    ID3D11UnorderedAccessView* nullUav = nullptr;
    ID3D11Buffer*              cbPtr   = paramsCb_.Get();
    ID3D11UnorderedAccessView* uavPtr  = sparkleUav_.Get();

    ctx.context->VSSetShaderResources(0, 1, &nullSrv);
    ctx.context->CSSetShader(computeShader_.Get(), nullptr, 0);
    ctx.context->CSSetConstantBuffers(0, 1, &cbPtr);
    ctx.context->CSSetUnorderedAccessViews(0, 1, &uavPtr, nullptr);
    ctx.context->Dispatch((cap + 63U) / 64U, 1, 1);
    ctx.context->CSSetUnorderedAccessViews(0, 1, &nullUav, nullptr);
    ctx.context->CSSetShader(nullptr, nullptr, 0);

    D3D11_VIEWPORT vp{0.f, 0.f, static_cast<float>(sz.width), static_cast<float>(sz.height), 0.f, 1.f};
    ID3D11RenderTargetView* rtv = ctx.target;
    ctx.context->OMSetRenderTargets(1, &rtv, nullptr);
    ctx.context->RSSetViewports(1, &vp);
    ctx.context->RSSetState(rasterState_.Get());
    ctx.context->OMSetDepthStencilState(depthState_.Get(), 0);
    const float bf[4] = {0.f, 0.f, 0.f, 0.f};
    ctx.context->OMSetBlendState(blendState_.Get(), bf, 0xFFFFFFFFU);
    ctx.context->IASetInputLayout(nullptr);
    ctx.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D11ShaderResourceView* srvPtr = sparkleSrv_.Get();
    ctx.context->VSSetShader(vertexShader_.Get(), nullptr, 0);
    ctx.context->VSSetConstantBuffers(0, 1, &cbPtr);
    ctx.context->VSSetShaderResources(0, 1, &srvPtr);
    ctx.context->PSSetShader(pixelShader_.Get(), nullptr, 0);
    ctx.context->PSSetConstantBuffers(0, 1, &cbPtr);
    ctx.context->DrawInstanced(6, cap, 0, 0);
    ctx.context->VSSetShaderResources(0, 1, &nullSrv);
}

void StarlightSparkleEffect::release() noexcept {
    depthState_.Reset();
    rasterState_.Reset();
    blendState_.Reset();
    sparkleSrv_.Reset();
    sparkleUav_.Reset();
    sparkleBuffer_.Reset();
    paramsCb_.Reset();
    pixelShader_.Reset();
    vertexShader_.Reset();
    computeShader_.Reset();
    prepared_   = false;
    needsReset_ = true;
}

}  // namespace danji::vfx
