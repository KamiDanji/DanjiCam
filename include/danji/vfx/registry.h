// Danji Cam — VFX effect registry (FR-11, FR-13). Implemented by Antigravity in src/vfx.
// Contract header: see docs/api/vfx.md.
#pragma once

#include <danji/vfx/effect.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace danji::vfx {

// Registry mapping stable effect typeIds (e.g. "danji.heart_particles") to their
// static EffectDescriptor metadata and EffectFactory constructors.
// Not thread-safe; register built-in effects during startup before read-only use.
class EffectRegistry {
public:
    EffectRegistry() = default;

    // Registers an effect type. Returns InvalidArgument if typeId is empty,
    // factory is null, or typeId is already registered.
    Result<void> registerEffect(EffectDescriptor descriptor, EffectFactory factory);

    [[nodiscard]] bool contains(std::string_view typeId) const noexcept;
    [[nodiscard]] const EffectDescriptor* findDescriptor(std::string_view typeId) const noexcept;
    [[nodiscard]] std::vector<EffectDescriptor> descriptors() const;
    [[nodiscard]] std::unique_ptr<IEffect> create(std::string_view typeId) const;

private:
    struct Entry {
        EffectDescriptor descriptor;
        EffectFactory    factory;
    };
    std::vector<Entry> entries_;
};

// Registers Danji Cam's initial anime-inspired built-in effect collection.
void registerBuiltinEffects(EffectRegistry& registry);

}  // namespace danji::vfx
