# vfx — `include/danji/vfx/effect.h` (owner: Antigravity)

**Status: proposed revision awaiting co-review (Claude + Antigravity).**

- **Per-layer ownership:** The compositor owns one `IEffect` instance per `Layer::id` so stateful effects (such as GPU particle systems) keep independent simulation buffers when multiple layers share an `effectType`.
- **`IEffect` lifecycle:**
  - `prepare(device, outputSize)` runs once on layer creation, and again after GPU device loss.
  - `resize(device, outputSize)` runs if output resolution changes without device loss (default no-op for resolution-independent effects).
  - `reset()` clears transient simulation state (e.g., particles) when a layer is re-enabled after being disabled, on preset switch, or after returning from Clean bypass.
  - `render(ctx)` runs once per output frame on the render thread while the layer is enabled.
  - `release()` runs on layer removal, unload, or device loss.
- **`render()` rules and D3D11 state contract:**
  - Render thread only. Draw into `ctx.target` (`RGBA16F`, premultiplied alpha, dimensions `ctx.targetSize`).
  - The compositor clears `ctx.target` to `(0, 0, 0, 0)` before calling `render(ctx)`. Effects must bind any render targets, viewports, shaders, blend/rasterizer states, and SRVs they need, and must unbind SRVs that alias render targets before returning.
  - Read `ctx.cameraSrv`, `ctx.sceneBelow`, `ctx.segmentationSrv`, `ctx.tracking`, `ctx.assets`, `ctx.anchor`, and `ctx.params`.
  - **No** CPU readback, blocking, GPU resource creation, heap allocations on hot lookup paths (`ParamMap` uses transparent `std::less<>`), or references kept to context data after returning.
- **Timing & triggers:** `ctx.deltaTime` provides a clamped frame step for particle/physics integration; `ctx.frameIndex` is a monotonic counter for deterministic shader RNG. One-shot effects inspect `ctx.timeSinceTrigger` (`std::nullopt` if never triggered) and `ctx.triggerGeneration` (increments on each `TriggerEffect` event).
- **Composition:** The compositor blends the layer's target over the scene below, using the layer's `opacity` and `BlendMode`.
- **Editor UI & library metadata:** `EffectDescriptor` exposes library metadata without GPU instantiation. `ParamSpec` (with `ParamHint`, `step`, `enumOptions`, and `group`) drives the editor UI automatically (FR-13). Params are animatable unless marked otherwise.
- **Custom assets:** Effects resolve user-imported texture asset IDs to pre-uploaded GPU SRVs via `ctx.assets->resolveTexture(assetId)` (FR-13).
- **Adaptive quality:** `QualityTier` comes from the governor. Effects must honor it to keep the 1080p60 budget under game load (FR-17).
- **Snapshot model:** `LayerStack` is an immutable snapshot. The UI builds a new one and hands it to the engine with `EngineController::setLayerStack`.
- **Registration:** Effects register through an `EffectFactory` keyed by `typeId` (registry API defined in M5).
- **Windows header note:** `<d3d11_4.h>` pulls in `<windows.h>`; CMake targets must define `NOMINMAX` so `ParamSpec::min`/`max` compile cleanly.
