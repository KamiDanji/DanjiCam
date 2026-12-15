# src/app

Engine composition. Owner: Claude. See docs/ARCHITECTURE.md §4 and docs/api/app.md.

- `pipeline.cpp`: the real `EngineController` (`createEngine`, M1.3). Its control thread owns the camera; the
  output thread (`OutputEngine`) and the preview (`PreviewSink`) come from `src/output`.
- `pipeline_logic.*`: pure helpers (default mode and camera, hotkey text), unit-tested.
- `callback_list.h`: callback registrations that honour the `Subscription` guarantee.

Planned: Governor (M5), HotkeyService (M4), SettingsStore.
