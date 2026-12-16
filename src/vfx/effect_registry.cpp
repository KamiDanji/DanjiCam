// Danji Cam — VFX effect registry implementation (FR-11, FR-13).
#include <danji/vfx/registry.h>

#include "fullscreen_anime_effects.h"
#include "heart_particle_effect.h"
#include "sakura_petal_effect.h"
#include "starlight_sparkle_effect.h"

#include <algorithm>

namespace danji::vfx {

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
    (void)registry.registerEffect(HeartParticleEffect::descriptor(),
                                  [] { return std::make_unique<HeartParticleEffect>(); });
    (void)registry.registerEffect(SakuraPetalEffect::descriptor(),
                                  [] { return std::make_unique<SakuraPetalEffect>(); });
    (void)registry.registerEffect(NeonAuraEffect::descriptor(),
                                  [] { return std::make_unique<NeonAuraEffect>(); });
    (void)registry.registerEffect(StarlightSparkleEffect::descriptor(),
                                  [] { return std::make_unique<StarlightSparkleEffect>(); });
    (void)registry.registerEffect(SpeedlinesEffect::descriptor(),
                                  [] { return std::make_unique<SpeedlinesEffect>(); });
    (void)registry.registerEffect(SoftBloomEffect::descriptor(),
                                  [] { return std::make_unique<SoftBloomEffect>(); });
    (void)registry.registerEffect(CustomSpriteEffect::descriptor(),
                                  [] { return std::make_unique<CustomSpriteEffect>(); });
    (void)registry.registerEffect(AnimeBlushEffect::descriptor(),
                                  [] { return std::make_unique<AnimeBlushEffect>(); });
    (void)registry.registerEffect(AnimeRainEffect::descriptor(),
                                  [] { return std::make_unique<AnimeRainEffect>(); });
    (void)registry.registerEffect(ChromaticGlitchEffect::descriptor(),
                                  [] { return std::make_unique<ChromaticGlitchEffect>(); });
    (void)registry.registerEffect(MagicCircleEffect::descriptor(),
                                  [] { return std::make_unique<MagicCircleEffect>(); });
    (void)registry.registerEffect(AnimeSweatdropEffect::descriptor(),
                                  [] { return std::make_unique<AnimeSweatdropEffect>(); });
    (void)registry.registerEffect(AnimeAngerVeinEffect::descriptor(),
                                  [] { return std::make_unique<AnimeAngerVeinEffect>(); });
    (void)registry.registerEffect(AnimeHaloEffect::descriptor(),
                                  [] { return std::make_unique<AnimeHaloEffect>(); });
    (void)registry.registerEffect(CatEarsEffect::descriptor(),
                                  [] { return std::make_unique<CatEarsEffect>(); });
    (void)registry.registerEffect(CyberVisorEffect::descriptor(),
                                  [] { return std::make_unique<CyberVisorEffect>(); });
}

}  // namespace danji::vfx
