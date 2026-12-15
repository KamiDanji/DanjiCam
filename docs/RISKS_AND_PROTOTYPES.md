# Danji Cam — Risks, Unknowns and Prototype Requirements

| Field | Value |
|---|---|
| Status | Draft v0.1 |
| Date | 2026-12-15 |

Prototypes are throwaway spikes under `tools/prototypes/<Pn>-<name>/`. Each one ends with a short findings report in `docs/prototypes/Pn.md` and either moves the related ADR to *Accepted* or triggers an alternative. Prototype code is not product code. It is rewritten to production standards when the feature is implemented.

## 1. Risk register

| ID | Risk | Likelihood | Impact | Requirement | Mitigation | Prototype |
|---|---|---|---|---|---|---|
| R-01 | Cross-session frame transport (user session → Frame Server in Session 0) is not possible with GPU sharing | Medium | High (forces a CPU readback path) | FR-08, FR-14 | Prototype both the GPU and the CPU shared-memory paths. The CPU path's cost is bounded (~187 MB/s). | P3 |
| R-02 | Discord does not list or stream an MF virtual camera, or does not negotiate 1080p60 | Medium | **Critical** | FR-15 | Test early (first prototype week). Offer multiple media types. A DirectShow contingency needs owner approval. | P4 |
| R-03 | MJPEG 4K30 decode costs too much CPU alongside games | **Retired (P1)** | — | FR-07, FR-17 | Frame Server NV12: 0.42 cores at 2160p30, 0.18 at 1080p60. | P1 |
| R-03b | Low light makes the camera's auto exposure lower the frame rate (Brio: 60 → 15–40 fps) | High | Medium | FR-07, FR-08 | Exposure management in capture ("prefer frame rate": manual exposure plus gain); report the delivered rate; the governor must not mistake it for load. | P1 |
| R-04 | 4K30 capture vs 1080p60 output: product expectations unclear | High | Medium | FR-07, FR-08 | Owner decision Q-03 | — |
| R-05 | Combined tracking (body + face + hands + segmentation) exceeds its GPU budget when a game is running | Medium | High | FR-09, FR-17 | Use ROI cascades, per-model rates, the governor, and TensorRT-RTX FP16 | P5, P6 |
| R-06 | Windows ML's runtime EP download violates "no cloud dependencies" | **Mitigated (P5)** | Medium | FR-16 | The download is one-time and done by Windows. Offline or pre-24H2 machines run on the bundled DirectML EP (7.1 ms per tracking frame for set A). P5b tests a disabled network. | P5, P5b |
| R-07 | tflite → ONNX conversion of MediaPipe models loses accuracy or fails on custom ops | Medium | Medium | FR-09 | Alternative model family (RTMW). Validate parity against the reference runtime. | P6 |
| R-08 | Segmentation is not temporally stable enough for a convincing disappearance | Medium | High | FR-12 | Temporal filtering, background plate, model bake-off, Maxine fallback | P6 |
| R-09 | `RegisterHotKey` does not fire while an elevated or anti-cheat-protected game has focus | Low-Med | High (emergency safety) | FR-17, FR-20 | Test the matrix. Fallback: an "elevated helper" option (requires approval), plus the UI and tray toggles | P8 |
| R-10 | GPU contention from games causes output frame drops | High | Medium | FR-08, FR-17 | MMCSS, GPU priority, governor, power-throttling opt-out | P8 |
| R-11 | Model licenses (weights or training data) block commercial distribution | Medium | High | — | Licensing review per model before adoption (`DEPENDENCIES_AND_LICENSING.md`) | P6 |
| R-12 | Qt LGPL obligations conflict with the distribution model | Low | Medium | FR-03 | Dynamic linking, relink kit. Owner answers Q-10. | — |
| R-13 | A bug in the vcam DLL crashes the Frame Server (affects all camera apps) | Low | High | FR-14 | Minimal DLL, strict validation, fuzz the transport reader | P3 |
| R-14 | Frame Server or virtual camera behavior changes across Windows updates | Medium | Medium | FR-14 | Smoke test on Windows Insider or each feature update. Keep the source minimal. | — |
| R-15 | Brio controls (FoV, HDR) need undocumented Logitech extension units | Medium | Low | FR-06 | Standard UVC controls first. Defer extension units. | P1 |
| R-16 | No GPU and no Frame Server on hosted CI | Certain | Low | — | WARP for GPU tests. Self-hosted runner for vcam and tracking tests. | — |
| R-17 | The single-owner D3D11 immediate context becomes a throughput bottleneck | **Retired (P2)** | — | FR-05 | Recording a frame takes 0.4–0.6 ms of CPU. Finishing and executing a deferred command list takes 0.03 ms. | P2 |

