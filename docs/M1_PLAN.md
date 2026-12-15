# M1 — Camera capture and preview

Goal: the Studio shows the live Brio through the real engine, replacing
`SyntheticEngineController`. Mode switching works, unplug and replug recover,
and frame-rate-preserving exposure is available. Prototypes P1, P2 and P7
(Antigravity, #20/#22) feed into it.

## Scope
| Step | Module | Content | PR |
|---|---|---|---|
| M1.1 | `src/capture` | `enumerateCameras()`; `MfCameraSource`: async source reader on Frame Server's NV12 types (ADR-0004), modes, start/stop/switchMode, controls (`IAMCameraControl` / `IAMVideoProcAmp`), "prefer frame rate" exposure, delivered-rate monitor, `Lost`/`Busy` status, timestamps mapped to the QPC clock. `SyntheticCameraSource` for tests and demos. | 1 |
| M1.2 | `src/output` | Output thread: 60 Hz high-resolution timer; NV12 upload; Clean conversion (NV12 → working format); preview producer (3 shared `RGBA8_sRGB` slots plus a shared fence, `docs/api/app.md`); "camera unavailable" frame; `OutputRouter` wiring. | 2 |
| M1.3 | `src/app`, `apps/danjicam` | `Pipeline` and a real `EngineController` (camera, modes, controls, preview, status, output source). Effect, gesture and disappearance calls return "not available" until M2/M3. The app uses the real engine, with `--synthetic` to keep the fake. | 3 |

Not in M1: tracking (M2), the compositor and effects (M3), the virtual camera sink and emergency hotkey (M4), and the governor (M5).

## Decision: capture delivers CPU frames; the output thread uploads
P1 showed that Frame Server's decoded NV12 arrives in **system memory**.
ADR-0012 gives the only D3D11 immediate context to the output thread. So:
- `ICameraSource` delivers a `CameraFrame`: NV12 planes plus pitch, the capture
  timestamp and a frame ID. It holds the locked MF buffer, so there is no copy.
  Delivery uses `FrameCallback` on the capture thread, which must not block.
- The pipeline keeps the latest frame in a `LatestValue`. At each tick the
  output thread uploads a new frame (`Map(WRITE_DISCARD)` on a dynamic NV12
  texture: 0.17 ms at 1080p, 0.6 ms at 2160p, measured in P2) and publishes the
  pooled `GpuFramePtr` for compose and tracking.
- At most 2 MF samples are held at a time (latest plus the one being uploaded),
  so the source reader's sample pool is never starved.
- Alternatives rejected: a capture-thread deferred context (`UpdateSubresource`
  on a deferred context copies the data twice, and execution order then depends on the
  output thread anyway), and taking the immediate context from the capture thread
  (breaks ADR-0012).

## Exit criteria
- The Studio shows the live Brio at 1080p60 and 2160p30. The preview runs at
  60 Hz with no tearing (P7 criterion, checked by the owner).
- Switching modes holds the last frame. Unplug → `Lost` → "camera unavailable"
  frame after 1 s. Replug resumes with no app restart.
- "Prefer frame rate" holds 60 fps in room light (P1 finding). The delivered
  rate is reported in `EngineStatus`.
- Steady state: zero texture creations and zero heap allocations per output
  frame on the output thread.
- Unit tests for mode selection, timestamp mapping, control mapping and the output
  clock and preview ring. Hardware tests carry the `hardware` label and are
  skipped when no camera is present.

## Results (M1 complete, 2026-12-16)
Hardware: Logitech Brio on USB 3, RTX 4070, Debug build. The owner ran the camera checks in the Studio.

| Exit criterion | Result |
|---|---|
| Live Brio at 1080p60 and 2160p30 in the Studio, 60 Hz preview | **Met.** 1080p60: camera 60–61 fps. 4096×2160@30: camera 30–31 fps. Output 60.0 fps with 0 late ticks over a 6-minute session, including 3 mode switches |
| Mode switch holds the last frame | **Met.** The owner saw a brief freeze and no "camera unavailable" frame. From restart to the first new frame took about 1.0 s. The restart time is now logged |
| Unplug → `Lost` → unavailable frame; replug resumes | **Met.** Unplug was detected at once. Replug reopened the camera after about 5 s, with no restart. A replug that comes back at USB 2 speed (339 instead of 413 native types, no 1080p60 or 4K) falls back to 1080p30. The user's mode is now kept for the next full-speed replug (#32) |
| "Prefer frame rate" holds 60 fps; delivered rate in `EngineStatus` | **Met.** 60.0 fps at 1080p60. Manual exposure stopped the Brio's gain control (black image), so the source now runs its own gain loop (#29). In the owner's dim room gain reaches 255/255 and the image is dark; the owner chose to keep 60 fps |
| Steady state: no texture creation and no heap allocation per output frame | **Met.** `OutputSteadyState.NoTexturesAndNoHeapAllocationsPerFrame` counts `operator new` on the output thread over 119 frames while camera frames upload: 0. `OutputStats::texturesCreated` stays flat |
| Unit, GPU and hardware tests | **Met.** 110 tests (unit, WARP gpu, lint); hardware tests are labelled and skip when there is no camera or it is busy |

Open items carried forward:
- Issue #30: Antigravity's UI. #33 fixed the FPS overwrite; "Prefer 60 FPS" and the hotkey badge are still open.
- Hotkey (M4), compositor and fault policy (M3), governor and `gpuFrameMs` (M5).

