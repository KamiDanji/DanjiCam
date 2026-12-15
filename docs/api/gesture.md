# gesture — `include/danji/gesture/gesture.h`

- `GestureRecognizer::update(result)` takes results in capture order and returns Begin/Hold/End events. It is deterministic, so it can be tested with recorded tracking JSON.
- `GestureMapper` resolves events to `Action`s by confidence, phase and cooldown.
- `Action` is a closed `std::variant`: TriggerEffect, ToggleLayer, SetLayerParam, Disappear, Reappear, SwitchPreset.
- **There is no emergency-output action on purpose** (ADR-0010, Q-05). The emergency toggle is hotkey, UI or tray only.
- Gesture ids use the prefix `builtin.` or `user.`. The built-in catalog is defined in M5.
- `GestureDescriptor` (id, display name, description, `supportsHold`) is one catalog entry. The UI gets the catalog through `EngineController::availableGestures()`.
