# app — `include/danji/app/engine_controller.h`

`EngineController` is the only engine API used by the Qt UI (ADR-0008). It is owned by Claude, and Antigravity is its primary consumer and co-reviewer. Revision 2 implements issue #3.

## Creating the engine: `include/danji/app/engine.h` (M1.3)
`createEngine(std::unique_ptr<gpu::GpuDevice>, EngineOptions)` returns the real `EngineController`. It does the following:
- builds the output thread (`OutputEngine`) and the preview (`PreviewSink`) on the device;
- opens the first real camera (a Logitech one if present) in its default mode: the output size at the output rate (1080p60), otherwise the output size, otherwise the fastest mode no taller than the output;
- turns on `PreferFrameRate` (`EngineOptions::preferFrameRate`).

A missing or busy camera is not an error. The output shows the "camera unavailable" frame, and the engine handles recovery:
- a camera that arrives (hot-plug) is opened;
- an unplugged camera reports `Lost`, and is reopened in the same mode when it comes back;
- a camera held by another app (`Busy`) is retried every 3 s.

`EngineOptions`:
- `syntheticCamera` lists "Danji Synthetic Camera". The app turns it on in Debug builds, or with `--test-camera`.
- `realCameras = false` lists only the synthetic camera (tests).
- Tracking in the Studio (M2.6):
  - `latestTracking()` returns the newest `TrackingResult`, or null while tracking is off, loading or has no result yet. It is an O(1) pointer copy that never blocks. Call it once per UI frame and do nothing when the pointer is unchanged; results arrive at about 30 Hz. Coordinates and conventions: `docs/api/tracking.md`. Hand points are in the unmirrored camera image, so a mirrored preview must flip x. `segmentation` lives on the engine's device; the UI must not use it.
  - `onGestureEvent(callback)` reports every Begin and End event (not Hold), whether or not a mapping uses it. Callbacks run on the engine's control thread and must not block: post to the UI thread.
  - Both have default implementations in `EngineController` (null, and an empty subscription), so a controller without tracking need not override them.
  - With `EngineStatus::tracking` (provider, latency), this is everything `StudioViewModel::applyTrackingSnapshot` needs.
- Gestures (M2.5): `availableGestures()` returns the built-in catalog. Mappings set with `setGestureMappings` are applied by the engine (`docs/api/gesture.md`, In the engine).
- `tracking` (default on) builds the tracking engine (M2.4) and feeds it from the output thread. It stays off on a software adapter. `EngineStatus::tracking` reports its state, provider, rate and latency (`docs/api/tracking.md`); `state` is `Off` when there is no tracking engine.

`apps/danjicam` uses the real engine. `--synthetic` keeps the UI's `SyntheticEngineController`.

What M1 does not have yet:
- `setEmergencyHotkey` and `captureBackgroundPlate` return `Unsupported`, and `emergencyHotkeyRegistered` is false. The hotkey arrives in M4.
- `availableGestures()` is empty (M2).
- Effects (M3): `setLayerStack` and the gesture actions (toggle layer, set a parameter) reach the output on the next frame; new effects are prepared first on the control thread (shader compilation), so a newly added layer appears once it is ready. `triggerEffect` reaches the layer's effect on the next frame. Disappearance (M3.4): `captureBackgroundPlate()` always succeeds and takes the plate from the next Processed frame (step out of view first; while Clean is selected it waits); `status().hasBackgroundPlate` turns true when it is taken. `requestDisappear()` without a plate is ignored. `status().presence` follows the dissolve; the state survives Ctrl+Alt+0 toggles. See `docs/api/compositor.md`.
- The layer stack and gesture mappings are stored and published, so the UI works against them.
- `outputFault` follows the Processed path (`Degraded`, `Latched`; `None` while Clean is selected). `gpuFrameMs` is 0 (M5).

## Threading and callbacks
- The engine runs every camera call (`cameras`, `selectCamera`, modes, controls) on its control thread, and the caller waits for the result. Media Foundation therefore sees one MTA thread, whatever the caller's apartment. `status()` returns the last snapshot, refreshed every 250 ms or after a change. `onStatusChanged` fires at the same cadence.
- Thread-safe. Commands are queued to the engine, and queries return snapshots.
- Callbacks (`onStatusChanged`, `onLayerStackChanged`) run on an engine thread. The UI marshals them to the GUI thread (`QMetaObject::invokeMethod`, queued connection).
- Both return a `danji::Subscription` (core.md). Destroying it, for example in a `QObject` destructor, guarantees the callback is not running and never runs again, so teardown cannot hit a use-after-free. Cancelling from inside the callback is allowed and does not deadlock.

## Camera (FR-06, FR-07)
- `cameras`, `selectCamera`, `cameraModes` and `setCameraMode` drive the mode picker.
- `cameraControlRange`, `cameraControl` and `setCameraControl` drive the controls panel. A `nullopt` range means the camera does not support that control. Exposure and white balance are locked by setting `ExposureAuto`/`WhiteBalanceAuto` to 0. Do this before capturing the background plate.
- The UI never touches `ICameraSource` directly.
- The synthetic test camera (`SyntheticCameraSource`, M1) appears in `cameras()` as "Danji Synthetic Camera" when the developer setting `engine.syntheticCamera` is on. The default is on in Debug builds and off in Release. UI work can use it without a Brio.

