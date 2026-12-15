# Danji Cam — Subsystem Interface Reference

The contracts live in `include/danji/<subsystem>/`. This folder explains semantics, threading and ownership that the type signatures alone cannot express. A change to any contract header must update its page here and goes through review by both owners (ARCHITECTURE §14).

Every public header is compiled on its own in each build (`danji_header_check`, MSVC `/W4 /WX /permissive-`, C++23). Implemented in M0: core primitives, `GpuDevice`, `TexturePool` and `OutputRouter`, all with tests.

| Subsystem | Header(s) | Page | Owner | Status |
|---|---|---|---|---|
| Core | `core/types.h`, `bounded_queue.h`, `latest_value.h`, `log.h`, `subscription.h` | [core.md](core.md) | Claude | Implemented (M0) |
| GPU | `gpu/gpu_frame.h`, `gpu_device.h`, `texture_pool.h` | [gpu.md](gpu.md) | Claude | Implemented (M0); ColorConverter, views, CpuNv12Frame (M1) |
| Capture | `capture/camera_source.h` | [capture.md](capture.md) | Claude | Draft |
| Tracking | `tracking/tracking_types.h`, `tracking/tracking_engine.h` | [tracking.md](tracking.md) | Claude | Draft (runtime pending P5/P6) |
| Gesture | `gesture/gesture.h` | [gesture.md](gesture.md) | Claude | Draft |
| VFX | `vfx/effect.h` | [vfx.md](vfx.md) | Antigravity | Draft (for Antigravity review) |
| Compositor | `compositor/compositor.h` | [compositor.md](compositor.md) | Claude | Draft |
| Output | `output/output.h` | [output.md](output.md) | Claude | Router implemented (M0); vcam sink pending P3/P4 |
| App / UI boundary | `app/engine_controller.h` | [app.md](app.md) | Claude ↔ Antigravity | Rev 2 (issue #3); preview provisional pending P7 |

Global rules:
- Fallible boundary calls return `danji::Result<T>`. No exceptions cross boundaries (ADR-0014).
- GPU frames are `gpu::GpuFramePtr` (shared, pooled, read-only for consumers). Never hold them longer than one frame.
- All times are `danji::Timestamp` (steady_clock).
- Callbacks invoked on engine threads must not block.
