# ADR-0004: Media Foundation Source Reader for camera capture
- Status: Proposed — gated on P1 for the MJPEG decode path
- Date: 2026-12-15
- Requirements: FR-06, FR-07

## Context
The Brio 4K delivers its 2160p30 and 1080p60 modes as MJPEG over UVC. We need GPU-resident frames with accurate timestamps, camera control, and mode switching.

## Decision
Use `IMFSourceReader` in async mode on the camera's `IMFMediaSource`, D3D11-aware through `IMFDXGIDeviceManager` on the engine device. Camera controls come through `IAMCameraControl` / `IAMVideoProcAmp` (and `IKsControl` for extension units where needed). The decode path (MF MJPEG MFT vs libjpeg-turbo vs hardware) is chosen by P1.

## Alternatives
- *IMFCaptureEngine*: higher level, but built around preview and record sinks rather than an offscreen GPU pipeline.
- *DirectShow*: legacy, no D3D11 integration.
- *WinRT MediaCapture / MediaFrameReader*: viable, but adds the C++/WinRT projection and has more overhead. It remains a fallback if Frame Server sharing requires it.

## Consequences
We own the color conversion (NV12/YUY2 → RGB) in HLSL. MJPEG decode cost is a tracked risk (R-03).