## Output and the emergency toggle (FR-20, EM-01..04)
- `setOutputSource` is the UI path of the emergency toggle. The hotkey path calls `OutputRouter` directly, so it never depends on the UI thread.
- `EngineStatus` has three output fields: `requestedSource` (the user's choice), `effectiveSource` (what is emitted) and `outputFault`.
  - The UI must always show `effectiveSource`.
  - `outputFault` separates automatic fallback (`Degraded`, `Latched`, ARCHITECTURE §7.4) from the user's emergency choice. These must never be presented as the same thing.
  - Selecting Processed clears a `Latched` fault.
- `emergencyHotkey`, `emergencyHotkeyRegistered` and `emergencyHotkeyDisplay` report the hotkey. When registration fails because another app owns the combination, the UI warns and offers a rebind through `setEmergencyHotkey`. If the rebind also fails (`DeviceBusy`), the previous binding stays active. The engine never changes the binding on its own (ADR-0011).

## Effects and layers (FR-11, FR-13)
- `availableEffects()` lists `vfx::EffectDescriptor`s for the Effect Library without creating GPU resources.
- `layerStack()` returns the current stack, which is used to load persisted layers at startup.
- `onLayerStackChanged` fires for every change, whatever its source: UI, gesture actions (`ToggleLayer`, `SetLayerParam`, `SwitchPreset`) or preset loads. The UI should treat the engine's stack as the source of truth, and re-render from the callback instead of mirroring its own edits.
- `triggerEffect(layerId)` behaves exactly like the `TriggerEffect` gesture action.

## Gestures (FR-10)
- `availableGestures()` returns the recognizer's catalog (`gesture::GestureDescriptor`).
- `gestureMappings()` and `setGestureMappings()` read and replace the user's mappings. The emergency toggle is not a mappable action (Q-05).

## Disappearance (FR-12)
- `requestDisappear` / `requestReappear` latch requests in the compositor.
- `captureBackgroundPlate` and `clearBackgroundPlate` are marshalled to the compose thread.
- `EngineStatus::presence` and `hasBackgroundPlate` report the state.

## Live preview: provisional until P7
The preview shows the post-router output, which is what the virtual camera emits.

- The engine renders it into `kPreviewSlots` (3) shared textures and signals a shared `ID3D11Fence`.
- **Format:** `PreviewSurface::format` is `RGBA8_sRGB` (`DXGI_FORMAT_R8G8B8A8_UNORM_SRGB`). It is copy-compatible with `QQuickRhiItem`'s `RGBA8` buffer (same `R8G8B8A8_TYPELESS` family), and the bytes are sRGB-encoded for display. BGRA8 is not used because `QQuickRhiItem` has no BGRA format, and `CopyResource` across format families is dropped silently (#22). The UI must check that its destination's size and format family match before copying.
- **Once per `generation`:** the UI calls `previewSurface()` and opens the NT handles on its own D3D11 device (`ID3D11Device1::OpenSharedResource1`, `ID3D11Device5::OpenSharedFence`). The handles are engine-owned. The UI must not close them, and reopens when `generation` changes (device loss or resize).
- **Each UI frame** (from `QQuickRhiItem` render/sync):
  1. call `latestPreviewFrame()`;
  2. if `generation` matches, GPU-wait for `fenceValue` (`ID3D11DeviceContext4::Wait`);
  3. copy `textures[slot]` into the UI's own texture straight away.
  
  The engine does not rewrite a slot until 2 newer frames have been published, which leaves at least about 33 ms at 60 fps for the copy.
- `setPreviewEnabled(false)` stops preview rendering, for example while minimized during gaming (FR-17). Virtual camera output is unaffected.
- P7 decides whether this stays as is or moves to a native child swap chain. If it changes, this section and the header change with it.

## Planned
- Custom asset import (`importAsset`, `assets`, `removeAsset`) arrives with the asset library (M5) and will be specified together with Antigravity.

## Virtual camera (M4.3)
- **`EngineOptions::virtualCamera`** (default true):
  - the pipeline adds a `VirtualCameraSink` to the output engine;
  - on its control thread it creates the "Danji Cam" camera (`vcam::VirtualCamera`);
  - not installed is not an error: the engine runs on.
  - Tests set it to false.
- **`EngineStatus`:**
  - `virtualCamera` (`VirtualCameraState`: `Off`, `NotInstalled`, `Busy`, `Idle`, `Streaming`, `Error`);
  - `virtualCameraFormat` (for example "NV12 1920x1080 at 60 fps" while streaming);
  - `lastVirtualCameraError`;
  - `virtualCameraConnected` equals `virtualCamera == Streaming`.
- **Shutdown order:** the output engine stops, then is destroyed before the sink. The camera handle is released on the control thread; the camera stays listed.

