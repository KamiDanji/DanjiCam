# ADR-0005: Native virtual camera via MFCreateVirtualCamera
- Status: **Proposed — gated on P3 (transport)**. P4 (Discord) passed 2026-12-15, see `docs/prototypes/P4.md`. Not committed.
- Date: 2026-12-15
- Requirements: FR-14, FR-15, FR-08, FR-01

## Context
FR-14 requires a native virtual camera, and FR-15 requires Discord compatibility. Windows 11 (build 22000+) provides `MFCreateVirtualCamera`, which registers a custom media source with the Frame Server. That source runs as LocalService in Session 0 and must be registered in HKLM.

## Proposed decision
- Implement `danjicam_vcam.dll` as an MF custom media source. Register it in HKLM through the installer (admin, Q-09). Create the camera with `MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, <lifetime>, MFVirtualCameraAccess_CurrentUser or AllUsers, L"Danji Cam", ...)`.
- Media types: 1080p60 NV12 (primary), plus 1080p30 and 720p30 (Q-08).
- Transport: chosen by P3 (shared D3D11 texture + fence vs CPU shared-memory ring), with a versioned protocol header shared by both binaries.
- When the producer is absent, the source emits an "offline" frame instead of failing.

## Consequences if accepted
- Minimum OS becomes Windows 11 (Q-02).
- The installer needs admin rights.
- The vcam DLL is security-sensitive and needs fuzzing of its transport reader.

## Contingency (requires owner approval, not part of this ADR)
A clean-room DirectShow virtual source filter, if P4 shows Discord cannot use MF virtual cameras. OBS's implementation is GPL and must not be reused.
