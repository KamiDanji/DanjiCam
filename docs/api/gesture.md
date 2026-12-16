# gesture — `include/danji/gesture/gesture.h`

- `GestureRecognizer::update(result)` takes results in capture order and returns Begin/Hold/End events. It is deterministic, so it can be tested with recorded or synthetic tracking data.
- `GestureMapper` resolves events to `Action`s by gesture, phase, confidence and cooldown. Each mapping has its own cooldown. `setMappings` replaces the mappings and resets every cooldown.
- `Action` is a closed `std::variant`: TriggerEffect, ToggleLayer, SetLayerParam, Disappear, Reappear, SwitchPreset.
- **There is no emergency-output action on purpose** (ADR-0010, Q-05). The emergency toggle is hotkey, UI or tray only.
- Gesture ids use the prefix `builtin.` or `user.`. `GestureDescriptor` (id, display name, description, `supportsHold`) is one catalog entry. The UI gets the catalog through `EngineController::availableGestures()`, which returns `builtinGestures()`.
- `GestureEvent::hand` is the subject's anatomical hand (`docs/api/tracking.md`). Both hands are recognized separately, so a gesture made with both hands gives two Begins. Mappings match either hand.

## Built-in catalog (M2.5)

| Id | Kind | How |
|---|---|---|
| `builtin.open_palm` | static | All five fingers straight and spread, palm or back to the camera, any rotation. |
| `builtin.fist` | static | Four fingers curled; the thumb tucked or out sideways (not up). |
| `builtin.peace` | static | Index and middle straight; ring and little curled. |
| `builtin.thumbs_up` | static | Four fingers curled, thumb straight and pointing up in the image. |
| `builtin.point` | static | Index straight; middle, ring and little curled. |
| `builtin.pinch` | static | Thumb tip on the index tip, index not curled. |
| `builtin.wave` | instant | An open hand moving side to side: three turns, each at least 0.35 palm widths, within 1.5 s. One event per 1.5 s of waving. |
| `builtin.swipe_left` / `builtin.swipe_right` | instant | Any hand moving at least 18% of the frame width within 0.5 s, mostly horizontally and in one direction. Named from the **subject's** side: the camera image is not mirrored, so `swipe_right` moves towards image-left. |

## Timing and robustness
- Rules work on 3D landmarks in units of the frame width (`TrackingResult::sourceSize` corrects y), so they do not depend on the aspect, the hand's size or its rotation (thumbs up excepted, by definition).
- A static gesture **begins** after its score has stayed above 0.6 for 150 ms, then emits **Hold** on every update while its score stays above 0.35 (hysteresis). It **ends** 120 ms after it falls below 0.35, or 300 ms after the hand is lost. A change of pose ends the first gesture before the second begins.
- Instant gestures emit Begin and End in the same update, with confidence 1.
- A palm that jumps more than 2.5 palm widths in one update is treated as another hand (a tracking identity switch), so its motion history restarts and cannot read as a swipe or a wave.
- `Time` is the source capture time of the result that triggered the event.

## In the engine (M2.5)
The pipeline's control thread polls `ITrackingEngine::latest()` every 10 ms while tracking runs, feeds each new result to the recognizer and applies mapped actions:
- `ToggleLayer` and `SetLayerParam` change the engine's layer stack and fire `onLayerStackChanged`. An unknown layer id is logged.
- `TriggerEffect`, `Disappear` and `Reappear` call the same paths as the UI; they take effect with the compositor (M3).
- `SwitchPreset` is logged until presets (M5).
- Begin and End events are logged (`gesture: builtin.fist begin, right hand (0.92)`).
