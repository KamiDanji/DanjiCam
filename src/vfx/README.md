# src/vfx — VFX Renderer & Shader Requirements

Owner: Antigravity. Contracts: `include/danji/vfx/effect.h`, `registry.h`, `asset_store.h`, `docs/api/vfx.md`.

## Shader & Rendering Requirements

1. **Offline FXC Compilation (ADR-0003)**
   - Direct3D 11.1 (`ID3D11Device5` / `ID3D11DeviceContext3` deferred context), HLSL Shader Model 5.0 (`cs_5_0`, `vs_5_0`, `ps_5_0`).
   - All built-in shaders in `resources/shaders/vfx/*.hlsl` are compiled offline at build time by `fxc.exe` (`/WX`, `/O3` in Release, `/Od /Zi` in Debug) into generated C++ bytecode headers.
   - Shipping builds have **zero** runtime shader compilation cost and **zero** dependency on `d3dcompiler_47.dll` (`DANJI_VFX_HOT_RELOAD=OFF` by default).

2. **Deferred-Context Compose Thread Rules (ADR-0012)**
   - `IEffect::render()` runs exclusively on the **compose thread** recording into `ID3D11DeviceContext3*` (deferred context). The output thread owns the immediate context so stalled effects can never block emergency Clean output.
   - `Map` only `D3D11_USAGE_DYNAMIC` buffers with `D3D11_MAP_WRITE_DISCARD` or `D3D11_MAP_NO_OVERWRITE`. No queries, fences, `Flush()`, CPU readbacks, GPU allocations, or heap allocations anywhere in `render()`.

3. **Thread-Safe Custom Asset Store (`AssetStore` / `AssetSnapshot`, FR-13)**
   - Control/UI thread calls `importImage()`, `remove()`, `reloadAll()`, and `releaseGpuResources()` (caller initializes COM).
   - Compose thread captures an immutable `AssetSnapshot` via `captureSnapshot()` once per frame and passes it as `ctx.assets`. `resolveTexture()` is lock-free, allocation-free, and returns a borrowed SRV (or `nullptr` if missing/unloaded).

4. **Built-in Anime GPU Effect Collection (10 Effects)**

| Effect `typeId` | Shader (`resources/shaders/vfx/`) | Pipeline | `QualityTier` Scaling |
|---|---|---|---|
| `danji.heart_particles` | `heart_particles.hlsl` | CS + instanced SDF quad | 64 / 192 / 512 particles |
| `danji.sakura_petals` | `sakura_petals.hlsl` | CS + instanced notched petal quad | 48 / 128 / 256 petals |
| `danji.starlight_sparkle` | `starlight_sparkles.hlsl` | CS + instanced 4-point star quad | 48 / 128 / 256 sparkles |
| `danji.neon_aura` | `neon_aura.hlsl` | Fullscreen triangle + segmentation matte (`t0`) FBM flames | Resolution-scaled |
| `danji.speedlines` | `speedlines.hlsl` | Fullscreen triangle radial manga lines (`AnchorKind::Face`) | Resolution-scaled |
| `danji.soft_bloom` | `soft_bloom.hlsl` | Fullscreen triangle 9-tap bright-pass HDR bloom (`sceneBelow` `t0`) | Resolution-scaled |
| `danji.custom_sprite` | `custom_sprite.hlsl` | Fullscreen triangle user-imported sprite (`IAssetResolver` `t0`) | Resolution-scaled |
| `danji.anime_blush` | `anime_blush.hlsl` | Fullscreen triangle face-anchored kawaii cheek blush + hatch lines | Resolution-scaled |
| `danji.anime_rain` | `anime_rain.hlsl` | Fullscreen triangle 3-layer parallax diagonal rain streaks | Resolution-scaled |
| `danji.chromatic_glitch` | `chromatic_glitch.hlsl` | Fullscreen triangle RGB channel split + horizontal glitch slices (`sceneBelow` `t0`) | Resolution-scaled |
