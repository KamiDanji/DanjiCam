# output — `include/danji/output/{output,output_engine,preview_sink}.h`

## Router (`output.h`)
- `OutputRouter` is the **only** owner of the Clean/Processed selection. `setSource`, `toggle` and `source` are lock-free and callable from any thread (the hotkey thread uses them directly).
- The output thread samples `source()` once per tick and never waits on the compose thread (ARCHITECTURE §5).
- `OutputFrameInfo.requested` vs `.effective` separates the user's choice from automatic fault fallback.

## Sinks (`IVideoSink`)
- `push(frame, info)` runs on the output thread with the routed frame in the **working format** (`RGBA16F` linear) at the output size. Each sink converts to its own format (preview: sRGB RGBA8; virtual camera: NV12) with `gpu::ColorConverter` on the immediate context.
- `push` must return within a bounded time. Sinks drop rather than block, and must not keep the frame.
- Implementations: `PreviewSink` (M1), test recorders, `VirtualCameraSink` (M4, ADR-0005).

## OutputEngine (`output_engine.h`, M1)
- Owns the output thread and is the only user of the device's immediate context (ADR-0012). The clock is a high-resolution waitable timer at `OutputFormat::rate`, with MMCSS "Playback". A tick that starts more than a period late counts in `lateTicks`, and the clock resynchronizes instead of bursting.
- `OutputStats::texturesCreated` counts every GPU texture the engine has created: Clean frames, the upload texture and the unavailable frame. After warm-up it stays flat; it grows only on a camera size change. A test checks that, and that the output thread makes no heap allocations per frame.
- `submitCameraFrame(CpuNv12FramePtr)`: any thread, latest wins, never blocks. Capture's frame callback calls it directly.
- Each tick:
  1. If a new camera frame was submitted, upload it (`Map(WRITE_DISCARD)` into a dynamic NV12 texture), and convert it into a pooled `RGBA16F` frame at the output size (Fill: crop to cover; the camera's matrix and range are honoured). This is the **Clean** frame.
  2. Without a new camera frame for `cameraTimeout` (default 1 s), or before the first one, emit the "camera unavailable" frame instead (ARCHITECTURE §10). Until then, repeat the last frame.
  3. Call the frame tap, if one is set, with the Clean frame (null while the camera is unavailable).
  4. Read the router once, push to every sink, `Flush()`.
- `setFrameTap(tap)` (M2.4), before `start()`: the tap runs on the output thread every tick, may use the immediate context and must not block. The pipeline sets it to the tracking engine's `submit()`.
- `wake()` (M2 exit), any thread, never blocks: the output thread runs the tap once more before its next tick, with the same Clean frame and without emitting a frame. The tracking engine calls it (through `TrackingEngineOptions::onRunFinished`) when a run finishes, so the result is published at once instead of up to one tick later.
- Until the compositor exists (M3), Processed has no effect layers: it emits the Clean frame with `effective = requested`.
- `stats()`: sequence, output fps, late ticks, camera frames uploaded, `cameraAvailable`, effective source.
- Sinks are added before `start()`, opened by `start()`, and closed by `stop()`; no sink is called after `stop()` returns.

## PreviewSink (`preview_sink.h`, M1)
- Implements the live preview contract in `docs/api/app.md`: 3 shared `R8G8B8A8_UNORM_SRGB` slots (NT handles, `DXGI_SHARED_RESOURCE_READ`) and a shared `ID3D11Fence`.
- Each push renders into the next slot round robin, so a slot is rewritten only after 2 newer frames, then signals the fence with an increasing value. `latest()` returns slot, fence value, generation and the frame info.
- `setEnabled(false)` stops all its GPU work (FR-17). `surface()` handles are owned by the sink; consumers never close them.
