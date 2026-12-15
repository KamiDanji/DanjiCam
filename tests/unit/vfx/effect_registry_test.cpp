// Unit tests for danji::vfx::EffectRegistry and built-in catalog metadata.
#include <danji/vfx/registry.h>

#include <gtest/gtest.h>

namespace danji::vfx {
namespace {

TEST(EffectRegistryTest, BuiltinEffectsRegisterWithValidMetadata) {
    EffectRegistry registry;
    registerBuiltinEffects(registry);

    const auto all = registry.descriptors();
    ASSERT_GE(all.size(), 5U);
    EXPECT_TRUE(registry.contains("danji.heart_particles"));

    const auto* heart = registry.findDescriptor("danji.heart_particles");
    ASSERT_NE(heart, nullptr);
    EXPECT_EQ(heart->displayName, "Heart Particles");
    EXPECT_EQ(heart->category, "Particles");
    EXPECT_TRUE(heart->supportsTrigger);
    EXPECT_FALSE(heart->parameters.empty());

    auto effect = registry.create("danji.heart_particles");
    ASSERT_NE(effect, nullptr);
    EXPECT_EQ(effect->typeId(), "danji.heart_particles");
    EXPECT_EQ(effect->parameters().size(), heart->parameters.size());
}

TEST(EffectRegistryTest, RejectsInvalidAndDuplicateRegistrations) {
    EffectRegistry registry;

    auto emptyId = registry.registerEffect(EffectDescriptor{}, [] { return nullptr; });
    EXPECT_FALSE(emptyId.has_value());
    EXPECT_EQ(emptyId.error().code, ErrorCode::InvalidArgument);

    EffectDescriptor valid{.typeId = "test.fx", .displayName = "Test"};
    auto nullFactory = registry.registerEffect(valid, EffectFactory{});
    EXPECT_FALSE(nullFactory.has_value());

    registerBuiltinEffects(registry);
    auto dup = registry.registerEffect(
        EffectDescriptor{.typeId = "danji.heart_particles", .displayName = "Dup"},
        [] { return nullptr; });
    EXPECT_FALSE(dup.has_value());
    EXPECT_EQ(dup.error().code, ErrorCode::InvalidArgument);

    EXPECT_EQ(registry.create("danji.nonexistent"), nullptr);
    EXPECT_EQ(registry.findDescriptor("danji.nonexistent"), nullptr);
}

}  // namespace
}  // namespace danji::vfx
