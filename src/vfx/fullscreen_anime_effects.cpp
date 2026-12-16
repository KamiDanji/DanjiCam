// Danji Cam — Fullscreen-pass anime GPU effects implementation (Direct3D 11 + HLSL SM 5.0).
#include "fullscreen_anime_effects.h"

#include "anime_anger_vein_ps.h"
#include "anime_anger_vein_vs.h"
#include "anime_blush_ps.h"
#include "anime_blush_vs.h"
#include "anime_halo_ps.h"
#include "anime_halo_vs.h"
#include "anime_rain_ps.h"
#include "anime_rain_vs.h"
#include "anime_sweatdrop_ps.h"
#include "anime_sweatdrop_vs.h"
#include "cat_ears_ps.h"
#include "cat_ears_vs.h"
#include "chromatic_glitch_ps.h"
#include "chromatic_glitch_vs.h"
#include "custom_sprite_ps.h"
#include "custom_sprite_vs.h"
#include "cyber_visor_ps.h"
#include "cyber_visor_vs.h"
#include "magic_circle_ps.h"
#include "magic_circle_vs.h"
#include "neon_aura_ps.h"
#include "neon_aura_vs.h"
#include "soft_bloom_ps.h"
#include "soft_bloom_vs.h"
#include "speedlines_ps.h"
#include "speedlines_vs.h"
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

struct alignas(16) BlushParamsCb {
    float         blushColor[4];
    float         anchorPos[2];
    float         targetSize[2];
    float         intensity;
    float         cheekSpread;
    std::uint32_t showLines;
    float         headRollRad;
};
static_assert(sizeof(BlushParamsCb) % 16 == 0);

struct alignas(16) RainParamsCb {
    float rainColor[4];
    float targetSize[2];
    float elapsedTime;
    float density;
    float windAngle;
    float fallSpeed;
    float pad0[2];
};
static_assert(sizeof(RainParamsCb) % 16 == 0);

struct alignas(16) GlitchParamsCb {
    float         targetSize[2];
    float         elapsedTime;
    float         intensity;
    float         rgbSplit;
    float         glitchSpeed;
    std::uint32_t hasSource;
    float         burstBoost;
};
static_assert(sizeof(GlitchParamsCb) % 16 == 0);

struct alignas(16) MagicCircleParamsCb {
    float runeColor[4];
    float anchorPos[2];
    float targetSize[2];
    float elapsedTime;
    float radius;
    float spinSpeed;
    float glowIntensity;
    float burstBoost;
    float pad0[3];
};
static_assert(sizeof(MagicCircleParamsCb) % 16 == 0);

struct alignas(16) SweatdropParamsCb {
    float dropColor[4];
    float anchorPos[2];
    float targetSize[2];
    float elapsedTime;
    float size;
    float bobSpeed;
    float intensity;
    float headRollRad;
    float pad0[3];
};
static_assert(sizeof(SweatdropParamsCb) % 16 == 0);

struct alignas(16) AngerVeinParamsCb {
    float veinColor[4];
    float anchorPos[2];
    float targetSize[2];
    float elapsedTime;
    float size;
    float pulseSpeed;
    float intensity;
    float headRollRad;
    float burstBoost;
    float pad0[2];
};
static_assert(sizeof(AngerVeinParamsCb) % 16 == 0);

struct alignas(16) HaloParamsCb {
    float haloColor[4];
    float anchorPos[2];
    float targetSize[2];
    float elapsedTime;
    float radius;
    float heightOffset;
    float glowIntensity;
    float headRollRad;
    float pad0[3];
};
static_assert(sizeof(HaloParamsCb) % 16 == 0);

struct alignas(16) CatEarsParamsCb {
    float outerColor[4];
    float innerColor[4];
    float anchorPos[2];
    float targetSize[2];
    float elapsedTime;
    float earScale;
    float wiggleBoost;
    float headRollRad;
};
static_assert(sizeof(CatEarsParamsCb) % 16 == 0);

