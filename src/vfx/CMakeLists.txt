# Danji Cam — VFX subsystem (FR-11, FR-13, ADR-0003). Owner: Antigravity.
# Compiles all built-in HLSL SM 5.0 shaders offline at build time using fxc.exe
# into C++ bytecode headers (zero runtime d3dcompiler_47.dll dependency).

option(DANJI_VFX_HOT_RELOAD
    "Enable runtime HLSL hot-reload via D3DCompile (dev only, ADR-0003)" OFF)

find_program(DANJI_FXC NAMES fxc REQUIRED)

set(VFX_SHADER_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${VFX_SHADER_GEN_DIR}")

set(VFX_GENERATED_SHADER_HEADERS "")

function(danji_compile_hlsl hlsl_filename entry profile var_name out_header)
    set(src_path "${PROJECT_SOURCE_DIR}/resources/shaders/vfx/${hlsl_filename}")
    set(dst_path "${VFX_SHADER_GEN_DIR}/${out_header}")

    add_custom_command(
        OUTPUT "${dst_path}"
        COMMAND "${DANJI_FXC}"
            /nologo /WX
            /T "${profile}"
            /E "${entry}"
            /Vn "${var_name}"
            /Fh "${dst_path}"
            "$<IF:$<CONFIG:Debug>,/Od;/Zi,/O3>"
            "${src_path}"
        DEPENDS "${src_path}"
        COMMENT "FXC ${hlsl_filename} (${entry} / ${profile})"
        COMMAND_EXPAND_LISTS
        VERBATIM)

    set(VFX_GENERATED_SHADER_HEADERS ${VFX_GENERATED_SHADER_HEADERS} "${dst_path}" PARENT_SCOPE)
endfunction()

# Particle compute + instanced shaders
danji_compile_hlsl(heart_particles.hlsl    CSMain cs_5_0 kHeartParticlesCs    heart_particles_cs.h)
danji_compile_hlsl(heart_particles.hlsl    VSMain vs_5_0 kHeartParticlesVs    heart_particles_vs.h)
danji_compile_hlsl(heart_particles.hlsl    PSMain ps_5_0 kHeartParticlesPs    heart_particles_ps.h)

danji_compile_hlsl(sakura_petals.hlsl      CSMain cs_5_0 kSakuraPetalsCs      sakura_petals_cs.h)
danji_compile_hlsl(sakura_petals.hlsl      VSMain vs_5_0 kSakuraPetalsVs      sakura_petals_vs.h)
danji_compile_hlsl(sakura_petals.hlsl      PSMain ps_5_0 kSakuraPetalsPs      sakura_petals_ps.h)

danji_compile_hlsl(starlight_sparkles.hlsl CSMain cs_5_0 kStarlightSparklesCs starlight_sparkles_cs.h)
danji_compile_hlsl(starlight_sparkles.hlsl VSMain vs_5_0 kStarlightSparklesVs starlight_sparkles_vs.h)
danji_compile_hlsl(starlight_sparkles.hlsl PSMain ps_5_0 kStarlightSparklesPs starlight_sparkles_ps.h)

# Fullscreen pass shaders
danji_compile_hlsl(neon_aura.hlsl          VSMain vs_5_0 kNeonAuraVs          neon_aura_vs.h)
danji_compile_hlsl(neon_aura.hlsl          PSMain ps_5_0 kNeonAuraPs          neon_aura_ps.h)

danji_compile_hlsl(speedlines.hlsl         VSMain vs_5_0 kSpeedlinesVs        speedlines_vs.h)
danji_compile_hlsl(speedlines.hlsl         PSMain ps_5_0 kSpeedlinesPs        speedlines_ps.h)

danji_compile_hlsl(soft_bloom.hlsl         VSMain vs_5_0 kSoftBloomVs         soft_bloom_vs.h)
danji_compile_hlsl(soft_bloom.hlsl         PSMain ps_5_0 kSoftBloomPs         soft_bloom_ps.h)

danji_compile_hlsl(custom_sprite.hlsl      VSMain vs_5_0 kCustomSpriteVs      custom_sprite_vs.h)
danji_compile_hlsl(custom_sprite.hlsl      PSMain ps_5_0 kCustomSpritePs      custom_sprite_ps.h)

danji_compile_hlsl(anime_blush.hlsl        VSMain vs_5_0 kAnimeBlushVs        anime_blush_vs.h)
danji_compile_hlsl(anime_blush.hlsl        PSMain ps_5_0 kAnimeBlushPs        anime_blush_ps.h)

danji_compile_hlsl(anime_rain.hlsl         VSMain vs_5_0 kAnimeRainVs         anime_rain_vs.h)
danji_compile_hlsl(anime_rain.hlsl         PSMain ps_5_0 kAnimeRainPs         anime_rain_ps.h)

danji_compile_hlsl(chromatic_glitch.hlsl   VSMain vs_5_0 kChromaticGlitchVs   chromatic_glitch_vs.h)
danji_compile_hlsl(chromatic_glitch.hlsl   PSMain ps_5_0 kChromaticGlitchPs   chromatic_glitch_ps.h)

danji_compile_hlsl(magic_circle.hlsl       VSMain vs_5_0 kMagicCircleVs       magic_circle_vs.h)
danji_compile_hlsl(magic_circle.hlsl       PSMain ps_5_0 kMagicCirclePs       magic_circle_ps.h)

danji_compile_hlsl(anime_sweatdrop.hlsl    VSMain vs_5_0 kAnimeSweatdropVs    anime_sweatdrop_vs.h)
danji_compile_hlsl(anime_sweatdrop.hlsl    PSMain ps_5_0 kAnimeSweatdropPs    anime_sweatdrop_ps.h)

danji_compile_hlsl(anime_anger_vein.hlsl   VSMain vs_5_0 kAnimeAngerVeinVs    anime_anger_vein_vs.h)
danji_compile_hlsl(anime_anger_vein.hlsl   PSMain ps_5_0 kAnimeAngerVeinPs    anime_anger_vein_ps.h)

danji_compile_hlsl(anime_halo.hlsl         VSMain vs_5_0 kAnimeHaloVs         anime_halo_vs.h)
danji_compile_hlsl(anime_halo.hlsl         PSMain ps_5_0 kAnimeHaloPs         anime_halo_ps.h)

danji_compile_hlsl(cat_ears.hlsl           VSMain vs_5_0 kCatEarsVs           cat_ears_vs.h)
danji_compile_hlsl(cat_ears.hlsl           PSMain ps_5_0 kCatEarsPs           cat_ears_ps.h)

danji_compile_hlsl(cyber_visor.hlsl        VSMain vs_5_0 kCyberVisorVs        cyber_visor_vs.h)
danji_compile_hlsl(cyber_visor.hlsl        PSMain ps_5_0 kCyberVisorPs        cyber_visor_ps.h)

set(VFX_SOURCES
    ${VFX_GENERATED_SHADER_HEADERS}
    asset_store.cpp
    heart_particle_effect.cpp
    sakura_petal_effect.cpp
    starlight_sparkle_effect.cpp
    fullscreen_anime_effects.cpp
    effect_registry.cpp)

set(VFX_LINK_LIBS
    d3d11
    windowscodecs
    ole32)

if(DANJI_VFX_HOT_RELOAD)
    list(APPEND VFX_SOURCES shader_compiler.cpp)
    list(APPEND VFX_LINK_LIBS d3dcompiler)
endif()

danji_add_subsystem(vfx
    SOURCES ${VFX_SOURCES}
    DEPS    tracking
    LINK    ${VFX_LINK_LIBS})

target_include_directories(danji_vfx PRIVATE "${VFX_SHADER_GEN_DIR}")
if(DANJI_VFX_HOT_RELOAD)
    target_compile_definitions(danji_vfx PRIVATE DANJI_VFX_HOT_RELOAD=1)
endif()
