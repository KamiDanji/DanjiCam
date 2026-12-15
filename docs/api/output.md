# output — `include/danji/output/output.h`

- `OutputRouter` is the **only** owner of the Clean/Processed selection. `setSource`, `toggle` and `source` are lock-free and callable from any thread (the hotkey thread uses them directly). The render thread samples `source()` once per tick.
- `OutputFrameInfo.requested` vs `.effective` separates the user's choice from automatic fault fallback.
- `IVideoSink` implementations: `PreviewSink` (M2), `CaptureSink`/`NullSink` (tests, M0/M1), `VirtualCameraSink` (**pending P3/P4**, ADR-0005).
- `push()` is called on the render thread and must return within a bounded time. Sinks drop rather than block.