struct alignas(16) CyberVisorParamsCb {
    float visorColor[4];
    float anchorPos[2];
    float targetSize[2];
    float elapsedTime;
    float visorWidth;
    float glowIntensity;
    float headRollRad;
};
static_assert(sizeof(CyberVisorParamsCb) % 16 == 0);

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
                                          std::span<const std::uint8_t> vsBytecode,
                                          std::span<const std::uint8_t> psBytecode,
                                          UINT cbByteWidth) {
    release();
    outputSize = size;

    HRESULT hr =
        device.CreateVertexShader(vsBytecode.data(), vsBytecode.size(), nullptr, &vs);
    if (FAILED(hr)) { release(); return makeError(ErrorCode::Platform, "CreateVertexShader failed", hr); }

    hr = device.CreatePixelShader(psBytecode.data(), psBytecode.size(), nullptr, &ps);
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
    return pass_.prepare(device, outputSize, kNeonAuraVs, kNeonAuraPs, sizeof(AuraParamsCb));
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
    return pass_.prepare(device, outputSize, kSpeedlinesVs, kSpeedlinesPs, sizeof(SpeedlinesParamsCb));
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
    return pass_.prepare(device, outputSize, kSoftBloomVs, kSoftBloomPs, sizeof(BloomParamsCb));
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
    return pass_.prepare(device, outputSize, kCustomSpriteVs, kCustomSpritePs,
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
    const auto anchor = detail::resolveAnchor(ctx.anchor, ctx.tracking, {0.5f, 0.36f});
    const float deg   = detail::getFloatParam(ctx.params, "rotation", 0.f);

    SpriteParamsCb cb{};
    cb.tintColor[0]  = detail::srgbToLinear(col[0]);
    cb.tintColor[1]  = detail::srgbToLinear(col[1]);
    cb.tintColor[2]  = detail::srgbToLinear(col[2]);
    cb.tintColor[3]  = 1.f;
    cb.anchorPos[0]  = anchor.pos[0];
    cb.anchorPos[1]  = anchor.pos[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.scale         = detail::getFloatParam(ctx.params, "scale", 0.28f) * anchor.scale;
    cb.rotationRad   = deg * 0.0174532925f + anchor.rollRad;
    cb.bobAmplitude  = detail::getFloatParam(ctx.params, "bob_amplitude", 0.015f);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.hasTexture    = (spriteSrv != nullptr) ? 1U : 0U;
    pass_.draw(ctx, &cb, sizeof(cb), spriteSrv);
}

void CustomSpriteEffect::release() noexcept { pass_.release(); }

// ---- AnimeBlushEffect ------------------------------------------------------

EffectDescriptor AnimeBlushEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Anime Cheek Blush",
        .category        = "Anime",
        .description     = "Face-anchored rosy anime cheek blush with optional diagonal hatch lines.",
        .defaultBlend    = BlendMode::Normal,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Face, .index = 0},
        .supportsTrigger = false,
        .parameters      = AnimeBlushEffect().parameters(),
    };
}

std::vector<ParamSpec> AnimeBlushEffect::parameters() const {
    return {
        ParamSpec{.id = "intensity", .displayName = "Blush Intensity", .group = "Appearance",
                  .defaultValue = 0.85f, .min = 0.f, .max = 1.5f, .step = 0.05f},
        ParamSpec{.id = "cheek_spread", .displayName = "Cheek Spread", .group = "Transform",
                  .defaultValue = 0.14f, .min = 0.05f, .max = 0.35f, .step = 0.01f},
        ParamSpec{.id = "show_lines", .displayName = "Anime Hatch Lines", .group = "Appearance",
                  .defaultValue = true},
        ParamSpec{.id = "blush_color", .displayName = "Blush Color", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{1.0f, 0.36f, 0.56f, 1.0f},
                  .hint = ParamHint::Color},
    };
}

Result<void> AnimeBlushEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kAnimeBlushVs, kAnimeBlushPs, sizeof(BlushParamsCb));
}

