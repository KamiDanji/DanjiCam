// Danji Cam — HLSL shader compilation helper for VFX effects (ADR-0003).
#pragma once

#include <danji/core/types.h>

#include <d3dcommon.h>
#include <wrl/client.h>

#include <string_view>

namespace danji::vfx {

// Compiles an HLSL SM 5.0 shader entry point (e.g. "cs_5_0", "vs_5_0", "ps_5_0")
// from in-memory source. Called only during IEffect::prepare() (never in render()).
[[nodiscard]] Result<Microsoft::WRL::ComPtr<ID3DBlob>> compileHlsl(
    std::string_view source, std::string_view sourceName, std::string_view entryPoint,
    std::string_view target);

}  // namespace danji::vfx
