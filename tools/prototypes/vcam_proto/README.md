# Virtual camera prototype (P3 transport, P4 Discord)

Throwaway feasibility prototype for risks P3 and P4 (`docs/RISKS_AND_PROTOTYPES.md`).
A Windows 11 `MFCreateVirtualCamera` software camera, fed by our own media
source, which receives frames from a separate producer process through a
shared-memory transport. Not production code: it does not follow the engine's
subsystem rules and will be replaced by `src/vcam`. Reports:
`docs/prototypes/P3.md`, `docs/prototypes/P4.md`.

| File / target | What it is |
|---|---|
| `transport_protocol.h` | The transport contract shared by both sides (candidate for `src/vcam/transport_protocol.h`). |
| `danji_vcam_source.dll` | COM media source (activator → `IMFMediaSourceEx` → one `IMFMediaStream2`) running in Frame Server (svchost, LocalService, session 0). Opens the producer's section, tells it the negotiated format, delivers each published frame, and shows a dark offline frame when the producer is gone. Offers NV12 and RGB32 at 1080p60, 1080p30 and 720p30. |
| `danji_vcam_producer.exe` | The "app": creates the transport and the "Danji Cam" camera, renders a test pattern in the negotiated format at its rate, prints transport stats. `--seconds N`, `--stats S`, `--lifetime session|system`, `--no-camera`, `--remove` (removes a System-lifetime camera). |
| `danji_vcam_probe.exe` | Opens "Danji Cam" like a camera app and reports fps, interval percentiles, drops (frame counter), end-to-end latency (producer stamp) and offline frames. `--type N`, `--seconds S`. |

The test pattern carries two rows of 32 blocks in the top-left corner: the
frame number and the producer's publish time (10 us units). Offline frames
carry neither.

Logs: the source writes to the Application event log (provider
`DanjiCamProto`, readable unelevated); producer and probe also append to
`C:\ProgramData\DanjiCam\prototypes\p4_vcam.log`.

```powershell
Get-WinEvent -LogName Application -MaxEvents 500 |
  Where-Object ProviderName -eq DanjiCamProto |
  ForEach-Object { $_.Properties[0].Value }
```

## One-time registration (Administrator)

The Frame Server only reads machine-wide COM registrations, so the source must
be registered from an elevated terminal. Register a *copy*: the service keeps
the DLL loaded, which would otherwise block rebuilds.

```powershell
$bin = 'C:\ProgramData\DanjiCam\prototypes\bin'
New-Item -ItemType Directory -Force $bin | Out-Null
Copy-Item out\build\windows-msvc-debug\tools\prototypes\vcam_proto\danji_vcam_source.dll $bin -Force
regsvr32 /s "$bin\danji_vcam_source.dll"
```

To update the DLL: `Stop-Service FrameServer, FrameServerMonitor -Force`
(elevated), then copy again. To remove: `danji_vcam_producer --remove` (if a
System-lifetime camera was created), then `regsvr32 /u "$bin\danji_vcam_source.dll"`.

## Tests

1. Streaming: `danji_vcam_producer --seconds 120`, then
   `danji_vcam_probe --type 0 --seconds 30` (also `--type 3`, `--type 2`).
   Expect the producer to log `negotiated: ...` for each, 0 dropped.
2. Offline and recovery: `danji_vcam_producer --lifetime system`, start the
   probe for 30 s, kill the producer, restart it. Expect offline frames, then
   live frames again, and no probe error. (With Session lifetime the camera
   disappears with the producer and the client gets
   `MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED`.)
3. Soak: producer `--lifetime system --stats 60 --seconds 1880`, probe
   `--type 0 --seconds 1800`.
4. Discord (P4): select "Danji Cam" in Voice & Video, toggle the preview,
   join a call.