Result<void> AnimeBlushEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void AnimeBlushEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void AnimeBlushEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const auto col    = detail::getColorParam(ctx.params, "blush_color", {1.f, 0.36f, 0.56f, 1.f});
    const auto anchor = detail::resolveAnchor(ctx.anchor, ctx.tracking, {0.5f, 0.40f});

    const float smile = 0.5f * (detail::getExpressionValue(ctx.tracking, tracking::Expression::MouthSmileLeft) +
                                detail::getExpressionValue(ctx.tracking, tracking::Expression::MouthSmileRight));
    const float exprBoost = 1.f + smile * 0.35f;

    BlushParamsCb cb{};
    cb.blushColor[0] = detail::srgbToLinear(col[0]);
    cb.blushColor[1] = detail::srgbToLinear(col[1]);
    cb.blushColor[2] = detail::srgbToLinear(col[2]);
    cb.blushColor[3] = 1.f;
    cb.anchorPos[0]  = anchor.pos[0];
    cb.anchorPos[1]  = anchor.pos[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.intensity     = detail::getFloatParam(ctx.params, "intensity", 0.85f) * exprBoost;
    cb.cheekSpread   = detail::getFloatParam(ctx.params, "cheek_spread", 0.14f) * anchor.scale;
    cb.showLines     = detail::getBoolParam(ctx.params, "show_lines", true) ? 1U : 0U;
    cb.headRollRad   = anchor.rollRad;
    pass_.draw(ctx, &cb, sizeof(cb), nullptr);
}

void AnimeBlushEffect::release() noexcept { pass_.release(); }

// ---- AnimeRainEffect -------------------------------------------------------

EffectDescriptor AnimeRainEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Cinematic Anime Rain",
        .category        = "Particles",
        .description     = "Multi-layer parallax diagonal rain streaks with moonlight shimmer.",
        .defaultBlend    = BlendMode::Screen,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Screen, .index = 0},
        .supportsTrigger = false,
        .parameters      = AnimeRainEffect().parameters(),
    };
}

std::vector<ParamSpec> AnimeRainEffect::parameters() const {
    return {
        ParamSpec{.id = "density", .displayName = "Rain Density", .group = "Emission",
                  .defaultValue = 0.65f, .min = 0.1f, .max = 1.f, .step = 0.05f},
        ParamSpec{.id = "wind_angle", .displayName = "Wind Slant", .group = "Motion",
                  .defaultValue = 0.22f, .min = -0.6f, .max = 0.6f, .step = 0.02f},
        ParamSpec{.id = "fall_speed", .displayName = "Fall Speed", .group = "Motion",
                  .defaultValue = 1.0f, .min = 0.3f, .max = 2.5f, .step = 0.1f},
        ParamSpec{.id = "rain_color", .displayName = "Rain Tint", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{0.72f, 0.88f, 1.0f, 1.0f},
                  .hint = ParamHint::Color},
    };
}

Result<void> AnimeRainEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kAnimeRainVs, kAnimeRainPs, sizeof(RainParamsCb));
}

Result<void> AnimeRainEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void AnimeRainEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void AnimeRainEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const auto col = detail::getColorParam(ctx.params, "rain_color", {0.72f, 0.88f, 1.f, 1.f});

    RainParamsCb cb{};
    cb.rainColor[0]  = detail::srgbToLinear(col[0]);
    cb.rainColor[1]  = detail::srgbToLinear(col[1]);
    cb.rainColor[2]  = detail::srgbToLinear(col[2]);
    cb.rainColor[3]  = 1.f;
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.density       = detail::getFloatParam(ctx.params, "density", 0.65f);
    cb.windAngle     = detail::getFloatParam(ctx.params, "wind_angle", 0.22f);
    cb.fallSpeed     = detail::getFloatParam(ctx.params, "fall_speed", 1.0f);
    pass_.draw(ctx, &cb, sizeof(cb), nullptr);
}

void AnimeRainEffect::release() noexcept { pass_.release(); }

// ---- ChromaticGlitchEffect -------------------------------------------------

EffectDescriptor ChromaticGlitchEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Chromatic Glitch",
        .category        = "Anime",
        .description     = "Cyberpunk RGB channel split and animated horizontal glitch slices.",
        .defaultBlend    = BlendMode::Normal,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Screen, .index = 0},
        .supportsTrigger = true,
        .parameters      = ChromaticGlitchEffect().parameters(),
    };
}

