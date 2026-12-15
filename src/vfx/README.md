# src/vfx — VFX Renderer & Shader Requirements

Owner: Antigravity. Contract: `include/danji/vfx/effect.h`, `include/danji/vfx/registry.h`, `docs/api/vfx.md`.

## Shader & Rendering Requirements

1. **Graphics API & Shader Model (ADR-0003)**
   - Direct3D 11.1 (`ID3D11Device5` / `ID3D11DeviceContext4`), HLSL Shader Model 5.0 (`cs_5_0`, `vs_5_0`, `ps_5_0`).
   - Shaders live in `resources/shaders/vfx/*.hlsl`, embedded at configure time and compiled during `IEffect::prepare()` via `compileHlsl()` (`d3dcompiler.lib`). Never compile shaders or create GPU objects inside `IEffect::render()`.

2. **Working Format & Blending**
   - Every effect renders into `ctx.target` (`DXGI_FORMAT_R16G16B16A16_FLOAT`, linear color space, **premultiplied alpha**).
   - HDR values > 1.0 are supported for anime glow/bloom headroom.
   - The compositor clears `ctx.target` to `(0, 0, 0, 0)` before calling `IEffect::render(ctx)` and blends the result onto `sceneBelow` using the layer's `opacity` and `BlendMode`.

3. **Zero-Allocation / Zero-Readback Steady State**
   - `render()` must never perform CPU/GPU readbacks or create D3D11 resources.
   - Constant buffers use `D3D11_USAGE_DYNAMIC` with `D3D11_MAP_WRITE_DISCARD`.
   - Parameter lookups use `ParamMap` (`std::less<>`) with `std::string_view` keys.

4. **Built-in Anime GPU Effect Collection (6 Effects)**

| Effect `typeId` | Shader (`resources/shaders/vfx/`) | Pipeline | `QualityTier` Scaling |
|---|---|---|---|
| `danji.heart_particles` | `heart_particles.hlsl` | CS + instanced SDF quad | 64 / 192 / 512 particles |
| `danji.sakura_petals` | `sakura_petals.hlsl` | CS + instanced notched petal quad | 48 / 128 / 256 petals |
| `danji.starlight_sparkle` | `starlight_sparkles.hlsl` | CS + instanced 4-point star quad | 48 / 128 / 256 sparkles |
| `danji.neon_aura` | `neon_aura.hlsl` | Fullscreen triangle + segmentation matte (`t0`) FBM flames | Resolution-scaled |
| `danji.speedlines` | `speedlines.hlsl` | Fullscreen triangle radial manga lines (`AnchorKind::Face`) | Resolution-scaled |
| `danji.soft_bloom` | `soft_bloom.hlsl` | Fullscreen triangle 9-tap bright-pass HDR bloom (`sceneBelow` `t0`) | Resolution-scaled |
