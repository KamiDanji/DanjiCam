# Danji Cam — Technical Architecture

| Field | Value |
|---|---|
| Status | Draft v0.1, awaiting approval |
| Date | 2026-12-15 |
| Requirements | `PRD.md` (FR-xx / EM-xx IDs referenced throughout) |
| Decisions | `decisions/ADR-*.md` |
| Interfaces | `include/danji/**`, documented in `api/` |

Items marked **[PENDING Pn]** depend on prototype *n* in `RISKS_AND_PROTOTYPES.md` and are not committed.

---

## 1. System context

```mermaid
flowchart LR
    Brio[Logitech Brio 4K<br/>UVC] -->|USB 3| MF[Media Foundation<br/>capture]
    subgraph APP["danjicam.exe (user session)"]
        MF --> Engine[Danji Engine]
        UI[Qt 6 Studio UI] <--> Engine
    end
    Engine -->|shared-memory frame ring<br/>(P3)| VCS
    subgraph FS["Windows Camera Frame Server (svchost, LocalService, Session 0)"]
        VCS[danjicam_vcam.dll<br/>MF media source]
    end
    VCS --> Discord[Discord / any camera app]
    Game[Game<br/>exclusive / borderless FS] -. no interaction .- APP
```

Danji Cam never interacts with the game process (FR-18). The only shared resources are the GPU, the CPU and the hotkey message (`RegisterHotKey`).

## 2. Process model (ADR-0002)

| Process | Binary | Contents | Notes |
|---|---|---|---|
| Studio and engine | `danjicam.exe` | Qt UI, capture, tracking, VFX, compositor, output router, preview | A single process keeps GPU sharing simple. The engine is a Qt-free library that the UI hosts. |
| Virtual camera source | `danjicam_vcam.dll` | A minimal COM Media Foundation media source | Loaded by the Windows Frame Server (LocalService, Session 0) and also in-process by apps probing the camera. **No Qt, no ML, no engine code.** It only reads frames from the transport and emits samples. |

Why the engine is not a separate process: one process means one D3D11 device for capture, compositing and preview, with no cross-process GPU synchronization except at the virtual camera boundary, which is a hard boundary anyway. Moving the engine into a headless background process later remains possible because the engine is a library with no UI dependency.

## 3. Repository layout

```
apps/danjicam/            Qt application entry point, composition root
include/danji/<subsystem>/ Public interfaces (contracts between subsystems)
src/core/                 Time, ids, errors, bounded queues, logging, config
src/gpu/                  D3D11 device, texture pool, shader loading, fences, color conversion
src/capture/              Media Foundation camera capture, Brio controls, mode selection
src/tracking/             Inference runtime adapter, body, face, hand, segmentation pipelines
src/gesture/              Gesture recognizer and gesture→action mapping
src/vfx/                  Effect implementations, layer stack, asset library   (Antigravity)
src/compositor/           Layer compositing, disappearance, background plate
src/output/               Output router (Clean/Processed), NV12 conversion, sinks
src/vcam/                 Virtual camera media source DLL and transport (M4)
src/ui/                   Qt Quick studio UI, effect editor, preview item   (Antigravity)
src/app/                  Engine orchestration: Pipeline, Governor, Hotkeys, Settings
tests/unit/ tests/gpu/ tests/integration/
tools/                    Build scripts, prototype spikes, asset tools
resources/                Shaders (HLSL), models, default presets, icons
docs/                     PRD, architecture, ADRs, API docs, status
```

Dependency rule (enforced by CMake target links):

```
core ← gpu ← capture
core ← gpu ← tracking ← gesture
core ← gpu ← tracking ← vfx ← compositor
core ← gpu ← output              (never → compositor: Clean path independence, §7.2)
core ← vcam ← output             (the virtual camera sink writes the transport, M4.3)
app  → vcam                      (creates the System-lifetime camera, M4.3)
app  → all engine libs           ui → app (Qt only here and in apps/)
vcam → core (transport protocol only), never → gpu/app/ui
```

Enforced twice: by the `DEPS` lists in `src/CMakeLists.txt`, and by `tools/check_dependencies.ps1` on `#include` lines (CTest label `lint`). The check also rejects Qt headers in engine code and Windows headers in core's public headers.