std::vector<ParamSpec> ChromaticGlitchEffect::parameters() const {
    return {
        ParamSpec{.id = "intensity", .displayName = "Glitch Intensity", .group = "Appearance",
                  .defaultValue = 0.55f, .min = 0.f, .max = 1.f, .step = 0.05f},
        ParamSpec{.id = "rgb_split", .displayName = "RGB Split", .group = "Appearance",
                  .defaultValue = 0.75f, .min = 0.f, .max = 2.f, .step = 0.05f},
        ParamSpec{.id = "glitch_speed", .displayName = "Glitch Speed", .group = "Motion",
                  .defaultValue = 1.0f, .min = 0.2f, .max = 3.f, .step = 0.1f},
    };
}

Result<void> ChromaticGlitchEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kChromaticGlitchVs, kChromaticGlitchPs,
                         sizeof(GlitchParamsCb));
}

Result<void> ChromaticGlitchEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void ChromaticGlitchEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void ChromaticGlitchEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    ID3D11ShaderResourceView* src = (ctx.sceneBelow != nullptr) ? ctx.sceneBelow : ctx.cameraSrv;

    float burstBoost = 0.f;
    if (ctx.timeSinceTrigger.has_value()) {
        const float sec = std::chrono::duration<float>(*ctx.timeSinceTrigger).count();
        if (sec >= 0.f && sec < 0.35f) {
            burstBoost = (1.f - sec / 0.35f) * 0.65f;
        }
    }

    GlitchParamsCb cb{};
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.intensity     = detail::getFloatParam(ctx.params, "intensity", 0.55f);
    cb.rgbSplit      = detail::getFloatParam(ctx.params, "rgb_split", 0.75f);
    cb.glitchSpeed   = detail::getFloatParam(ctx.params, "glitch_speed", 1.0f);
    cb.hasSource     = (src != nullptr) ? 1U : 0U;
    cb.burstBoost    = burstBoost;
    pass_.draw(ctx, &cb, sizeof(cb), src);
}

void ChromaticGlitchEffect::release() noexcept { pass_.release(); }

// ---- MagicCircleEffect -----------------------------------------------------

EffectDescriptor MagicCircleEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Anime Magic Circle",
        .category        = "Aura",
        .description     = "Rotating glowing arcane rune circle anchored to your palm or face.",
        .defaultBlend    = BlendMode::Add,
        .defaultAnchor   = Anchor{.kind = AnchorKind::RightHand, .index = 9},
        .supportsTrigger = true,
        .parameters      = MagicCircleEffect().parameters(),
    };
}

std::vector<ParamSpec> MagicCircleEffect::parameters() const {
    return {
        ParamSpec{.id = "radius", .displayName = "Circle Radius", .group = "Transform",
                  .defaultValue = 0.22f, .min = 0.08f, .max = 0.45f, .step = 0.01f},
        ParamSpec{.id = "spin_speed", .displayName = "Spin Speed", .group = "Motion",
                  .defaultValue = 0.80f, .min = -3.f, .max = 3.f, .step = 0.1f},
        ParamSpec{.id = "glow_intensity", .displayName = "Rune Glow", .group = "Appearance",
                  .defaultValue = 1.30f, .min = 0.3f, .max = 2.5f, .step = 0.05f},
        ParamSpec{.id = "rune_color", .displayName = "Rune Color", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{0.22f, 0.82f, 1.0f, 1.0f},
                  .hint = ParamHint::Color},
    };
}

Result<void> MagicCircleEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kMagicCircleVs, kMagicCirclePs,
                         sizeof(MagicCircleParamsCb));
}

