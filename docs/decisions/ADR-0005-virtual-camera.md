# ADR-0005: Native virtual camera via MFCreateVirtualCamera
- Status: **Proposed — gates passed, awaiting owner acceptance.** P4 (Discord) and P3 (transport) passed 2026-12-15: `docs/prototypes/P4.md`, `docs/prototypes/P3.md`.
- Date: 2026-12-15
- Requirements: FR-14, FR-15, FR-08, FR-01

## Context
FR-14 requires a native virtual camera, and FR-15 requires Discord compatibility. Windows 11 (build 22000+) provides `MFCreateVirtualCamera`, which registers a custom media source with the Frame Server. That source runs as LocalService in Session 0 and must be registered in HKLM.

## Proposed decision
- Implement `danjicam_vcam.dll` as an MF custom media source. Register it in HKLM through the installer (admin, Q-09). Create the camera with `MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_System, MFVirtualCameraAccess_CurrentUser, L"Danji Cam", ...)`. System lifetime is required: with Session lifetime the camera disappears with the app and clients fail instead of showing the offline frame (P3).
- Media types: 1080p60 NV12 (primary), plus 1080p30 and 720p30 (Q-08).
- Transport (P3): a CPU shared-memory NV12 ring in the user's session (`Local\DanjiCamTransport.v1` + frame-ready event, DACL granting LocalService), opened by the source as `Session\<id>\...`. The source reports the negotiated format; the app renders it; delivery is driven by the app's frames. Versioned protocol header shared by both binaries. 30 min at 1080p60: 0 drops, ~0.6 ms transport latency. A shared-texture path is deferred: Frame Server did not offer the source a D3D11 device.
- The source never renders per request and paces itself to the producer (P4 findings 3 and 4).
- When the producer is absent, the source emits an "offline" frame instead of failing.

## Consequences if accepted
- Minimum OS becomes Windows 11 (Q-02).
- The installer needs admin rights.
- The vcam DLL is security-sensitive and needs fuzzing of its transport reader.

## Contingency (requires owner approval, not part of this ADR)
A clean-room DirectShow virtual source filter, if P4 shows Discord cannot use MF virtual cameras. OBS's implementation is GPL and must not be reused.