## 2. Unknowns (questions that only measurement answers)

1. The exact Brio mode list through Media Foundation (subtypes × resolutions × rates), and whether Frame Server mediation changes it.
2. End-to-end latency budget: capture → decode → convert → inference → compose → transport → Discord.
3. GPU cost per model on the RTX 4070 under the TensorRT-RTX, CUDA and DirectML EPs, with and without a game load.
4. Which media types Discord requests from a virtual camera, and whether it re-negotiates on change.
5. Whether a `System`-lifetime virtual camera survives sleep, resume and fast user switching.
6. Whether `ID3D11Fence` plus an NT-handle texture can be opened by a LocalService process from a handle or name created by a standard user (or the reverse).
7. Qt Quick RHI behavior when the preview texture comes from a different D3D11 device.

## 3. Prototype requirements

Each prototype states its **question**, **method** and **exit criteria**. Proposed order (by risk): **P4 → P3 → P1 → P5/P6 → P2 → P7 → P8**.

### P1 — Brio capture and MJPEG decode
- Question: what modes are available, and what does each decode path cost?
- Method: enumerate all native media types. Capture 2160p30 and 1080p60 for 5 minutes each via (a) the MF MJPEG MFT, (b) libjpeg-turbo, (c) any available hardware path. Log the timestamps.
- Exit: mode table recorded. The chosen decode path sustains 2160p30 and 1080p60 with ≤ 1 core of CPU (proposed) and with no timestamp gaps over 2 frame intervals.

### P2 — D3D11 pipeline budget
- Question: how much GPU time does convert + composite + NV12 output take, and which working format is affordable?
- Method: a synthetic 1080p60 pipeline with 8 representative full-screen effect passes, timestamp queries, RGBA16F vs RGBA8.
- Exit: ≤ 8 ms of GPU time on the RTX 4070 with zero per-frame allocations.

### P3 — Virtual camera media source and transport
- Question: can we register, start and feed an `IMFVirtualCamera` from a user process at 1080p60, and which transport works across sessions?
- Method: a minimal COM media source (HKLM registration), a producer app, and both transports (shared D3D11 texture + fence, and CPU shared memory). Measure latency and jitter at the consumer using the Windows Camera app and a custom MF reader.
- Exit: 1080p60 NV12 for 30 minutes, < 0.5% drops, latency added by the transport ≤ 1 frame, clean teardown, offline-frame behavior when the producer exits. Write the transport protocol header.

### P4 — Discord compatibility
- Question: does Discord (stable, desktop) list, select and stream the MF virtual camera? Which media types does it negotiate?
- Method: the P3 source (it can start with a generated test pattern, before the transport works). Test the Discord camera preview, a call with a second account, and switching between cameras. Log the media type requested.
- Exit: Discord shows the stream reliably across 10 start/stop cycles. The negotiated format is recorded. **If this fails, escalate to the owner with the DirectShow contingency.**

### P5 — Inference runtime and execution provider
- Question: which ORT EP, or Windows ML, meets latency, VRAM, startup, install-size, D3D11-interop and offline requirements?
- Method: the same 3–4 ONNX models under the CUDA EP, the TensorRT-RTX EP, the DirectML EP and Windows ML. Measure first-run and cached startup, p50/p99 latency, VRAM, install size, interop path (copy vs zero-copy), and behavior with networking disabled.
- Exit: a decision matrix and ADR-0006 moved to Accepted. Also needs Q-01.

### P6 — Tracking and segmentation model bake-off
- Question: which model set meets quality and budget for body, face, hands, expressions and segmentation?
- Method: candidates A (MediaPipe models via ONNX) and B (RTMW + MediaPipe face/blendshapes), plus segmentation candidates, run on recorded Brio clips (various lighting, fast motion, occlusion, gaming-chair posture). Run the license review in parallel.
- Exit: ADR-0007 accepted. Combined tracking fits ≤ 6 ms of GPU time per output frame (amortized) on the RTX 4070 (proposed), and segmentation is temporally stable enough for the disappearance demo.

### P7 — Qt preview interop
- Question: `QQuickRhiItem` with a shared texture vs a native child swap chain.
- Exit: 60 Hz preview with no tearing, no extra engine-side copy, and correct resize and DPI behavior.

### P8 — Gaming coexistence
- Question: do output pacing and the emergency hotkey hold up under fullscreen games?
- Method: the §9.5 matrix in ARCHITECTURE. Toggle MMCSS, GPU priority and power-throttling settings.
- Exit: output ≥ 58 fps average, the hotkey works in every tested game (including an elevated one), and the game fps loss is documented.