Result<void> MagicCircleEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void MagicCircleEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void MagicCircleEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const auto col    = detail::getColorParam(ctx.params, "rune_color", {0.22f, 0.82f, 1.0f, 1.0f});
    const auto anchor = detail::resolveAnchor(ctx.anchor, ctx.tracking, {0.5f, 0.50f});

    float burstBoost = 0.f;
    if (ctx.timeSinceTrigger.has_value()) {
        const float sec = std::chrono::duration<float>(*ctx.timeSinceTrigger).count();
        if (sec >= 0.f && sec < 0.6f) {
            burstBoost = (1.f - sec / 0.6f);
        }
    }

    MagicCircleParamsCb cb{};
    cb.runeColor[0]  = detail::srgbToLinear(col[0]);
    cb.runeColor[1]  = detail::srgbToLinear(col[1]);
    cb.runeColor[2]  = detail::srgbToLinear(col[2]);
    cb.runeColor[3]  = 1.f;
    cb.anchorPos[0]  = anchor.pos[0];
    cb.anchorPos[1]  = anchor.pos[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.radius        = detail::getFloatParam(ctx.params, "radius", 0.22f) * anchor.scale;
    cb.spinSpeed     = detail::getFloatParam(ctx.params, "spin_speed", 0.80f);
    cb.glowIntensity = detail::getFloatParam(ctx.params, "glow_intensity", 1.30f);
    cb.burstBoost    = burstBoost;
    pass_.draw(ctx, &cb, sizeof(cb), nullptr);
}

void MagicCircleEffect::release() noexcept { pass_.release(); }

// ---- AnimeSweatdropEffect --------------------------------------------------

EffectDescriptor AnimeSweatdropEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Anime Sweatdrop",
        .category        = "Anime",
        .description     = "Classic glossy comic sweatdrop anchored to the tracked temple.",
        .defaultBlend    = BlendMode::Normal,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Face, .index = 0},
        .supportsTrigger = false,
        .parameters      = AnimeSweatdropEffect().parameters(),
    };
}

std::vector<ParamSpec> AnimeSweatdropEffect::parameters() const {
    return {
        ParamSpec{.id = "size", .displayName = "Drop Size", .group = "Transform",
                  .defaultValue = 0.11f, .min = 0.04f, .max = 0.22f, .step = 0.01f},
        ParamSpec{.id = "bob_speed", .displayName = "Bob Speed", .group = "Motion",
                  .defaultValue = 1.2f, .min = 0.f, .max = 3.f, .step = 0.1f},
        ParamSpec{.id = "intensity", .displayName = "Opacity", .group = "Appearance",
                  .defaultValue = 1.0f, .min = 0.f, .max = 1.5f, .step = 0.05f},
        ParamSpec{.id = "drop_color", .displayName = "Drop Color", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{0.22f, 0.74f, 0.97f, 1.0f},
                  .hint = ParamHint::Color},
    };
}

Result<void> AnimeSweatdropEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kAnimeSweatdropVs, kAnimeSweatdropPs,
                         sizeof(SweatdropParamsCb));
}

Result<void> AnimeSweatdropEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void AnimeSweatdropEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void AnimeSweatdropEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const auto col    = detail::getColorParam(ctx.params, "drop_color", {0.22f, 0.74f, 0.97f, 1.0f});
    const auto anchor = detail::resolveAnchor(ctx.anchor, ctx.tracking, {0.5f, 0.42f});

    SweatdropParamsCb cb{};
    cb.dropColor[0]  = detail::srgbToLinear(col[0]);
    cb.dropColor[1]  = detail::srgbToLinear(col[1]);
    cb.dropColor[2]  = detail::srgbToLinear(col[2]);
    cb.dropColor[3]  = 1.f;
    cb.anchorPos[0]  = anchor.pos[0];
    cb.anchorPos[1]  = anchor.pos[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.size          = detail::getFloatParam(ctx.params, "size", 0.11f) * anchor.scale;
    cb.bobSpeed      = detail::getFloatParam(ctx.params, "bob_speed", 1.2f);
    cb.intensity     = detail::getFloatParam(ctx.params, "intensity", 1.0f);
    cb.headRollRad   = anchor.rollRad;
    pass_.draw(ctx, &cb, sizeof(cb), nullptr);
}

void AnimeSweatdropEffect::release() noexcept { pass_.release(); }

// ---- AnimeAngerVeinEffect --------------------------------------------------

EffectDescriptor AnimeAngerVeinEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Anime Anger Vein",
        .category        = "Anime",
        .description     = "Pulsing manga forehead pop-mark anchored to the tracked face.",
        .defaultBlend    = BlendMode::Normal,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Face, .index = 0},
        .supportsTrigger = true,
        .parameters      = AnimeAngerVeinEffect().parameters(),
    };
}

