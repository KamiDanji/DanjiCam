// Danji Cam — VFX effect registry implementation (FR-11, FR-13).
#include <danji/vfx/registry.h>

#include "heart_particle_effect.h"

#include <algorithm>
#include <array>

namespace danji::vfx {
namespace {

// Placeholder no-op GPU effect for catalog entries whose dedicated HLSL shaders
// arrive in M5, allowing the Studio UI and Layer Stack to exercise all categories.
class StubCatalogEffect final : public IEffect {
public:
    explicit StubCatalogEffect(EffectDescriptor desc) : desc_(std::move(desc)) {}

    [[nodiscard]] std::string_view typeId() const noexcept override { return desc_.typeId; }
    [[nodiscard]] std::vector<ParamSpec> parameters() const override { return desc_.parameters; }

    Result<void> prepare(ID3D11Device5& /*device*/, Size2D /*outputSize*/) override { return {}; }
    void         render(const EffectRenderContext& /*ctx*/) override {}
    void         release() noexcept override {}

private:
    EffectDescriptor desc_;
};

void registerCatalogPreview(EffectRegistry& registry, EffectDescriptor desc) {
    auto copy = desc;
    (void)registry.registerEffect(std::move(desc), [copy = std::move(copy)]() {
        return std::make_unique<StubCatalogEffect>(copy);
    });
}

}  // namespace

Result<void> EffectRegistry::registerEffect(EffectDescriptor descriptor, EffectFactory factory) {
    if (descriptor.typeId.empty()) {
        return makeError(ErrorCode::InvalidArgument, "EffectDescriptor::typeId must not be empty");
    }
    if (!factory) {
        return makeError(ErrorCode::InvalidArgument, "EffectFactory must not be null");
    }
    if (contains(descriptor.typeId)) {
        return makeError(ErrorCode::InvalidArgument,
                         "Effect type already registered: " + descriptor.typeId);
    }

    entries_.push_back(Entry{std::move(descriptor), std::move(factory)});
    return {};
}

bool EffectRegistry::contains(std::string_view typeId) const noexcept {
    return findDescriptor(typeId) != nullptr;
}

const EffectDescriptor* EffectRegistry::findDescriptor(std::string_view typeId) const noexcept {
    const auto it = std::ranges::find_if(
        entries_, [typeId](const Entry& e) { return e.descriptor.typeId == typeId; });
    return it == entries_.end() ? nullptr : &it->descriptor;
}

std::vector<EffectDescriptor> EffectRegistry::descriptors() const {
    std::vector<EffectDescriptor> out;
    out.reserve(entries_.size());
    for (const auto& entry : entries_) {
        out.push_back(entry.descriptor);
    }
    return out;
}

std::unique_ptr<IEffect> EffectRegistry::create(std::string_view typeId) const {
    const auto it = std::ranges::find_if(
        entries_, [typeId](const Entry& e) { return e.descriptor.typeId == typeId; });
    return it == entries_.end() ? nullptr : it->factory();
}

void registerBuiltinEffects(EffectRegistry& registry) {
    // 1. Flagship GPU D3D11/HLSL Heart Particle Effect.
    (void)registry.registerEffect(HeartParticleEffect::descriptor(),
                                  [] { return std::make_unique<HeartParticleEffect>(); });

    // 2. Initial anime-inspired catalog descriptors for Effect Library & Editor UI.
    registerCatalogPreview(
        registry,
        EffectDescriptor{
            .typeId          = "danji.sakura_petals",
            .displayName     = "Sakura Petals",
            .category        = "Particles",
            .description     = "Drifting cherry blossom petals with wind turbulence and depth parallax.",
            .defaultBlend    = BlendMode::Normal,
            .defaultAnchor   = Anchor{.kind = AnchorKind::Screen, .index = 0},
            .supportsTrigger = true,
            .parameters      = {
                ParamSpec{.id = "emission_rate", .displayName = "Petal Density", .group = "Emission",
                          .defaultValue = 22.f, .min = 0.f, .max = 120.f, .step = 1.f},
                ParamSpec{.id = "wind_strength", .displayName = "Wind Drift", .group = "Motion",
                          .defaultValue = 0.35f, .min = -1.f, .max = 1.f, .step = 0.05f},
                ParamSpec{.id = "tint_color", .displayName = "Petal Tint", .group = "Appearance",
                          .defaultValue = std::array<float, 4>{1.0f, 0.72f, 0.84f, 1.0f},
                          .hint = ParamHint::Color},
            },
        });

    registerCatalogPreview(
        registry,
        EffectDescriptor{
            .typeId          = "danji.neon_aura",
            .displayName     = "Anime Power Aura",
            .category        = "Aura",
            .description     = "Silhouette-anchored energy flame aura with HDR rim glow.",
            .defaultBlend    = BlendMode::Add,
            .defaultAnchor   = Anchor{.kind = AnchorKind::Silhouette, .index = 0},
            .supportsTrigger = false,
            .parameters      = {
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
            },
        });

    registerCatalogPreview(
        registry,
        EffectDescriptor{
            .typeId          = "danji.starlight_sparkle",
            .displayName     = "Starlight Sparkles",
            .category        = "Particles",
            .description     = "Four-point anime twinkle stars anchored to face or hands.",
            .defaultBlend    = BlendMode::Add,
            .defaultAnchor   = Anchor{.kind = AnchorKind::RightHand, .index = 8},
            .supportsTrigger = true,
            .parameters      = {
                ParamSpec{.id = "sparkle_count", .displayName = "Sparkle Count", .group = "Emission",
                          .defaultValue = std::int32_t{40}, .hint = ParamHint::Integer,
                          .min = 8.f, .max = 200.f, .step = 4.f},
                ParamSpec{.id = "twinkle_speed", .displayName = "Twinkle Speed", .group = "Motion",
                          .defaultValue = 1.4f, .min = 0.2f, .max = 4.f, .step = 0.1f},
                ParamSpec{.id = "star_color", .displayName = "Star Color", .group = "Appearance",
                          .defaultValue = std::array<float, 4>{1.0f, 0.92f, 0.55f, 1.0f},
                          .hint = ParamHint::Color},
            },
        });

    registerCatalogPreview(
        registry,
        EffectDescriptor{
            .typeId          = "danji.speedlines",
            .displayName     = "Anime Speedlines",
            .category        = "Anime",
            .description     = "Radial manga action lines focusing attention on the tracked face.",
            .defaultBlend    = BlendMode::Screen,
            .defaultAnchor   = Anchor{.kind = AnchorKind::Face, .index = 0},
            .supportsTrigger = true,
            .parameters      = {
                ParamSpec{.id = "line_density", .displayName = "Line Density", .group = "Appearance",
                          .defaultValue = 0.65f, .min = 0.1f, .max = 1.f, .step = 0.05f},
                ParamSpec{.id = "inner_radius", .displayName = "Focus Radius", .group = "Appearance",
                          .defaultValue = 0.48f, .min = 0.15f, .max = 0.85f, .step = 0.02f},
                ParamSpec{.id = "inverted", .displayName = "Dark Manga Ink", .group = "Appearance",
                          .defaultValue = false},
            },
        });

    registerCatalogPreview(
        registry,
        EffectDescriptor{
            .typeId          = "danji.soft_bloom",
            .displayName     = "Cinematic Bloom",
            .category        = "Lighting",
            .description     = "Dreamy anime highlight bloom with adjustable threshold and warmth.",
            .defaultBlend    = BlendMode::Screen,
            .defaultAnchor   = Anchor{.kind = AnchorKind::Screen, .index = 0},
            .supportsTrigger = false,
            .parameters      = {
                ParamSpec{.id = "threshold", .displayName = "Threshold", .group = "Lighting",
                          .defaultValue = 0.72f, .min = 0.1f, .max = 1.5f, .step = 0.02f},
                ParamSpec{.id = "strength", .displayName = "Strength", .group = "Lighting",
                          .defaultValue = 0.55f, .min = 0.f, .max = 2.f, .step = 0.05f},
            },
        });
}

}  // namespace danji::vfx
