# vfx — `include/danji/vfx/effect.h` (owner: Antigravity)

**Status: draft for Antigravity review.** Changes are welcome via pull request plus an ADR.

- `IEffect` lifecycle: `prepare(device)` once, and again after device loss. Then `render(ctx)` once per output frame while the layer is enabled. `release()` runs on unload or device loss.
- `render()` rules: compose thread only. `ctx.context` is a **deferred** context, so `Map` works only on dynamic resources with `WRITE_DISCARD`/`NO_OVERWRITE`, and queries, fences and `Flush` are unavailable. Draw into `ctx.target` (RGBA16F, premultiplied alpha). Read `ctx.sceneBelow`, `ctx.camera` and `ctx.tracking`. **No** CPU readback, blocking, resource creation, or references kept to context data after returning.
- The compositor blends the layer's target over the scene below, using the layer's `opacity` and `BlendMode`.
- `ParamSpec` drives the editor UI automatically (FR-13). Params are animatable unless marked otherwise.
- `QualityTier` comes from the governor. Effects must honor it to keep the 1080p60 budget under game load (FR-17).
- `LayerStack` is an immutable snapshot. The UI builds a new one and hands it to the engine with `EngineController::setLayerStack`.
- Effects register through an `EffectFactory` keyed by `typeId` (registry API defined in M5).