std::vector<ParamSpec> AnimeAngerVeinEffect::parameters() const {
    return {
        ParamSpec{.id = "size", .displayName = "Mark Size", .group = "Transform",
                  .defaultValue = 0.09f, .min = 0.04f, .max = 0.20f, .step = 0.01f},
        ParamSpec{.id = "pulse_speed", .displayName = "Throb Speed", .group = "Motion",
                  .defaultValue = 2.8f, .min = 0.f, .max = 6.f, .step = 0.2f},
        ParamSpec{.id = "intensity", .displayName = "Opacity", .group = "Appearance",
                  .defaultValue = 1.0f, .min = 0.f, .max = 1.5f, .step = 0.05f},
        ParamSpec{.id = "vein_color", .displayName = "Mark Color", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{0.94f, 0.27f, 0.27f, 1.0f},
                  .hint = ParamHint::Color},
    };
}

Result<void> AnimeAngerVeinEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kAnimeAngerVeinVs, kAnimeAngerVeinPs,
                         sizeof(AngerVeinParamsCb));
}

Result<void> AnimeAngerVeinEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void AnimeAngerVeinEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void AnimeAngerVeinEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const auto col    = detail::getColorParam(ctx.params, "vein_color", {0.94f, 0.27f, 0.27f, 1.0f});
    const auto anchor = detail::resolveAnchor(ctx.anchor, ctx.tracking, {0.5f, 0.42f});

    float burstBoost = 0.f;
    if (ctx.timeSinceTrigger.has_value()) {
        const float sec = std::chrono::duration<float>(*ctx.timeSinceTrigger).count();
        if (sec >= 0.f && sec < 0.45f) {
            burstBoost = (1.f - sec / 0.45f);
        }
    }

    const float browDown = 0.5f * (detail::getExpressionValue(ctx.tracking, tracking::Expression::BrowDownLeft) +
                                   detail::getExpressionValue(ctx.tracking, tracking::Expression::BrowDownRight));

    AngerVeinParamsCb cb{};
    cb.veinColor[0]  = detail::srgbToLinear(col[0]);
    cb.veinColor[1]  = detail::srgbToLinear(col[1]);
    cb.veinColor[2]  = detail::srgbToLinear(col[2]);
    cb.veinColor[3]  = 1.f;
    cb.anchorPos[0]  = anchor.pos[0];
    cb.anchorPos[1]  = anchor.pos[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.size          = detail::getFloatParam(ctx.params, "size", 0.09f) * anchor.scale;
    cb.pulseSpeed    = detail::getFloatParam(ctx.params, "pulse_speed", 2.8f);
    cb.intensity     = detail::getFloatParam(ctx.params, "intensity", 1.0f);
    cb.headRollRad   = anchor.rollRad;
    cb.burstBoost    = std::max(burstBoost, browDown * 0.65f);
    pass_.draw(ctx, &cb, sizeof(cb), nullptr);
}

void AnimeAngerVeinEffect::release() noexcept { pass_.release(); }

// ---- AnimeHaloEffect -------------------------------------------------------

EffectDescriptor AnimeHaloEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Anime Halo",
        .category        = "Accessories",
        .description     = "Glowing celestial/cyber ring floating above the tracked head.",
        .defaultBlend    = BlendMode::Add,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Face, .index = 0},
        .supportsTrigger = false,
        .parameters      = AnimeHaloEffect().parameters(),
    };
}

std::vector<ParamSpec> AnimeHaloEffect::parameters() const {
    return {
        ParamSpec{.id = "radius", .displayName = "Halo Width", .group = "Transform",
                  .defaultValue = 0.16f, .min = 0.06f, .max = 0.35f, .step = 0.01f},
        ParamSpec{.id = "height_offset", .displayName = "Float Height", .group = "Transform",
                  .defaultValue = 0.24f, .min = 0.08f, .max = 0.45f, .step = 0.01f},
        ParamSpec{.id = "glow_intensity", .displayName = "Glow Intensity", .group = "Appearance",
                  .defaultValue = 1.35f, .min = 0.3f, .max = 2.5f, .step = 0.05f},
        ParamSpec{.id = "halo_color", .displayName = "Halo Color", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{1.0f, 0.88f, 0.38f, 1.0f},
                  .hint = ParamHint::Color},
    };
}

