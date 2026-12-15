# capture — `include/danji/capture/camera_source.h`, `device_watcher.h`

- `ICameraSource` is one opened device.
  - `openCamera(info)` returns the Media Foundation source (ADR-0004).
  - `makeSyntheticCamera(modes)` returns a test-pattern source for tests and no-hardware runs.
  - `enumerateCameras()` lists devices and never lists the Danji Cam virtual camera, which would feed the output back into itself.
  - `enumerateCameras()` and `openCamera()` need COM initialized on the calling thread.
- Frames are `CameraFramePtr`: NV12 in **system memory**, which is how Frame Server delivers its decoded NV12 (P1).
  - `y` and `uv` planes share one `pitch`.
  - `captureTime` is the exposure time in the engine clock (QPC), taken from `MFSampleExtension_DeviceReferenceSystemTime`. It falls back to arrival time.
  - The frame keeps the Media Foundation buffer locked while it is alive, so there is no copy. Release it promptly: the camera has a small buffer pool.
  - The pipeline keeps the latest frame, and the output thread uploads it to a pooled GPU texture (M1_PLAN, ADR-0012).
- `start()` delivers frames to `FrameCallback` on the capture thread. The callback must not block.
  - `stop()` guarantees no callback runs after it returns. It is idempotent.
  - `switchMode()` restarts with the same callbacks. Consumers hold the last frame during the switch (FR-07).
- Modes: `supportedModes()` lists distinct size/rate pairs, largest then fastest first.
  - `CameraMode::encoding` is the best native encoding at that size and rate: NV12 > YUY2 > MJPEG.
  - `start()` matches on size and rate and always outputs NV12.
- Controls: `IAMCameraControl` / `IAMVideoProcAmp`.
  - `*Auto` controls are 0/1 flags of their value control.
  - `PreferFrameRate` (0/1) turns auto-exposure priority off and caps exposure at `floor(log2(1/fps))`. Manual exposure stops the Brio's own gain control (the image went black in a dim room), so the source then runs its own auto exposure about every 300 ms:
    - it measures the mean luma of a sparse 32×18 grid on every 4th frame;
    - when too dark, it lengthens exposure up to the cap, then raises gain;
    - when too bright, it lowers gain, then shortens exposure.
    
    It restores the previous exposure, priority and gain when turned off or when the source is destroyed. Settings persist in the camera for every app. In a dim room the gain reaches its maximum and the image stays dark: holding the frame rate costs light.
  - The background plate (FR-12) needs the exposure and white-balance locks.
- `deliveredFrameRate()` is measured over the last second. If it is below the mode's rate, the camera is lengthening exposure (R-03b). Suggest `PreferFrameRate`.
- Status transitions: `Stopped → Starting → Running`, and `Running →` one of:
  - `Lost`: unplugged.
  - `Busy`: the camera would not start streaming. Usually another app holds it in a different mode (Frame Server shares only the active mode). A camera left stuck by a crashed app reports the same error; replugging it clears that.
  - `Error`.

  The source does not reopen by itself. The pipeline reopens on a `DeviceWatcher` `Arrived` event for the same symbolic link. The output stays alive in every state (ARCHITECTURE §10).
- `DeviceWatcher::create(callback)` reports camera interface arrival and removal on a system thread. Destroying it waits for a callback in progress.
- Brio detection: USB VID `0x046D` (`CameraDeviceInfo::isLogitech`). The Brio 4K is PID `0x085E`.
