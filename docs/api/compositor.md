# compositor — `include/danji/compositor/compositor.h`

- **Threading.** The compositor lives on the compose thread (ARCHITECTURE §5), never the output thread.
  - `compose`, `captureBackgroundPlate` and `clearBackgroundPlate`: compose thread only. Other threads (UI, control) go through `app::EngineController`, which marshals them to the compose thread.
  - `requestDisappear`, `requestReappear` and `presence`: thread-safe. Requests are latched and applied by the next `compose`.
- `compose(input)` runs at most once per output tick and **never while `OutputSource::Clean` is selected** (bypass, EM-02). It records into the compose thread's deferred context. The Pipeline finishes the command list and publishes it, with the returned frame, to the output thread.
- Pipeline: camera → disappearance fill (matte × plate) → layers bottom to top → Processed RGBA16F at output resolution.
- `PresenceState` is owned here. It is **independent of `OutputSource`** (EM-04): toggling the output never changes presence, and changing presence never changes the output.
- `requestDisappear` / `requestReappear` can be called from any thread (the gesture action path runs on the control thread) and take effect on the next compose.
- The background plate is captured on request. Exposure and white balance should be locked first (capture controls).
- Errors return `Error`. The output thread then applies the fault policy (ARCHITECTURE §7.4). A compositor that stalls simply produces no package, and output continues on the same policy.

## As built (M3.1)
- `createCompositor(device, registry, {outputSize})`. The registry must outlive the compositor.
- **Effects.** One `IEffect` instance per layer id and type. `prepareLayers(stack)` creates and prepares the effects a stack needs; it compiles shaders, so it runs off the compose thread (the Pipeline calls it on the control thread before publishing a snapshot). `compose()` adopts prepared effects when it sees a new snapshot, keeps the instance while a layer's id and type stay the same (particles keep their state across edits), and releases effects of removed layers. A layer whose effect is unknown, failed to prepare or is not prepared yet is skipped.
- **Per frame.** No enabled layer with an effect: `compose()` returns the camera frame itself, with no GPU work. Otherwise the camera frame is copied into the composite; for each enabled layer (bottom to top) the layer target (RGBA16F, cleared to transparent) is rendered by the effect with `sceneBelow` = the composite so far, the tracking result and its matte, then blended onto the composite with the layer's opacity and blend mode (premultiplied: Normal is source-over; Add; Screen; Multiply; Overlay). The composite ping-pongs between a scratch texture and a pooled output frame (6 frames), so nothing is created per frame.
- **Triggers.** `trigger(layerId)` is thread-safe; the next `compose()` increments that layer's `triggerGeneration`, restarts `timeSinceTrigger` and calls the effect's `reset()`.
- `deltaTime` is the time since the previous compose, clamped to 0–100 ms. `frameIndex` counts composes.
- `CompositorInput::context` is the compose thread's deferred context; `assets` is passed to effects (null until the asset store is wired, M5).
- Disappearance and the background plate arrive in M3.4: until then `presence()` is `Visible` and `captureBackgroundPlate` returns `Unsupported`.
- Tests (WARP): blending and opacity against expected pixels, layer order, skipped layers, triggers, instances kept across edits, and every built-in effect composing in one stack.

## The compose thread (Pipeline)
`app::Pipeline` owns the compositor and a deferred context, and runs the "Danji compose" thread: take a tick (`OutputEngine::waitComposeTick`), compose with the newest tracking result and layer snapshot, `FinishCommandList`, publish. A compose error or exception publishes a package without a frame (Clean for that tick). Layer edits (UI or gestures) go through the control thread: `prepareLayers`, then the new snapshot.