Result<void> AnimeHaloEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kAnimeHaloVs, kAnimeHaloPs, sizeof(HaloParamsCb));
}

Result<void> AnimeHaloEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void AnimeHaloEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void AnimeHaloEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const auto col    = detail::getColorParam(ctx.params, "halo_color", {1.0f, 0.88f, 0.38f, 1.0f});
    const auto anchor = detail::resolveAnchor(ctx.anchor, ctx.tracking, {0.5f, 0.48f});

    HaloParamsCb cb{};
    cb.haloColor[0]  = detail::srgbToLinear(col[0]);
    cb.haloColor[1]  = detail::srgbToLinear(col[1]);
    cb.haloColor[2]  = detail::srgbToLinear(col[2]);
    cb.haloColor[3]  = 1.f;
    cb.anchorPos[0]  = anchor.pos[0];
    cb.anchorPos[1]  = anchor.pos[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.radius        = detail::getFloatParam(ctx.params, "radius", 0.16f) * anchor.scale;
    cb.heightOffset  = detail::getFloatParam(ctx.params, "height_offset", 0.24f) * anchor.scale;
    cb.glowIntensity = detail::getFloatParam(ctx.params, "glow_intensity", 1.35f);
    cb.headRollRad   = anchor.rollRad;
    pass_.draw(ctx, &cb, sizeof(cb), nullptr);
}

void AnimeHaloEffect::release() noexcept { pass_.release(); }

// ---- CatEarsEffect ---------------------------------------------------------

EffectDescriptor CatEarsEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Anime Cat Ears",
        .category        = "Accessories",
        .description     = "Kawaii anime cat ears with smile-reactive wiggle anchored to the head.",
        .defaultBlend    = BlendMode::Normal,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Face, .index = 0},
        .supportsTrigger = false,
        .parameters      = CatEarsEffect().parameters(),
    };
}

std::vector<ParamSpec> CatEarsEffect::parameters() const {
    return {
        ParamSpec{.id = "ear_scale", .displayName = "Ear Size", .group = "Transform",
                  .defaultValue = 0.11f, .min = 0.05f, .max = 0.24f, .step = 0.01f},
        ParamSpec{.id = "outer_color", .displayName = "Fur Color", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{0.14f, 0.13f, 0.20f, 1.0f},
                  .hint = ParamHint::Color},
        ParamSpec{.id = "inner_color", .displayName = "Inner Ear", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{1.0f, 0.52f, 0.72f, 1.0f},
                  .hint = ParamHint::Color},
    };
}

Result<void> CatEarsEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kCatEarsVs, kCatEarsPs, sizeof(CatEarsParamsCb));
}

Result<void> CatEarsEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void CatEarsEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void CatEarsEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const auto outerCol = detail::getColorParam(ctx.params, "outer_color", {0.14f, 0.13f, 0.20f, 1.0f});
    const auto innerCol = detail::getColorParam(ctx.params, "inner_color", {1.0f, 0.52f, 0.72f, 1.0f});
    const auto anchor   = detail::resolveAnchor(ctx.anchor, ctx.tracking, {0.5f, 0.48f});
    const float smile   = 0.5f * (detail::getExpressionValue(ctx.tracking, tracking::Expression::MouthSmileLeft) +
                                  detail::getExpressionValue(ctx.tracking, tracking::Expression::MouthSmileRight));

    CatEarsParamsCb cb{};
    cb.outerColor[0] = detail::srgbToLinear(outerCol[0]);
    cb.outerColor[1] = detail::srgbToLinear(outerCol[1]);
    cb.outerColor[2] = detail::srgbToLinear(outerCol[2]);
    cb.outerColor[3] = 1.f;
    cb.innerColor[0] = detail::srgbToLinear(innerCol[0]);
    cb.innerColor[1] = detail::srgbToLinear(innerCol[1]);
    cb.innerColor[2] = detail::srgbToLinear(innerCol[2]);
    cb.innerColor[3] = 1.f;
    cb.anchorPos[0]  = anchor.pos[0];
    cb.anchorPos[1]  = anchor.pos[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.earScale      = detail::getFloatParam(ctx.params, "ear_scale", 0.11f) * anchor.scale;
    cb.wiggleBoost   = smile;
    cb.headRollRad   = anchor.rollRad;
    pass_.draw(ctx, &cb, sizeof(cb), nullptr);
}

