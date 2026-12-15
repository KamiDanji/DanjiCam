# app — `include/danji/app/engine_controller.h`

- This is the only engine API used by the Qt UI (ADR-0008). It is thread-safe. Commands are queued, and `status()` returns a snapshot.
- `onStatusChanged` fires on an engine thread. The UI marshals to the GUI thread (`QMetaObject::invokeMethod` with a queued connection).
- `setOutputSource` is the UI path of the emergency toggle. The hotkey path calls `OutputRouter` directly so it does not depend on the UI thread.
- `EngineStatus` exposes both `requestedSource` and `effectiveSource`. The UI must always show the effective source (EM acceptance criterion 5).
