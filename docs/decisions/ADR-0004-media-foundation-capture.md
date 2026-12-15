# ADR-0004: Media Foundation Source Reader for camera capture
- Status: **Proposed — P1 passed (2026-12-15), awaiting owner acceptance.** See `docs/prototypes/P1.md`.
- Date: 2026-12-15
- Requirements: FR-06, FR-07

## Context
The Brio 4K delivers its 2160p30 and 1080p60 modes as MJPEG over UVC. We need GPU-resident frames with accurate timestamps, camera control, and mode switching.

## Decision
Use `IMFSourceReader` in async mode on the camera's `IMFMediaSource`, D3D11-aware through `IMFDXGIDeviceManager` on the engine device. Camera controls come through `IAMCameraControl` / `IAMVideoProcAmp` (and `IKsControl` for extension units where needed). The decode path (P1): capture the **NV12 types that Windows Frame Server decodes from the camera's MJPEG** (3840×2160@30 and 1920×1080@60 on the Brio). No in-process MJPEG decoder. That costs Frame Server about 0.42 cores at 2160p30 and 0.18 at 1080p60, the same as libjpeg-turbo, which is not adopted (fallback only). The source reader with an NV12 output type selects these types itself and inserts no transform.
- Capture owns exposure management: the Brio's auto exposure lowers 60 fps modes to 15–40 fps in room light, and turning auto-exposure priority off does not prevent it. A "prefer frame rate" mode caps exposure at the frame period (manual exposure plus gain), and capture reports when the delivered rate falls below the mode's rate.

## Alternatives
- *IMFCaptureEngine*: higher level, but built around preview and record sinks rather than an offscreen GPU pipeline.
- *DirectShow*: legacy, no D3D11 integration.
- *WinRT MediaCapture / MediaFrameReader*: viable, but adds the C++/WinRT projection and has more overhead. It remains a fallback if Frame Server sharing requires it.

## Consequences
We own the color conversion (NV12/YUY2 → RGB) in HLSL and the NV12 upload (12.4 MB per frame at 2160p, budgeted in P2). MJPEG decode cost (R-03) is retired by P1. Low-light frame-rate loss is handled by exposure management.
