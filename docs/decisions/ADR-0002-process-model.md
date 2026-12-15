# ADR-0002: Process model
- Status: Accepted (2026-12-15)
- Date: 2026-12-15
- Requirements: FR-01, FR-05, FR-14

## Context
The Windows virtual camera media source is a COM DLL that the Windows Camera Frame Server loads (LocalService, Session 0), and camera-consuming apps also load it in-process. The UI, capture, tracking and compositing all need efficient GPU sharing.

## Decision
- `danjicam.exe` hosts the Qt UI and the engine in one process with one D3D11 device.
- `danjicam_vcam.dll` is a minimal media source that contains only the frame transport reader and sample emission. It has no Qt, ML or engine dependencies.

## Alternatives
- *Engine in a separate headless process from the UI.* Gives better isolation from UI crashes, but adds a second cross-process GPU boundary. Deferred. The engine is a library, so it can be split out later.
- *Engine inside the vcam DLL (rendering inside the Frame Server).* Rejected: it would run tracking and ML as LocalService in Session 0 and could not reach the user's camera settings or UI. One crash would take down the camera stack for every app.

## Consequences
There is exactly one hard cross-process boundary (the vcam transport, ADR-0005). The vcam DLL must be extremely robust (RISKS R-13).
