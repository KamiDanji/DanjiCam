# Danji Cam — VFX subsystem (FR-11, FR-13, ADR-0003). Owner: Antigravity.
# Embeds resources/shaders/vfx/heart_particles.hlsl into a generated header so
# the canonical .hlsl file is the single source of truth with zero runtime path fragility.

set(HEART_HLSL_PATH "${PROJECT_SOURCE_DIR}/resources/shaders/vfx/heart_particles.hlsl")
set(HEART_HLSL_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated_heart_particles_hlsl.h")

file(READ "${HEART_HLSL_PATH}" HEART_HLSL_CONTENT)
file(WRITE "${HEART_HLSL_HEADER}"
"// Auto-generated from resources/shaders/vfx/heart_particles.hlsl — do not edit.\n"
"#pragma once\n"
"#include <string_view>\n"
"namespace danji::vfx {\n"
"inline constexpr std::string_view kHeartParticlesHlsl = R\"DANJI_HLSL(\n"
"${HEART_HLSL_CONTENT}\n"
")DANJI_HLSL\";\n"
"}  // namespace danji::vfx\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${HEART_HLSL_PATH}")

danji_add_subsystem(vfx
    SOURCES
        shader_compiler.cpp
        heart_particle_effect.cpp
        effect_registry.cpp
    DEPS
        tracking
    LINK
        d3d11
        d3dcompiler)

target_include_directories(danji_vfx PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
