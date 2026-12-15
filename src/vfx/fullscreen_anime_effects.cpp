// Danji Cam — Fullscreen-pass anime GPU effects implementation (Direct3D 11 + HLSL SM 5.0).
#include "fullscreen_anime_effects.h"

#include "generated_custom_sprite_hlsl.h"
#include "generated_neon_aura_hlsl.h"
#include "generated_soft_bloom_hlsl.h"
#include "generated_speedlines_hlsl.h"
#include "shader_compiler.h"
#include "vfx_param_helpers.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>

namespace danji::vfx {
namespace {

struct alignas(16) AuraParamsCb {
    float         auraColor[4];
    float         targetSize[2];
    float         elapsedTime;
    float         intensity;
    float         edgeWidth;
    std::uint32_t styleIndex;
    std::uint32_t hasSegmentation;
    float         pad0;
};
static_assert(sizeof(AuraParamsCb) % 16 == 0);

struct alignas(16) SpeedlinesParamsCb {
    float         anchorPos[2];
    float         targetSize[2];
    float         elapsedTime;
    float         lineDensity;
    float         innerRadius;
    std::uint32_t inverted;
};
static_assert(sizeof(SpeedlinesParamsCb) % 16 == 0);

struct alignas(16) BloomParamsCb {
    float         targetSize[2];
    float         threshold;
    float         strength;
    std::uint32_t hasSource;
    float         pad0[3];
};
static_assert(sizeof(BloomParamsCb) % 16 == 0);

struct alignas(16) SpriteParamsCb {
    float         tintColor[4];
    float         anchorPos[2];
    float         targetSize[2];
    float         scale;
    float         rotationRad;
    float         bobAmplitude;
    float         elapsedTime;
    std::uint32_t hasTexture;
    float         pad0[3];
};
static_assert(sizeof(SpriteParamsCb) % 16 == 0);

float stepElapsed(float& elapsed, Duration deltaTime) noexcept {
    const float rawDt = std::chrono::duration<float>(deltaTime).count();
    const float dt    = std::clamp(rawDt > 0.f ? rawDt : (1.f / 60.f), 0.0001f, 0.1f);
    elapsed += dt;
    return elapsed;
}

std::uint32_t auraStyleToIndex(std::string_view style) noexcept {
    if (style == "Ki Flame") return 1U;
    if (style == "Sakura Mist") return 2U;
    if (style == "Void") return 3U;
    return 0U;  // Electric
}

}  // namespace

// ---- FullscreenPassState ---------------------------------------------------

Result<void> FullscreenPassState::prepare(ID3D11Device5& device, Size2D size,
                                          std::string_view hlslSource, std::string_view sourceName,
                                          UINT cbByteWidth) {
    release();
    outputSize = size;

    auto vsBlob = compileHlsl(hlslSource, sourceName, "VSMain", "vs_5_0");
    if (!vsBlob) return std::unexpected(vsBlob.error());
    auto psBlob = compileHlsl(hlslSource, sourceName, "PSMain", "ps_5_0");
    if (!psBlob) return std::unexpected(psBlob.error());

    HRESULT hr = device.CreateVertexShader((*vsBlob)->GetBufferPointer(),
                                           (*vsBlob)->GetBufferSize(), nullptr, &vs);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateVertexShader failed", hr); }

    hr = device.CreatePixelShader((*psBlob)->GetBufferPointer(), (*psBlob)->GetBufferSize(),
                                  nullptr, &ps);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreatePixelShader failed", hr); }

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth      = cbByteWidth;
    cbDesc.Usage          = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device.CreateBuffer(&cbDesc, nullptr, &cb);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateBuffer (CB) failed", hr); }

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    hr = device.CreateSamplerState(&sampDesc, &linearClamp);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateSamplerState failed", hr); }

    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable           = FALSE;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = device.CreateBlendState(&bd, &blend);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateBlendState failed", hr); }

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    hr = device.CreateRasterizerState(&rd, &raster);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateRasterizerState failed", hr); }

    D3D11_DEPTH_STENCIL_DESC ds{};
    hr = device.CreateDepthStencilState(&ds, &depth);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateDepthStencilState failed", hr); }

    elapsedSeconds = 0.f;
    prepared       = true;
    return {};
}

void FullscreenPassState::draw(const EffectRenderContext& ctx, const void* cbData,
                               std::size_t cbSize, ID3D11ShaderResourceView* psSrv0) const {
    if (!prepared || ctx.context == nullptr || ctx.target == nullptr) return;
    const Size2D sz = (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : outputSize;
    if (sz.width == 0 || sz.height == 0) return;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx.context->Map(cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
    std::memcpy(mapped.pData, cbData, cbSize);
    ctx.context->Unmap(cb.Get(), 0);

    D3D11_VIEWPORT vp{0.f, 0.f, static_cast<float>(sz.width), static_cast<float>(sz.height), 0.f, 1.f};
    ID3D11RenderTargetView* rtv = ctx.target;
    ctx.context->OMSetRenderTargets(1, &rtv, nullptr);
    ctx.context->RSSetViewports(1, &vp);
    ctx.context->RSSetState(raster.Get());
    ctx.context->OMSetDepthStencilState(depth.Get(), 0);
    const float bf[4] = {0.f, 0.f, 0.f, 0.f};
    ctx.context->OMSetBlendState(blend.Get(), bf, 0xFFFFFFFFU);
    ctx.context->IASetInputLayout(nullptr);
    ctx.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ID3D11Buffer*       cbPtr   = cb.Get();
    ID3D11SamplerState* sampPtr = linearClamp.Get();
    ctx.context->VSSetShader(vs.Get(), nullptr, 0);
    ctx.context->PSSetShader(ps.Get(), nullptr, 0);
    ctx.context->PSSetConstantBuffers(0, 1, &cbPtr);
    ctx.context->PSSetSamplers(0, 1, &sampPtr);
    if (psSrv0 != nullptr) {
        ctx.context->PSSetShaderResources(0, 1, &psSrv0);
    }

    ctx.context->Draw(3, 0);

    if (psSrv0 != nullptr) {
        ID3D11ShaderResourceView* nullSrv = nullptr;
        ctx.context->PSSetShaderResources(0, 1, &nullSrv);
    }
}

void FullscreenPassState::release() noexcept {
    depth.Reset();
    raster.Reset();
    blend.Reset();
    linearClamp.Reset();
    cb.Reset();
    ps.Reset();
    vs.Reset();
    prepared = false;
}

// ---- NeonAuraEffect --------------------------------------------------------

EffectDescriptor NeonAuraEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Anime Power Aura",
        .category        = "Aura",
        .description     = "Silhouette-anchored energy flame aura with HDR rim glow.",
        .defaultBlend    = BlendMode::Add,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Silhouette, .index = 0},
        .supportsTrigger = false,
        .parameters      = NeonAuraEffect().parameters(),
    };
}

