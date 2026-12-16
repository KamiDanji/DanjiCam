# M3 — Compositor: effects and disappearance on the output (plan, approved 2026-12-16)

Goal: the effects the Studio lists (Antigravity's `src/vfx` library) are drawn on the camera in
real time and appear in the preview and in Discord. Gestures that trigger effects, toggle layers or
make the user disappear take effect on screen. The emergency toggle (Ctrl+Alt+0) still switches to
the untouched camera instantly. This covers FR-11 (layers), FR-12 (disappearance) and the
Processed half of EM-01/02. Design: ARCHITECTURE §5 (threads), §7 (routing, fault policy), §8
(disappearance); ADR-0010, ADR-0012.

**Why effects are not visible today:** the effects exist as a library, but nothing in the engine
runs them. The output engine emits the Clean frame for Processed (`output_engine.cpp`: "no
compositor yet (M3): Processed == Clean"). M3 builds the missing part.

**Split.** Claude: the compose thread, the compositor, the Processed path in the output engine,
disappearance and the pipeline wiring (engine side). Antigravity: the effects themselves (done:
`IEffect` implementations with their own zero-allocation GPU test) and UI for plate capture and
presence (issue). No `IEffect` change is planned.

## Scope
| Step | Module | Content | PR |
|---|---|---|---|
| M3.1 | `src/compositor` | **Compositor.** One `IEffect` per layer id, made through the registry and prepared outside the frame loop (layer added, preset switched). Each frame: the camera frame becomes the base; each enabled layer renders into its own premultiplied target with `sceneBelow` and the tracking result (with the segmentation matte); it is blended into the composite with its opacity and blend mode (Normal, Add, Screen, Multiply) by ping-pong. Everything is recorded into the compose thread's deferred context. Trigger generation and time-since-trigger per layer. No allocation per frame. | 1 |
| M3.2 | `src/output`, `src/app` | **Compose thread and the Processed path.** The compose thread wakes on the output tick, takes the newest Clean frame, tracking result and layer-stack snapshot, records, finishes a command list and publishes {command list, target} (latest wins). The output thread executes the newest package and routes it; it never waits for the compose thread. The fault policy (§7.4): repeat the last Processed frame for up to 2 missed ticks, then Clean (`effective = Clean`, "Processed degraded"), latched after 30. While Clean is selected, the compositor is not called (bypass). | 1–2 |
| M3.3 | `src/app` | **Layers and gestures live.** The layer stack becomes an immutable snapshot handed to the compose thread; UI edits and gesture actions (toggle layer, set a parameter, trigger an effect) are visible on the next frame. `EngineStatus::outputFault` and `gpuFrameMs` (compose GPU time) are reported. | 1 |
| M3.4 | `src/compositor`, `src/app` | **Disappearance (FR-12).** Background plate capture (`captureBackgroundPlate`), the state machine Visible → Disappearing → Disappeared → Reappearing with a short dissolve, and `processed = plate × matte + camera × (1 − matte)` with dilation and feathering, then the layers. It persists across Clean/Processed toggles and camera mode switches, not across restarts (Q-04). The Disappear and Reappear gestures drive it. An issue for Antigravity covers the plate capture button and presence indicator. | 1–2 |
| M3.5 | tests, owner | **Validation.** WARP tests: blending and opacity against expected pixels, layer order, bypass (0 compositor calls while Clean), fault injection (a compositor that stalls or fails still gives Clean at 60 Hz, then latches), disappearance across toggles. Hardware: the steady-state test with tracking, the virtual camera and the built-in effects on: 60 fps, 0 late ticks, no per-frame allocation on either thread. Owner: effects and disappearance in Discord, Ctrl+Alt+0. | 1 |

Not in M3: the effect editor and asset import (FR-13, M5 with Antigravity); the governor's quality
tiers (M6); exposure lock while a plate is active (needs camera control work; noted as a known
limitation if it shows).

## Decisions for the owner
1. **Background plate.** Disappearance needs a picture of the room without you. **(Recommended)**
   A "Capture background" button: you step out of view and click it, with a 3-second countdown.
   Building the plate up automatically from the uncovered background is a later improvement.
2. **Default transition.** **(Recommended)** A 0.5 s dissolve (fade between you and the
   background) for both directions; effects can add their own flourish on top.

## Risks
- **GPU time.** Effects and tracking share the RTX 4070 with the output. The steady-state test
  measures the compose GPU time; heavy effects degrade (fault policy) rather than drop output
  frames.
- **Effect bugs.** An effect that allocates or breaks the deferred-context rules is caught by the
  zero-allocation test and in review; a failing effect is disabled with an error, not a crash.

## Exit criteria
- Built-in effects render on the live Brio in the preview and in Discord, with tracking anchors
  where they use them, at 60 fps with 0 late ticks.
- Gestures toggle and trigger effects visibly; disappearance and reappearance work by gesture and
  persist across Ctrl+Alt+0 toggles.
- Ctrl+Alt+0 shows the clean camera within one frame while effects run; a stalled compositor never
  stops the output.
- Tests as in M3.5; docs updated (`docs/api/compositor.md`, ARCHITECTURE §5/§8 as built).

## Progress
- 2026-12-16: plan approved with both recommendations (a "Capture background" button with a 3 s countdown; a 0.5 s dissolve).
- M3.1–M3.3 in review (PR #66): compositor, compose thread, Processed fault policy, live layers and triggers. Effects compile shaders in `prepare()`, so effects are prepared on the control thread before a layer snapshot reaches the compose thread.
- M3.1–M3.3 merged (PR #66).
- M3.4 in review: background plate, the dissolve state machine and the matte fill; the engine keeps the state across Ctrl+Alt+0 toggles (tested). The Studio already has a plate button and a presence label; the 3 s countdown is an issue for Antigravity.
