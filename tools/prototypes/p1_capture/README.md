# P1 prototype — Brio capture modes and MJPEG decode

Throwaway feasibility prototype for risk P1 (`docs/RISKS_AND_PROTOTYPES.md`).
Report: `docs/prototypes/P1.md`. Needs the vcpkg manifest feature `prototypes`
(libjpeg-turbo), which the root CMake enables when `DANJI_BUILD_PROTOTYPES=ON`.

```text
danji_capture_probe --list
danji_capture_probe --mode 3840x2160@30 --path native|mf|mf-hw|turbo [--seconds N]
                    [--exposure auto|<log2 seconds>] [--exposure-priority 0|1]
danji_capture_probe --path idle --seconds N          # system CPU baseline
```

| Path | What it measures |
|---|---|
| `native` | An uncompressed type the device exposes (NV12/YUY2). On the Brio, NV12 at 2160p30 and 1080p60 is produced by Windows Frame Server decoding the camera's MJPEG. |
| `mf` | MJPG on the source, NV12 requested from the source reader (MF's decoder if needed). |
| `mf-hw` | As `mf`, with a D3D11 device manager and hardware transforms allowed. |
| `turbo` | Raw MJPG samples decoded in-process with libjpeg-turbo to planar YUV. |

It reports fps, sample-timestamp and arrival gaps over 2 frame intervals,
process and system-wide CPU, libjpeg-turbo decode time, and the transforms
the source reader inserted.

**Camera settings are persistent device state.** `--exposure` and
`--exposure-priority` change the camera for every app until set back:
restore with `--exposure auto --exposure-priority 1`.

Frame Server's own CPU and GPU use can be sampled unelevated:

```powershell
$fs = (Get-CimInstance Win32_Service -Filter "Name='FrameServer'").ProcessId
Get-Counter "\Process V2(svchost:$fs)\% Processor Time", "\GPU Engine(pid_${fs}_*)\Utilization Percentage"
```