void CatEarsEffect::release() noexcept { pass_.release(); }

// ---- CyberVisorEffect ------------------------------------------------------

EffectDescriptor CyberVisorEffect::descriptor() {
    return EffectDescriptor{
        .typeId          = std::string(kTypeId),
        .displayName     = "Anime Cyber Visor",
        .category        = "Accessories",
        .description     = "Futuristic holographic eye visor with scanline sweep anchored to face.",
        .defaultBlend    = BlendMode::Screen,
        .defaultAnchor   = Anchor{.kind = AnchorKind::Face, .index = 0},
        .supportsTrigger = false,
        .parameters      = CyberVisorEffect().parameters(),
    };
}

std::vector<ParamSpec> CyberVisorEffect::parameters() const {
    return {
        ParamSpec{.id = "visor_width", .displayName = "Visor Width", .group = "Transform",
                  .defaultValue = 0.18f, .min = 0.08f, .max = 0.36f, .step = 0.01f},
        ParamSpec{.id = "glow_intensity", .displayName = "Glow Intensity", .group = "Appearance",
                  .defaultValue = 1.25f, .min = 0.3f, .max = 2.5f, .step = 0.05f},
        ParamSpec{.id = "visor_color", .displayName = "Visor Color", .group = "Appearance",
                  .defaultValue = std::array<float, 4>{0.22f, 0.85f, 1.0f, 1.0f},
                  .hint = ParamHint::Color},
    };
}

Result<void> CyberVisorEffect::prepare(ID3D11Device5& device, Size2D outputSize) {
    return pass_.prepare(device, outputSize, kCyberVisorVs, kCyberVisorPs, sizeof(CyberVisorParamsCb));
}

Result<void> CyberVisorEffect::resize(ID3D11Device5& /*device*/, Size2D outputSize) {
    pass_.outputSize = outputSize;
    return {};
}

void CyberVisorEffect::reset() noexcept { pass_.elapsedSeconds = 0.f; }

void CyberVisorEffect::render(const EffectRenderContext& ctx) {
    const Size2D sz =
        (ctx.targetSize.width > 0 && ctx.targetSize.height > 0) ? ctx.targetSize : pass_.outputSize;
    const auto col    = detail::getColorParam(ctx.params, "visor_color", {0.22f, 0.85f, 1.0f, 1.0f});
    const auto anchor = detail::resolveAnchor(ctx.anchor, ctx.tracking, {0.5f, 0.44f});

    CyberVisorParamsCb cb{};
    cb.visorColor[0] = detail::srgbToLinear(col[0]);
    cb.visorColor[1] = detail::srgbToLinear(col[1]);
    cb.visorColor[2] = detail::srgbToLinear(col[2]);
    cb.visorColor[3] = 1.f;
    cb.anchorPos[0]  = anchor.pos[0];
    cb.anchorPos[1]  = anchor.pos[1];
    cb.targetSize[0] = static_cast<float>(sz.width);
    cb.targetSize[1] = static_cast<float>(sz.height);
    cb.elapsedTime   = stepElapsed(pass_.elapsedSeconds, ctx.deltaTime);
    cb.visorWidth    = detail::getFloatParam(ctx.params, "visor_width", 0.18f) * anchor.scale;
    cb.glowIntensity = detail::getFloatParam(ctx.params, "glow_intensity", 1.25f);
    cb.headRollRad   = anchor.rollRad;
    pass_.draw(ctx, &cb, sizeof(cb), nullptr);
}

void CyberVisorEffect::release() noexcept { pass_.release(); }

}  // namespace danji::vfx
