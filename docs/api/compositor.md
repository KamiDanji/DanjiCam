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
- See "Disappearance (M3.4)" below.
- Tests (WARP): blending and opacity against expected pixels, layer order, skipped layers, triggers, instances kept across edits, and every built-in effect composing in one stack.

## The compose thread (Pipeline)
`app::Pipeline` owns the compositor and a deferred context, and runs the "Danji compose" thread: take a tick (`OutputEngine::waitComposeTick`), compose with the newest tracking result and layer snapshot, `FinishCommandList`, publish. A compose error or exception publishes a package without a frame (Clean for that tick). Layer edits (UI or gestures) go through the control thread: `prepareLayers`, then the new snapshot.

## Disappearance (M3.4)
- **Plate.** `captureBackgroundPlate()` and `clearBackgroundPlate()` are thread-safe latches; the next `compose()` copies its camera frame into the plate (an output-sized RGBA16F texture made at creation) or drops it. `hasBackgroundPlate()` is thread-safe. The plate is kept across Clean/Processed toggles and camera mode switches, not across restarts (Q-04).
- **State machine.** `requestDisappear()` needs a plate: without one it is dropped at once (logged), so a plate captured later does not replay an old request. A progress value moves toward its target (1 = gone) at 1 / `CompositorOptions::transition` per second (default 0.5 s, the owner's choice): `Visible → Disappearing → Disappeared`, and `Reappearing → Visible` after `requestReappear()`. A request mid-transition reverses it from where it is. `Disappeared` lasts until a reappear request or `clearBackgroundPlate()` (which brings the user back at once). While Clean is selected `compose()` is not called, so the state and the dissolve pause.
- **Rendering.** With progress > 0 the composite's base is `lerp(camera, plate, fill × progress)`, where fill is the tracking matte dilated (largest value on two rings of 3 and 1.5 matte texels) and feathered (`smoothstep(0.1, 0.6)`); without a matte (tracking off) fill is 1, so the whole frame dissolves to the plate. Layers are drawn on top, so effects show over the empty room.
- **Known limits.** The camera's exposure and white balance are not locked while a plate is active (needs capture controls), so the fill can show if the lighting changes; capture the plate again. The matte trails fast movement by one tracking result (about 30 ms); the dilation covers most of it.