std::vector<ParamSpec> NeonAuraEffect::parameters() const {
    return {
        ParamSpec{.id = "intensity", .displayName = "Aura Intensity", .group = "Appearance",
                  .defaultValue = 1.2f, .min = 0.f, .max = 3.f, .step = 0.05f},
        ParamSpec{.id = "edge_width", .displayName = "Edge Width", .group = "Appearance",
                  .defaultValue = 0.30f, .min = 0.05f, .max = 1.f, .step = 0.02f},
        ParamSpec{.id = "aura_color", .displayName = "Aura Color", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{0.24f, 0.76f, 1.0f, 1.0f},
                  .hint = ParamHint::Color},
        ParamSpec{.id = "style", .displayName = "Flame Style", .group = "Appearance",
                  .defaultValue = std::string{"Electric"}, .hint = ParamHint::Enum,
                  .enumOptions = {"Electric", "Ki Flame", "Sakura Mist", "Void"}},
    };
}

Result<void> NeonAuraEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kNeonAuraHlsl, "neon_aura.hlsl", sizeof(AuraParamsCb));
}

Result<void> NeonAuraEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void NeonAuraEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void NeonAuraEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz = (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const auto col  = detail::getColorParam(ctx.params, "aura_color", {0.24f, 0.76f, 1.0f, 1.0f});
    AuraParamsCb cb{};
    cb.auraColor[0]    = detail::srgbToLinear(col[0]);
    cb.auraColor[1]    = detail::srgbToLinear(col[1]);
    cb.auraColor[2]    = detail::srgbToLinear(col[2]);
    cb.auraColor[3]    = 1.f;
    cb.targetSize[0]   = static_cast<float>(sz.width);
    cb.targetSize[1]   = static_cast<float>(sz.height);
    cb.elapsedTime     = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.intensity       = detail::getFloatParam(ctx.params, "intensity", 1.2f);
    cb.edgeWidth       = detail::getFloatParam(ctx.params, "edge_width", 0.30f);
    cb.styleIndex      = auraStyleToIndex(detail::getStringParam(ctx.params, "style", "Electric"));
    cb.hasSegmentation = (ctx.segmentationSrv != nullptr) ? 1U : 0U;
    pass_.draw(ctx, &cb, sizeof(cb), ctx.segmentationSrv);
}