No engine library links Qt. Subsystems interact only through the headers in `include/danji/`.

## 4. Subsystems and boundaries

Each subsystem lists its **responsibility**, **owns**, **inputs/outputs**, **thread** and **failure behavior**. Interfaces are in `include/danji/<subsystem>/` and documented in `docs/api/`.

### 4.1 Core (`danji::core`)
- Responsibility: shared vocabulary types and primitives.
- Owns: `Timestamp` (steady_clock, QPC-based), `FrameId`, `Error`/`Result<T>` (`std::expected`), `BoundedQueue<T>`, `LatestValue<T>` (single-slot mailbox), logging facade, settings serialization.
- No Windows GPU types.

### 4.2 GPU (`danji::gpu`)
- Responsibility: one D3D11 device (feature level 11_1, `ID3D11Device5` for fences), texture pooling, shader loading, common GPU passes (format conversion, scaling).
- Owns: the device, the immediate context (used only on the output thread), the compose thread's deferred context, `TexturePool`, compiled shader cache.
- Device creation follows the adapter preference (the adapter the Brio decodes on, else the high-performance adapter). WARP is available for tests and CI.
- Failure: on `DXGI_ERROR_DEVICE_REMOVED` it raises a `DeviceLost` event. The Pipeline then recreates the device and all GPU resources (§10).

### 4.3 Capture (`danji::capture`) — FR-06, FR-07
- Responsibility: enumerate cameras, select a mode, run Media Foundation capture, apply camera controls, deliver GPU frames.
- Interface: `ICameraSource` (`openCamera()` for Media Foundation, `makeSyntheticCamera()` for tests), `enumerateCameras()`, `DeviceWatcher`. Contract: `docs/api/capture.md`.
- Output: `CameraFramePtr`, NV12 in system memory with capture timestamp (QPC) and frame ID, delivered to a callback on the capture thread. The callback must not block. The Pipeline keeps only the latest frame; the output thread uploads it into a pooled NV12 texture (`Map(WRITE_DISCARD)`, 0.17 ms at 1080p and 0.6 ms at 2160p in P2) and publishes the `GpuFramePtr`. That keeps the only immediate context on the output thread (ADR-0012).
- Formats (ADR-0004, P1): capture selects the camera's native NV12 type, which Windows Frame Server decodes from MJPEG (2160p30 costs 0.42 cores, 1080p60 costs 0.18). YUY2 types are converted by the source reader. Conversion to the engine's working format (ADR-0003) runs on the GPU.
- Controls: exposure, white balance, focus, field of view, anti-flicker, through `IAMCameraControl`/`IAMVideoProcAmp` or the `KSPROPERTY` equivalents. The background plate (FR-12) needs exposure and white balance locked.
- Failure: device unplug or loss → `CameraStatus::Lost` event. Output keeps running from the last frame, then switches to a "camera unavailable" frame (§10).

