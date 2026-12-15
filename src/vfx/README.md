# src/vfx — VFX Renderer & Shader Requirements

Owner: Antigravity. Contract: `include/danji/vfx/effect.h`, `include/danji/vfx/registry.h`, `docs/api/vfx.md`.

## Shader & Rendering Requirements

1. **Graphics API & Shader Model (ADR-0003)**
   - Direct3D 11.1 (`ID3D11Device5` / `ID3D11DeviceContext4`), HLSL Shader Model 5.0 (`cs_5_0`, `vs_5_0`, `ps_5_0`).
   - Shaders live in `resources/shaders/vfx/*.hlsl` and are compiled during `IEffect::prepare()` via `compileHlsl()` (`d3dcompiler.lib`). Never compile shaders or create GPU objects inside `IEffect::render()`.

2. **Working Format & Blending**
   - Every effect renders into `ctx.target` (`DXGI_FORMAT_R16G16B16A16_FLOAT`, linear color space, **premultiplied alpha**).
   - HDR values > 1.0 are supported for anime glow/bloom headroom.
   - The compositor clears `ctx.target` to `(0, 0, 0, 0)` before calling `IEffect::render(ctx)` and blends the result onto `sceneBelow` using the layer's `opacity` and `BlendMode`.

3. **Zero-Allocation / Zero-Readback Steady State**
   - `render()` must never perform CPU/GPU readbacks (`Map` on staging resources) or create D3D11 resources.
   - Constant buffers use `D3D11_USAGE_DYNAMIC` with `D3D11_MAP_WRITE_DISCARD`.
   - Parameter lookups use `ParamMap` (`std::less<>`) with `std::string_view` keys (zero heap allocations).

4. **GPU Particle Budget (`danji.heart_particles`)**
   - `resources/shaders/vfx/heart_particles.hlsl`: Compute shader (`CSMain`, 64 threads/group) + instanced SDF quad (`VSMain` / `PSMain`, 6 vertices per instance, zero vertex buffer).
   - Structured buffer: 512 × 48 B = 24 KB VRAM (`D3D11_USAGE_DEFAULT`, `UAV` + `SRV`).
   - Adaptive `QualityTier` caps: `Low` = 64, `Medium` = 192, `High` = 512 active particles.
   - Supports `AnchorKind` (`Screen`, `Face`, `LeftHand`, `RightHand`, `BodyJoint`, `Silhouette`) and one-shot bursts via `ctx.triggerGeneration`.