void NeonAuraEffect::release() noexcept { pass_.release(); }

// ---- SpeedlinesEffect ------------------------------------------------------

EffectDescriptor SpeedlinesEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Anime Speedlines",
        .category        = "Anime",
        .description     = "Radial manga action lines focusing attention on the tracked face.",
        .defaultBlend    = BlendMode::Screen,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Face, .index = 0},
        .supportsTrigger = true,
        .parameters      = SpeedlinesEffect().parameters(),
    };
}

std::vector<ParamSpec> SpeedlinesEffect::parameters() const {
    return {
        ParamSpec{.id = "line_density", .displayName = "Line Density", .group = "Appearance",
                  .defaultValue = 0.65f, .min = 0.1f, .max = 1.f, .step = 0.05f},
        ParamSpec{.id = "inner_radius", .displayName = "Focus Radius", .group = "Appearance",
                  .defaultValue = 0.48f, .min = 0.15f, .max = 0.85f, .step = 0.02f},
        ParamSpec{.id = "inverted", .displayName = "Dark Manga Ink", .group = "Appearance",
                  .defaultValue = false},
    };
}

Result<void> SpeedlinesEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kSpeedlinesHlsl, "speedlines.hlsl", sizeof(SpeedlinesParamsCb));
}

Result<void> SpeedlinesEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void SpeedlinesEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void SpeedlinesEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz   = (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const auto anchor = detail::resolveAnchorPosition(ctx.anchor, ctx.tracking, {0.5f, 0.40f});
    SpeedlinesParamsCb cb{};
    cb.anchorPos[0]  = anchor[0];
    cb.anchorPos[1]  = anchor[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.lineDensity   = detail::getFloatParam(ctx.params, "line_density", 0.65f);
    cb.innerRadius   = detail::getFloatParam(ctx.params, "inner_radius", 0.48f);
    cb.inverted      = detail::getBoolParam(ctx.params, "inverted", false) ? 1U : 0U;
    pass_.draw(ctx, &cb, sizeof(cb), nullptr);
}

void SpeedlinesEffect::release() noexcept { pass_.release(); }

// ---- SoftBloomEffect -------------------------------------------------------

EffectDescriptor SoftBloomEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Cinematic Bloom",
        .category        = "Lighting",
        .description     = "Dreamy anime highlight bloom with adjustable threshold and warmth.",
        .defaultBlend    = BlendMode::Screen,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Screen, .index = 0},
        .supportsTrigger = false,
        .parameters      = SoftBloomEffect().parameters(),
    };
}

std::vector<ParamSpec> SoftBloomEffect::parameters() const {
    return {
        ParamSpec{.id = "threshold", .displayName = "Threshold", .group = "Lighting",
                  .defaultValue = 0.72f, .min = 0.1f, .max = 1.5f, .step = 0.02f},
        ParamSpec{.id = "strength", .displayName = "Strength", .group = "Lighting",
                  .defaultValue = 0.55f, .min = 0.f, .max = 2.f, .step = 0.05f},
    };
}

