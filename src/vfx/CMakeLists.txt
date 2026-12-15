# Danji Cam — VFX subsystem (FR-11, FR-13, ADR-0003). Owner: Antigravity.
# Embeds canonical HLSL files from resources/shaders/vfx/ into generated headers
# so each .hlsl file is the single source of truth with zero runtime path fragility.

function(danji_embed_hlsl var_name hlsl_filename out_header)
    set(src_path "${PROJECT_SOURCE_DIR}/resources/shaders/vfx/${hlsl_filename}")
    set(dst_path "${CMAKE_CURRENT_BINARY_DIR}/${out_header}")
    file(READ "${src_path}" hlsl_content)
    file(WRITE "${dst_path}"
"// Auto-generated from resources/shaders/vfx/${hlsl_filename} — do not edit.\n"
"#pragma once\n"
"#include <string_view>\n"
"namespace danji::vfx {\n"
"inline constexpr std::string_view ${var_name} = R\"DANJI_HLSL(\n"
"${hlsl_content}\n"
")DANJI_HLSL\";\n"
"}  // namespace danji::vfx\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src_path}")
endfunction()

danji_embed_hlsl(kHeartParticlesHlsl    heart_particles.hlsl    generated_heart_particles_hlsl.h)
danji_embed_hlsl(kSakuraPetalsHlsl      sakura_petals.hlsl      generated_sakura_petals_hlsl.h)
danji_embed_hlsl(kStarlightSparklesHlsl starlight_sparkles.hlsl generated_starlight_sparkles_hlsl.h)
danji_embed_hlsl(kNeonAuraHlsl          neon_aura.hlsl          generated_neon_aura_hlsl.h)
danji_embed_hlsl(kSpeedlinesHlsl        speedlines.hlsl         generated_speedlines_hlsl.h)
danji_embed_hlsl(kSoftBloomHlsl         soft_bloom.hlsl         generated_soft_bloom_hlsl.h)
danji_embed_hlsl(kCustomSpriteHlsl      custom_sprite.hlsl      generated_custom_sprite_hlsl.h)

danji_add_subsystem(vfx
    SOURCES
        shader_compiler.cpp
        asset_store.cpp
        heart_particle_effect.cpp
        sakura_petal_effect.cpp
        starlight_sparkle_effect.cpp
        fullscreen_anime_effects.cpp
        effect_registry.cpp
    DEPS
        tracking
    LINK
        d3d11
        d3dcompiler
        windowscodecs
        ole32)

target_include_directories(danji_vfx PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
