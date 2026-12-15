# capture — `include/danji/capture/camera_source.h`

- `ICameraSource` is one opened device. Implementations: `MfCameraSource` (M1) and `SyntheticCameraSource` (tests, M0/M1).
- Enumeration is a free function (M1): `Result<std::vector<CameraDeviceInfo>> enumerateCameras()`.
- `start()` delivers frames to `FrameCallback` on the capture thread. The callback must be non-blocking. The pipeline pushes into a `BoundedQueue(2)`.
- `switchMode()` keeps consumers attached. Output holds the last frame during the switch (FR-07).
- `setControl()` supports exposure and white-balance locks, which the background plate needs (FR-12).
- Status transitions: `Stopped → Starting → Running`, and `Running → Lost` (unplug) or `Busy` (held elsewhere) or `Error`. The output stays alive in all of them (ARCHITECTURE §10).
- Brio detection: USB VID `0x046D`. The product ID list is recorded after P1.
