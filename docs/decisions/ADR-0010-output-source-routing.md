# ADR-0010: Clean/Processed selection in the OutputRouter
- Status: Accepted (2026-12-15)
- Date: 2026-12-15
- Requirements: FR-20, EM-01, EM-02, EM-03, EM-04

## Decision
- `output::OutputRouter` is the last stage before format conversion and sinks. It holds `std::atomic<OutputSource>` (Processed | Clean).
- The Clean path uses only `gpu::ColorConverter` and does not depend on tracking, gesture, VFX or the compositor.
- While Clean is selected, the compose thread does not call `Compositor::compose` (bypass). Capture, tracking and gesture keep running.
- The router and the Clean path run on the output thread, which never waits on the compose thread (ADR-0012). A stalled or crashing compositor therefore cannot delay Clean output.
- `OutputSource` (router) and `PresenceState` (compositor) are independent state with separate owners. No code path writes one from the other.
- Default global hotkey Ctrl+Alt+0 through `RegisterHotKey` (ADR-0011). There is also a UI and tray toggle. Not gesture-mappable by default (Q-05).
- Automatic fallback on compositor faults is reported as `effective != requested`, separately from the user's choice (policy in ARCHITECTURE §7.4).

## Alternatives
- *Toggle inside the compositor (e.g., "disable all layers")*: rejected. A stalled compositor would block the emergency path, and it would blur the line with disappearance.
- *Switch camera sources or restart capture*: rejected (EM-02).

## Consequences
Clean output survives any VFX, tracking or compositor fault. Toggling takes effect on the next output frame. Tests are specified in ARCHITECTURE §7.5.