### 4.4 Tracking (`danji::tracking`) — FR-09
- Responsibility: produce a timestamped `TrackingResult` (body, face, hands, expressions, segmentation mask) for a camera frame.
- Interface: `ITrackingEngine::submit(frame)` (output thread, non-blocking, latest-wins) and `latest()`, which returns `shared_ptr<const TrackingResult>`. Contract: `docs/api/tracking.md`.
- Hand-off (M2 plan, decision 3): the output thread calls `submit` every tick with the Clean frame. When the tracking thread is idle, the output thread publishes its last result (drawing the matte from the segmenter's GPU output) and preprocesses the crops the tracker planned into the models' input textures, then signals the input fence. The tracking thread runs the models, decodes, updates the tracker and plans the next crops. One run is in flight at a time.
- Internals (private to `src/tracking`): an inference backend adapter wrapping ONNX Runtime from Windows ML: TensorRT-RTX, falling back to DirectML (ADR-0006; models **[PENDING P6]**). Preprocessing runs on the GPU: crop, resize and normalize into a shared D3D11 `R32_FLOAT` texture holding the NHWC tensor. A shared fence hands it to the EP, followed by one GPU copy into the EP's tensor: CUDA external memory for TensorRT-RTX, or D3D12 `CopyTextureRegion` on DirectML's queue (P5b). No CPU round trip, and post-processing (decoding, ROI tracking, temporal smoothing with a One-Euro filter).
- Model output uses canonical Danji types (`BodyJoint` enum, 21-point hand, `Expression` enum). Model-specific layouts are mapped inside adapters, so the rest of the system does not depend on which model wins (TECHNOLOGY_EVALUATION §6).
- Rate: decoupled from rendering. Typical rates: body 30 Hz, hands 30 Hz on ROI crops, face 30 Hz on an ROI crop, segmentation 30 Hz.
- Thread: one tracking thread, which also loads the models (TensorRT-RTX builds cached in `%LOCALAPPDATA%\DanjiCam\trt-cache`). Results are published through `LatestValue` by the output thread.
- Failure: inference errors produce an empty result flagged `degraded`. Effects that depend on tracking fade out, and the output never stalls.

### 4.5 Gesture (`danji::gesture`) — FR-10, FR-12
- Responsibility: turn a stream of `TrackingResult`s into `GestureEvent`s (Begin/Hold/End with confidence), and turn events into `Action`s through user mappings.
- Recognizer: rule-based on landmarks (finger states, poses, motion trajectories) with hysteresis and minimum hold times. An optional learned classifier can be added later behind the same interface.
- Mapping: `GestureMapping { gesture id, phase, conditions → Action }`, serialized to JSON in presets.
- Actions: `TriggerEffect`, `ToggleLayer`, `SetLayerParam`, `Disappear`, `Reappear`, `SwitchPreset`. **The emergency output toggle is not a mappable action by default (Q-05).**
- Thread: runs on the tracking-result consumer side (the app's control thread). It is pure CPU and deterministic, so it can be unit-tested with recorded tracking data.

### 4.6 VFX (`danji::vfx`) — FR-11, FR-13. Owner: Antigravity.
- Responsibility: effect implementations, the parameter schema, the asset library and the layer stack model.
- Interface: `IEffect` (prepare once, render per frame into a target with access to tracking, time and params) and `EffectFactory` registration. `LayerStack` is a value type snapshotted per frame (copy-on-write) so the UI can edit while the compose thread reads.
- Assets: decoded with WIC (images) into pooled GPU textures. Imports are validated (size limits, format whitelist).
- Effects may not: read back to the CPU, block, create device-wide state, or keep references to frames after `render` returns.

### 4.7 Compositor (`danji::compositor`) — FR-11, FR-12
- Responsibility: produce the **Processed** frame from the camera frame, the tracking result (interpolated to the output timestamp), the layer stack snapshot, the disappearance state and the background plate.
- Steps: camera → [disappearance fill using matte and plate] → layers in order (each effect renders and blends) → output-space conversion.
- Interface: `Compositor::compose(const CompositorInput&) -> Result<GpuFramePtr>`.
- Owns: the background plate, the disappearance state machine (§8), intermediate render targets (pooled).
- Thread: the compose thread only (§5), recording into the deferred context. It is never called from the output thread. `requestDisappear`, `requestReappear` and `presence` are thread-safe. Every other call is marshalled to the compose thread by the Pipeline.
- Failure: any error or exception returns `Error`. A stall simply produces no package. The output thread treats a missing or failed Processed frame per policy (§7.4). The compositor cannot block the router because the router never waits for it.

### 4.8 Output (`danji::output`) — FR-08, FR-14, FR-20
- Responsibility: select Clean or Processed (§7), convert to the sink format (NV12 1080p), pace at 60 Hz, and fan out to sinks (virtual camera, preview).
- `OutputRouter` holds the atomic `OutputSource` selection. It is the only place the selection is read.
- `OutputEngine` (M1) owns the output thread: it uploads the newest camera frame, converts it to the working format at the output size (the Clean frame), shows the "camera unavailable" frame after 1 s without camera frames, reads the router once per tick and pushes to the sinks. Contract: `docs/api/output.md`.
- `IVideoSink`: `VirtualCameraSink` (M4; transport proven in P3), `PreviewSink` (M1: 3 shared sRGB slots plus a fence for the Qt preview), test recorders. Sinks receive the working-format frame and convert to their own format.

### 4.9 Virtual camera (`src/vcam`) — FR-14, FR-15. ADR-0005 accepted after P3 and P4
- `danjicam_vcam.dll`: a COM media source (`IMFMediaSourceEx`, `IMFMediaStream2`, `IKsControl`, `IMFGetService`) that is registered in HKLM and activated by the Frame Server once `danjicam.exe` calls `MFCreateVirtualCamera(... MFVirtualCameraLifetime_System ...)` and `Start()`. **System lifetime is required (P3):** a Session-lifetime camera is removed when the app exits, and open clients fail with `MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED` instead of seeing the offline frame.
- The Frame Server host is an ordinary svchost: LocalService, session 0, System integrity, no AppContainer, `SeCreateGlobalPrivilege` (P3). The source is also activated in-process by the app when it creates the camera.
- The source exposes media types 1080p60 NV12 (primary) plus Q-08 extras.
- When the app is not running, the source emits a static "Danji Cam offline" frame instead of failing. This keeps consumers such as Discord from erroring.
- **Frame transport (P3):** a CPU shared-memory ring. The app creates `Local\DanjiCamTransport.v1` (section) and `Local\DanjiCamFrameReady.v1` (auto-reset event) with a DACL granting LocalService. The source opens them as `Session\<id>\...`; the app passes its session id as a camera attribute, which reaches the source's attributes. No admin rights and no `Global\` privilege are needed. The section holds a control block and 3 frame slots, each guarded by a seqlock. The source:
  - tells the app the negotiated format (the app renders that format; the source only copies);
  - delivers each frame when the app publishes it (event-driven, the app's clock paces the stream), repeating the newest frame after 2 periods without one;
  - validates every field it reads and never trusts the app;
  - emits the offline frame when the app's heartbeat is older than 500 ms or a frame is stale.
  It costs one GPU→CPU NV12 readback in the app (about 3.1 MB per frame, ~187 MB/s at 1080p60), which is *necessary* under the "no unnecessary readbacks" principle. A shared-texture path (NT handles duplicated into the source; the source can open the app process once the app grants LocalService `PROCESS_DUP_HANDLE`) is a later optimization, gated on Frame Server offering the source a D3D11 device (`MF_SA_D3D11_AWARE`).
- The transport protocol is `include/danji/vcam/transport_protocol.h` (M4.1; API: `docs/api/vcam.md`). It is shared by both binaries and has no other dependencies. `danji::vcam` holds the writer (used by the engine's `VirtualCameraSink`, so `output → vcam` is allowed) and the reader (used by the DLL).

### 4.10 Preview and Studio UI (`src/ui`) — FR-03, FR-13. Owner: Antigravity.
- Qt 6 Quick on the D3D11 RHI backend. The preview is a `QQuickRhiItem` (or a native child HWND swap chain, **[PENDING P7]**) that shows the router's preview texture, shared through an NT handle and a fence.
- The preview shows what the virtual camera emits (post-router), with a selector for Clean or Processed. A source indicator is always visible (EM acceptance criterion 5).
- The UI talks to the engine only through `app::EngineController` (command queue plus observable state). It never touches GPU resources directly.

### 4.11 App (`src/app`) — orchestration
- `Pipeline`: owns all subsystems, threads, queues and lifetimes, in the composition order in §5.
  - Implemented in M1.3 (`app::createEngine`): a control thread (COM MTA) owns the camera and runs every UI camera call. It reopens cameras on hot-plug, every 3 s while busy, and after loss. It publishes `EngineStatus` every 250 ms.
  - Capture frames go straight to `OutputEngine::submitCameraFrame`.
  - Destruction order: device watcher → control thread (closes the camera) → output thread → preview.
- `Governor`: adapts quality to the measured budget (§9).
- `HotkeyService`: `RegisterHotKey` on a dedicated message-only window thread (ADR-0011).
- `SettingsStore`: JSON in `%APPDATA%\DanjiCam`, versioned, validated.

## 5. Threads, frame flow and timing (ADR-0012)

```mermaid
sequenceDiagram
    participant Cap as Capture thread (MF)
    participant Trk as Tracking thread(s)
    participant C as Compose thread
    participant O as Output thread (60 Hz clock)
    participant Out as Sinks (vcam, preview)
    Cap->>O: LatestValue<GpuFramePtr> {id, t_capture}
    Cap->>C: (same LatestValue)
    O->>Trk: submit(Clean) tap: preprocess crops, signal input fence (latest-wins)
    Trk-->>O: finished run (CPU landmarks + GPU logits)
    O-->>C: LatestValue<TrackingResult> (matte drawn on the immediate context)
    O-->>C: tick event (next t_out)
    C->>C: record compose(frame, tracking@t_out) on deferred context [idle while Clean selected]
    C-->>O: LatestValue<ProcessedPackage> {command list, target, t_out}
    O->>O: Clean = convert(frame) on immediate context
    O->>O: execute fresh Processed command list, if any
    O->>Out: route(selected, fault policy §7.4) → NV12 → push
```

| Thread | MMCSS task | Work | Blocking allowed |
|---|---|---|---|
| UI (Qt main) | none | UI, editor | Qt event loop only |
| Hotkey | none | `RegisterHotKey` message loop → `OutputRouter::setSource` | no |
| Capture | "Capture" | MF callbacks, MJPEG decode handoff, upload/convert submit | no |
| Tracking | none | Model loading, inference (waits for the input fence on the provider's queue), decoding, scheduling | waits on inference and for the next job only |
| Compose | "Playback" (lower priority than Output) | Records composition and effects into its own deferred context | waits on the output tick event only |
| Output | "Playback" | Clean conversion, tracking preprocessing and matte, executing Processed command lists, routing, NV12 conversion, sink push | waits on the 60 Hz waitable timer only. **Never waits on the compose thread.** |

- **Why compose has its own thread:** if composition ran on the output thread, a compositor or effect that stalls, deadlocks or loops on the CPU would also stop Clean output, and the emergency toggle (EM-02) could not take effect. With the split, the output thread only ever *consumes* finished Processed packages and never calls into the compositor or effects.
- **Clock:** the output thread is driven by a high-resolution waitable timer (`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`) at the output rate. It is **not** driven by camera arrival. When no new camera frame has arrived (2160p30 mode, or a camera hiccup), the latest frame is reused and effects still advance with output time.
- **Timestamps:** every frame carries `t_capture`, the MF sample time mapped to the `steady_clock` (QPC) domain, and every output sample carries `t_out`. Tracking results carry their source `t_capture`. The compositor extrapolates landmarks from `t_capture` to `t_out` to hide inference latency. Nothing uses wall-clock time.
- **Queues:** all inter-thread frame queues are bounded (capacity ≤ 3) with drop-oldest. The latest camera frame, tracking results and Processed packages use single-slot `LatestValue` (latest-wins). No queue grows without bound, and back-pressure never reaches the capture driver.
- **GPU sync:** one device. The immediate context is owned by the output thread. The compose thread records into its own deferred context (`ID3D11DeviceContext3`), finishes a command list per frame and publishes it with its target texture. The output thread executes the command list on the immediate context before converting the target. Camera frames arrive in system memory (P1), and the output thread uploads them on the immediate context at the start of its tick, so no cross-context synchronization is needed for capture (M1_PLAN).
- **Isolation limits:** the split isolates *CPU-side* faults (stalls, exceptions, deadlocks) in composition and effects. GPU work still shares one device queue, so a pathologically slow effect shader delays Clean as well. That case is handled by per-stage GPU timing (governor, §9.4) and the fault policy (§7.4). Deferred-context driver overhead and GPU-side behaviour are measured in prototype P2.

## 6. GPU resource management

### 6.1 Pooling
`TexturePool` keys on (width, height, format, bind flags, misc flags). `GpuFramePtr` is a `std::shared_ptr<GpuFrame>` whose handle returns the texture to the pool. Steady state performs **zero** resource creations and **zero** heap allocations per frame: frame handles come from blocks the pool recycles (P2), and a test checks this. M1: the pool also creates each texture's SRV and RTV once, and `GpuFrame` exposes them, so no consumer creates or caches views per frame (P2 finding 7).

### 6.2 Working formats
- Camera input: NV12/YUY2 (or decoded MJPEG) → converted once on the GPU into the working format.
- Working format: `R16G16B16A16_FLOAT` linear for composition. Glow and additive effects need headroom. This costs about 16.6 MB per 1080p target. P2 confirmed it: about 0.5 ms of GPU time per frame more than RGBA8, in a total of about 1.5 ms p50 and 4 ms p99.
- Output: NV12 1920×1080 (BT.709, limited range, **[PENDING P4]**: verify what consumers expect).

### 6.3 Transfers (allowed list)
| Transfer | Why necessary |
|---|---|
| Camera NV12 CPU→GPU upload (decoded by Frame Server, ADR-0004) | The camera delivers MJPEG; Frame Server decodes it to NV12 in system memory (P1). 12.4 MB per frame at 2160p30, 3.1 MB at 1080p60. |
| Output NV12 GPU→CPU (only if the vcam transport is CPU shared memory) | Cross-session transport (P3, option 2). |
| Small tracking *outputs* GPU→CPU (landmarks, blendshapes, scores: a few KB) | CPU post-processing (decoding, One-Euro smoothing). Model *inputs* stay on the GPU (P5b), and segmentation masks stay on the GPU for effects. |
| Asset upload | Load time only. |

Any other readback is a defect.

## 7. Clean / Processed output switching (FR-20, EM-01..04, ADR-0010)

### 7.1 Placement
The selection happens in the `OutputRouter`, the **last** stage before format conversion and sinks. Both sources derive from the same captured frame, so switching is frame-accurate and never touches capture.

```mermaid
flowchart LR
    CAP[Capture] --> F[Camera frame<br/>GpuFramePtr]
    F --> CLEAN[Clean path:<br/>color convert + scale only]
    F --> TRK[Tracking]
    F --> COMP[Compositor<br/>VFX layers + disappearance<br/>compose thread]
    TRK --> COMP
    CLEAN --> ROUTER{OutputRouter<br/>atomic OutputSource<br/>output thread}
    COMP --> ROUTER
    ROUTER --> NV12[NV12 convert] --> VCAM[Virtual camera sink]
    ROUTER --> PREV[Preview sink]
    HK[Ctrl+Alt+0<br/>HotkeyService] -->|setSource| ROUTER
    UIB[UI button] -->|setSource| ROUTER
```

### 7.2 Invariants
1. **Capture never stops** because of an output source change (EM-02). The router has no reference to the camera source.
2. **The Clean path does not depend on the compositor, VFX, tracking or gesture.** It uses only `gpu::ColorConverter` and runs entirely on the output thread, which never waits on the compose thread (§5). A stall, deadlock or exception in any of those subsystems cannot block Clean output.
3. **Bypass:** while `OutputSource::Clean` is selected, the compose thread does **not** call `Compositor::compose` (EM-02 "bypass"), and the output thread ignores any Processed package still in flight. Tracking and gesture recognition keep running, so (a) switching back to Processed is instant with warm state, and (b) the disappearance state machine keeps its state.
4. **Independence from disappearance (EM-04):** `OutputSource` and `PresenceState` are separate variables owned by different components (`OutputRouter` and `Compositor`). No code path writes one in response to the other. Clean output always shows the real camera, including the user, even when Processed is in the Disappeared state. That is the purpose of the emergency toggle.
5. **Latency:** the hotkey thread sets an `std::atomic<OutputSource>`. The output thread reads it once per output tick, so the switch takes effect on the next output frame (≤ 16.7 ms at 60 Hz after the app receives `WM_HOTKEY`).
6. **Visibility:** the router publishes the effective source in each output frame's metadata. The UI shows it, and logs record it.

### 7.3 Inputs
| Input | Default | Notes |
|---|---|---|
| Global hotkey | Ctrl+Alt+0 (EM-03) | `RegisterHotKey(MOD_CONTROL\|MOD_ALT\|MOD_NOREPEAT, '0')`, configurable. On a registration conflict the UI warns and offers a rebind. Engineering never silently changes the default. |
| UI toggle | Always visible in the studio | |
| Gesture | **Not mappable by default** (Q-05) | |
| Tray menu | Yes | Works when the main window is hidden. |

### 7.4 Fault policy (Q-05 default, approved 2026-12-15)
At each output tick with `requested = Processed`, the output thread checks for a Processed package published since the previous tick:
- **Fresh package:** execute and emit it.
- **No fresh package (missed deadline):** repeat the last emitted Processed frame for at most 2 consecutive ticks, which hides single-frame jitter without flicker. From the 3rd consecutive miss, emit Clean (`effective = Clean`) and show "Processed degraded" in the UI.
- **Package reports an error:** emit Clean for that tick.
- **Latch:** after 30 consecutive non-Processed ticks (0.5 s), stay on Clean until the user re-selects Processed.
- This is *automatic fallback*, which differs from the user's emergency toggle. It changes only `effective`, never `requested` or the router's selection, and it is reported separately so the two are never confused.

### 7.5 Tests (required in M3/M4)
- Unit: router selection, hotkey → atomic latency, disappearance state unchanged across toggles.
- Integration: with a synthetic camera, frame IDs keep incrementing through 1000 toggles, and the compositor call count is zero while Clean is selected.
- Fault injection: a compositor that throws or sleeps still yields Clean output at 60 Hz.

## 8. Disappearance (FR-12)

State machine owned by the `Compositor`, driven by gesture `Action`s:

```
Visible --Disappear--> Disappearing (transition VFX, t≈0.3–1 s) --> Disappeared
Disappeared --Reappear--> Reappearing (transition VFX) --> Visible
```
- **Persistent:** `Disappeared` is left only by a `Reappear` action. There is no timeout, and it survives camera mode switches and Clean/Processed toggles. Whether it survives an app restart is open (Q-04).
- **Rendering:** processed = plate × matte + camera × (1 − matte), with matte dilation and feathering, followed by the layer stack (effects may still draw where the user is, for example a lingering aura).
- **Background plate:** captured on request (the user steps out) or built up incrementally from pixels the matte marks as background. Exposure and white balance are locked while a plate is active, because auto-exposure drift makes the fill visible.
- **Reappearance gesture while invisible:** tracking runs on the raw camera frame, so it sees the user even while the user is removed from Processed.

## 9. Gaming compatibility and resource management (FR-17, FR-18, FR-19)

### 9.1 Non-interference guarantees
- No DLL injection, no `SetWindowsHookEx` (including `WH_KEYBOARD_LL`), no overlay windows, no desktop drawing. Enforced by a CI banned-API check (ADR-0011).
- Global shortcut through `RegisterHotKey`. It does not depend on the foreground window, so it works when a game in exclusive or borderless fullscreen has focus. **[PENDING P8]** to verify with elevated or anti-cheat-protected games and games using raw input.
- Danji Cam does not present to the screen while minimized (preview paused). The virtual camera output does not depend on any window being visible.

### 9.2 Why fullscreen does not break output
The output path never presents to a display. It renders offscreen and passes frames to the Frame Server, so exclusive fullscreen flips, mode changes and DWM composition changes do not affect it. Risks come from **GPU and CPU contention** and from **OS deprioritization**, which the following sections address.

### 9.3 Scheduling and priority
| Mechanism | Use |
|---|---|
| MMCSS (`AvSetMmThreadCharacteristicsW` "Capture"/"Playback") | Capture, compose and output threads get timely CPU scheduling under load. |
| Power throttling opt-out (`SetProcessInformation(ProcessPowerThrottling)`, disable EcoQoS for the engine) | Stops Windows 11 from putting a background-window process on efficiency cores or timer throttling. |
| `IDXGIDevice::SetGPUThreadPriority` | Modest GPU priority raise (values > 0 may need privileges; measured in P8). |
| High-resolution waitable timer | 60 Hz pacing without `timeBeginPeriod` side effects. |
| Process priority | `ABOVE_NORMAL` at most. Never `HIGH`/`REALTIME` (it would hurt the game). |

### 9.4 Governor (adaptive quality)
Inputs: measured GPU time per stage (D3D11 timestamp queries, read asynchronously with ≥ 2 frames of latency, no stalls), output deadline misses, VRAM budget (`IDXGIAdapter3::QueryVideoMemoryInfo` and budget-change notifications), and CPU time per thread.

Actions, in degradation order (each reversible with hysteresis):
1. Lower the tracking rate (30 → 20 → 15 Hz). Interpolation keeps motion smooth.
2. Lower the inference input resolution and the segmentation resolution.
3. Lower effect quality tiers (`IEffect` exposes `QualityTier`).
4. Switch the camera mode from Quality (2160p30) to Motion (1080p60) if Adaptive mode is enabled (FR-07).
5. Reduce the output frame rate to 30 only as the last resort. **This needs product approval because it changes the FR-08 target under load.**

The governor **never** changes the output source to Clean on its own. Only the fault policy (§7.4) can do that, and it reports the change.

### 9.5 Test matrix (P8 and the release gate)
| Game API | Exclusive FS | Borderless FS | Notes |
|---|---|---|---|
| D3D11 title | ✓ | ✓ | |
| D3D12 title | — (FS is flip-model) | ✓ | |
| Vulkan title | ✓ | ✓ | |
| Anti-cheat title (EAC/BattlEye) | ✓ | ✓ | Verify nothing is flagged, and that the hotkey works when the game runs elevated |

Measured: output fps and jitter, game fps delta with Danji Cam on/off, hotkey latency.

## 10. Error handling and recovery

- Error type: `danji::Error { ErrorCode code; std::string message; std::source_location where; }` returned through `Result<T> = std::expected<T, Error>` at subsystem boundaries. Exceptions do not cross subsystem boundaries. COM `HRESULT`s are converted at the edge.
- **Camera lost:** output repeats the last frame for ≤ 1 s, then shows a "camera unavailable" frame. Capture retries on device arrival (`RegisterDeviceNotification` / CM notifications).
- **GPU device removed:** the pipeline stops the render loop, recreates the device and pooled resources, and re-registers interop. The virtual camera source keeps emitting its last frame or offline frame meanwhile, so consumers stay connected.
- **App exit or crash:** the vcam source detects the missing heartbeat and emits the offline frame.
- **Tracking failure:** degraded results, effects fade, output continues.

## 11. Configuration and persistence
- `%APPDATA%\DanjiCam\settings.json` (app), `presets/*.danjipreset` (layer stack, mappings, asset references), `assets/` (imported copies).
- Schema-versioned JSON with migration functions. Invalid files are rejected with an error that names the field. They are never partially applied.

## 12. Testing strategy (ADR-0013)
| Level | Tooling | Runs in CI |
|---|---|---|
| Unit (core, gesture, router, state machines, serialization) | GoogleTest | Yes |
| GPU (shaders, conversion, compositor golden images) | GoogleTest + D3D11 **WARP** adapter, tolerance-based image compare | Yes |
| Tracking accuracy | Recorded clips + reference annotations | Self-hosted GPU runner or manual |
| Integration (synthetic camera → pipeline → capture sink) | GoogleTest | Yes |
| Virtual camera and Discord | Manual or self-hosted script; Frame Server is not available on hosted CI runners | No (release gate) |
| Gaming matrix | Manual checklist §9.5 | No (release gate) |

## 13. Security and privacy
- No network access by default (FR-16). CI checks that no networking libraries are linked into engine targets.
- The vcam DLL runs as LocalService inside the Frame Server. It must be minimal, must validate every field read from shared memory (bounds, version, sizes), and must never trust the producer. A malicious or buggy producer must not be able to crash the Frame Server.
- Imported assets are decoded with WIC under size limits. User HLSL is not accepted in v1 (Q-07).

## 14. Ownership and collaboration

| Area | Owner | Interface boundary |
|---|---|---|
| Core, GPU, Capture, Tracking, Gesture, Compositor, Output, VCam, App, build and CI, integration | Claude (lead engineer) | `include/danji/*` |
| VFX effects and effect HLSL, particle system, effect library, Studio UI, effect editor | Antigravity | `include/danji/vfx/effect.h`, `app::EngineController` |

Changes to `include/danji/**` require an ADR or API doc update and review by both owners. Work happens on isolated branches and worktrees, and merges through reviewed pull requests into `develop`.

Process details: [GIT_WORKFLOW.md](development/GIT_WORKFLOW.md) (branches, worktrees, merge strategy), [AGENT_OWNERSHIP.md](development/AGENT_OWNERSHIP.md) (path-level ownership and coordination rules), and [INTEGRATION_GUIDE.md](development/INTEGRATION_GUIDE.md) (PR review, merge, conflict resolution, releases).
