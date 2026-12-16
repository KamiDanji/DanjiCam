# src/gesture

Gesture recognizer and gesture-to-action mapping (M2.5). Owner: Claude. Contract: `docs/api/gesture.md`.

| File | Role |
|---|---|
| `hand_pose.{h,cpp}` | Hand features from 21 landmarks in 3D (frame-width units): per-finger extension and curl, thumb direction, pinch. Scores for the six static gestures. |
| `recognizer.cpp` | `GestureRecognizer` (static gestures with hold, hysteresis and release times; wave and swipes on the palm's motion), `builtinGestures()` and `GestureMapper`. |

CPU only and deterministic. Tests: `tests/unit/gesture` (a synthetic 3D hand) and
`tests/hardware/tracking/tracking_engine_test.cpp` (real hands through the engine).
