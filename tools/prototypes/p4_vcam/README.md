# P4 prototype — virtual camera + Discord

Throwaway feasibility prototype for risk P4 (`docs/RISKS_AND_PROTOTYPES.md`):
can a Windows 11 `MFCreateVirtualCamera` software camera, fed by our own media
source, be selected and streamed by Discord? Not production code: it does not
follow the engine's subsystem rules and will be replaced by `src/vcam`.

| Target | What it is |
|---|---|
| `danji_vcam_source.dll` | COM media source (activator → `IMFMediaSourceEx` → one `IMFMediaStream2`). Runs inside the Frame Server service as LocalService. Generates a test pattern: colour bars, a moving white bar, and the frame counter as 32 black/white blocks in the top-left corner. Offers NV12 and RGB32 at 1080p60, 1080p30 and 720p30. |
| `danji_vcam_producer.exe` | Creates the session-lifetime, current-user virtual camera "Danji Cam" and keeps it alive until Enter (or `--seconds N`). |
| `danji_vcam_probe.exe` | Opens "Danji Cam" as a camera client, lists offered types, reads frames for `--seconds S` (default 10) of type `--type N` (default 0), and reports fps, interval percentiles and dropped frames (decoded from the counter). |

Logs: `C:\ProgramData\DanjiCam\prototypes\p4_vcam_source.log` (the source,
inside Frame Server) and `p4_vcam.log` (producer and probe) in the same folder.

## One-time registration (Administrator)

The Frame Server only reads machine-wide COM registrations, so the source must
be registered from an elevated terminal. Register a *copy*: the service keeps
the DLL loaded, which would otherwise block rebuilds.

```powershell
$bin = 'C:\ProgramData\DanjiCam\prototypes\bin'
New-Item -ItemType Directory -Force $bin | Out-Null
Copy-Item out\build\windows-msvc-debug\tools\prototypes\p4_vcam\danji_vcam_source.dll $bin -Force
regsvr32 /s "$bin\danji_vcam_source.dll"
```

To update the DLL later: `Restart-Service FrameServer -Force` (elevated), copy again.
To remove: `regsvr32 /u "$bin\danji_vcam_source.dll"`.

## Test procedure

1. Start `danji_vcam_producer.exe` (normal user) and leave it running.
2. `danji_vcam_probe.exe --type 0 --seconds 30`: expect ~60 fps, 0 dropped.
3. Discord → User Settings → Voice & Video → Camera: select **Danji Cam**;
   the preview shows the moving bar.
4. Turn video preview off and on 10 times; it must recover every time.
5. Join a call with a second account and enable the camera for 5 minutes.
6. Record the negotiated format from the log (`stream start ...` lines).
7. Press Enter in the producer; "Danji Cam" disappears from the list.

Results go to `docs/prototypes/P4.md`.