Result<void> SoftBloomEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kSoftBloomHlsl, "soft_bloom.hlsl", sizeof(BloomParamsCb));
}

Result<void> SoftBloomEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void SoftBloomEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void SoftBloomEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz = (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    ID3D11ShaderResourceView* src = (ctx.sceneBelow != nullptr) ? ctx.sceneBelow : ctx.cameraSrv;
    BloomParamsCb cb{};
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.threshold     = detail::getFloatParam(ctx.params, "threshold", 0.72f);
    cb.strength      = detail::getFloatParam(ctx.params, "strength", 0.55f);
    cb.hasSource     = (src != nullptr) ? 1U : 0U;
    pass_.draw(ctx, &cb, sizeof(cb), src);
}

void SoftBloomEffect::release() noexcept { pass_.release(); }

// ---- CustomSpriteEffect ----------------------------------------------------

EffectDescriptor CustomSpriteEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Custom Sprite Sticker",
        .category        = "Custom",
        .description     = "Renders a user-imported PNG/JPG/WebP asset anchored to face, hands, or screen.",
        .defaultBlend    = BlendMode::Normal,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Face, .index = 0},
        .supportsTrigger = false,
        .parameters      = CustomSpriteEffect().parameters(),
    };
}

std::vector<ParamSpec> CustomSpriteEffect::parameters() const {
    return {
        ParamSpec{.id = "asset_id", .displayName = "Image Asset", .group = "Asset",
                  .defaultValue = std::string{}, .hint = ParamHint::AssetImage,
                  .animatable = false},
        ParamSpec{.id = "scale", .displayName = "Scale", .group = "Transform",
                  .defaultValue = 0.28f, .min = 0.04f, .max = 1.2f, .step = 0.02f},
        ParamSpec{.id = "rotation", .displayName = "Rotation (deg)", .group = "Transform",
                  .defaultValue = 0.f, .min = -180.f, .max = 180.f, .step = 1.f},
        ParamSpec{.id = "bob_amplitude", .displayName = "Float Bob", .group = "Motion",
                  .defaultValue = 0.015f, .min = 0.f, .max = 0.1f, .step = 0.005f},
        ParamSpec{.id = "tint_color", .displayName = "Tint", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{1.0f, 1.0f, 1.0f, 1.0f},
                  .hint = ParamHint::Color},
    };
}

Result<void> CustomSpriteEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kCustomSpriteHlsl, "custom_sprite.hlsl",
                         sizeof(SpriteParamsCb));
}

Result<void> CustomSpriteEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void CustomSpriteEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void CustomSpriteEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const std::string_view assetId = detail::getStringParam(ctx.params, "asset_id", "");
    ID3D11ShaderResourceView* spriteSrv =
        (ctx.assets != nullptr && !assetId.empty()) ? ctx.assets->resolveTexture(assetId) : nullptr;

    const auto col    = detail::getColorParam(ctx.params, "tint_color", {1.f, 1.f, 1.f, 1.f});
    const auto anchor = detail::resolveAnchorPosition(ctx.anchor, ctx.tracking, {0.5f, 0.36f});
    const float deg   = detail::getFloatParam(ctx.params, "rotation", 0.f);

    SpriteParamsCb cb{};
    cb.tintColor[0]  = detail::srgbToLinear(col[0]);
    cb.tintColor[1]  = detail::srgbToLinear(col[1]);
    cb.tintColor[2]  = detail::srgbToLinear(col[2]);
    cb.tintColor[3]  = 1.f;
    cb.anchorPos[0]  = anchor[0];
    cb.anchorPos[1]  = anchor[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.scale         = detail::getFloatParam(ctx.params, "scale", 0.28f);
    cb.rotationRad   = deg * 0.0174532925f;
    cb.bobAmplitude  = detail::getFloatParam(ctx.params, "bob_amplitude", 0.015f);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.hasTexture    = (spriteSrv != nullptr) ? 1U : 0U;
    pass_.draw(ctx, &cb, sizeof(cb), spriteSrv);
}

void CustomSpriteEffect::release() noexcept { pass_.release(); }

}  // namespace danji::vfx
