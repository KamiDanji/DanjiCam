# M4 — Virtual camera output (plan, approved 2026-12-16)

Goal: "Danji Cam" appears as a camera in Discord (and any Media Foundation or DirectShow-bridged
app) and shows the engine's output: Processed or Clean, as the router selects, at 1080p60. When the
app is closed the camera stays listed and shows an "offline" frame instead of failing. This covers
FR-14, FR-15 and the virtual-camera half of EM (the emergency toggle already switches the router
output that this camera receives). Inputs: ADR-0005 (accepted), P3 (transport, 30 min at 1080p60
with 0 drops), P4 (Discord works) and the prototype in `tools/prototypes/vcam_proto`.

M3 (VFX) belongs to Antigravity and runs in parallel; M4 does not depend on it. The camera
receives whatever the router outputs, so effects appear in Discord as they land.

## Scope
| Step | Module | Content | PR |
|---|---|---|---|
| M4.1 | `src/vcam` (protocol, reader) | **Transport, production version.** `transport_protocol.h` moves from the prototype to `src/vcam`, with no other dependencies. The section's DACL grants the user's own SID and LocalService (P3 used interactive users). The reader, used by the source, validates every field (magic, version, size, slot, seqlock, stride, format) and copies only within bounds. Unit tests, plus a fuzz-style test that throws random and adversarial control blocks at the reader (ARCHITECTURE §10). | 1 |
| M4.2 | `src/vcam` (`danjicam_vcam.dll`) | **Media source DLL.** The prototype source rewritten to project rules: activator, `IMFMediaSourceEx`, one `IMFMediaStream2`, `IKsControl`, `IMFGetService`. Media types NV12 1080p60 (first), 1080p30 and 720p30 (Q-08), plus RGB32 for clients that need it. It paces itself to the app's frames, repeats the newest frame after 2 periods, and shows a branded offline frame when the app's heartbeat is older than 500 ms. It only copies, never renders (P4 findings 3 and 4). Logs go to the Application event log. No Qt, engine, GPU or ML code. | 1 |
| M4.3 | `src/output` (`VirtualCameraSink`) | **The producer in the engine.** An `IVideoSink` on the output thread: the router's frame is converted on the GPU to the negotiated format (NV12, scaled for 720p), copied into a ring of 3 staging textures, and read back one or two frames later without stalling (no `Map` wait). A writer publishes it to the transport. The sink creates the section and the System-lifetime camera (`MFCreateVirtualCamera`), passes the session id, and reports `connected()` when a client is reading. Steady state: no allocations, no texture creation, no late ticks (the M1/M2 test, extended). | 1–2 |
| M4.4 | `src/app`, `include/danji/app` | **Pipeline and status.** The pipeline adds the sink. `EngineStatus` already has `virtualCameraConnected`; it gains a state (`NotInstalled`, `Idle`, `Streaming`, `Error`) and the negotiated format. This is coordinated with Antigravity through an issue so the Studio can say "not installed, run the installer" or "Discord is watching (1080p60)". If the source is not registered, the engine runs on without it. | 1 + UI |
| M4.5 | `tools/vcam`, `docs` | **Registration for development.** `tools/vcam/register.ps1` (elevated) copies the DLL to `C:\ProgramData\DanjiCam\vcam\`, registers it in HKLM, and can update it by stopping Frame Server. `--remove` removes the camera and the registration. The real installer is M6 (Q-09). Docs in `docs/development/`. | 1 |
| M4.6 | owner, `docs` | **Validation.** Hardware tests use a probe client (the prototype's `probe`, made a test): every media type, no drops over 60 s, offline and recovery when the app is killed and restarted, Clean/Processed switching seen by the client within one frame. A 30-minute soak. Owner checks in Discord: select the camera, join a call, press Ctrl+Alt+0, close and reopen the app. | 1 |

Not in M4: the installer and code signing (M6); a GPU shared-texture transport (deferred in
P3: Frame Server never offered the source a D3D11 device); DirectShow-only apps (ADR-0005
contingency, only if one matters).

## Decisions for the owner
1. **One-time admin step during development.** The Frame Server only reads machine-wide (HKLM)
   COM registrations, so registering the DLL needs an elevated PowerShell. You will run
   `tools/vcam/register.ps1` as Administrator once, and again when the DLL changes (it stops the
   Frame Server service briefly, which closes any open camera). **(Recommended)** Accept this
   until the M6 installer does it.
2. **The prototype camera.** If the P3/P4 prototype camera ("Danji Cam", System lifetime) is still
   registered, it will clash. M4.5's script removes it first. **(Recommended)** Let the script
   replace it.
3. **Offline frame.** The source shows a dark frame with "Danji Cam is not running" text, rendered
   once into a resource at build time. **(Recommended)** Simple branding now; Antigravity can
   provide artwork later.

## Risks
- **Frame Server keeps the DLL loaded:** rebuilding needs the service stopped (handled by the
  script). Hardware tests that need the real camera skip when it is not registered.
- **Readback cost:** about 3.1 MB per frame at 1080p60. P3 measured 0.6 ms of transport latency;
  M4.3 measures the readback against the output tick budget.
- **Security:** the DLL runs as LocalService inside a system service and reads memory written by
  a user process. Every field is untrusted (M4.1 tests); a bad producer must never crash the
  Frame Server.

## Exit criteria
- "Danji Cam" is listed in Discord and in the Windows Camera app, and shows the engine's output at
  1080p60 (and 1080p30 and 720p30 when asked).
- Ctrl+Alt+0 switches what Discord sees between Processed and Clean within one frame, with the
  camera still running.
- Closing the app shows the offline frame without an error in Discord; reopening it resumes video.
- 30 minutes at 1080p60 with 0 drops; the output keeps 0 late ticks and no per-frame allocations
  with the camera streaming and tracking on.
- The reader survives the adversarial tests; unit, GPU and hardware tests pass; docs updated
  (ARCHITECTURE §4.9, `docs/api/output.md`, `docs/api/vcam.md`, BUILDING).

## Progress
- **M4.1 transport (2026-12-16).** `danji::vcam`: protocol, writer (DACL with the user's SID,
  one producer per session, sequence numbers that survive a restart) and hardened reader (bounded
  copies, bottom-up destinations). Tests through real named objects, plus 200,000 hostile control
  blocks and concurrent rewrites; with the bounds check removed the tests crash, so they do catch
  overruns.
- **M4.2 media source (2026-12-16).** `danjicam_vcam.dll` rebuilt from the prototype to project
  rules: new CLSID, the hardened reader, the offline card, BT.709 tagging, static CRT (system DLLs
  only). In-process tests drive it as the Frame Server does. Registration and the real Frame
  Server run come with M4.3 and M4.5, when the app can feed it.
- **M4.3–M4.5 (2026-12-16).**
  - `VirtualCameraSink`: GPU conversion and a polled 3-texture readback, with nothing read back while no one watches.
  - `vcam::VirtualCamera`, created by the engine.
  - `EngineStatus::virtualCamera` state and format.
  - `tools/vcam/register.ps1` and `danji_vcam_tool`.
  - On WARP: formats, colours, 720p scaling, 30 fps decimation and consumer stop.
  - On the RTX 4070 with tracking on: 240/240 frames delivered, 0 late ticks, no output-thread allocations.
  - Next: the owner registers the source, then M4.6 (probe, Discord, soak).

