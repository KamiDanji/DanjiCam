# Architecture Decision Records

Format: one file per decision, `ADR-NNNN-title.md`, numbered sequentially and never renumbered. A superseded ADR stays in place and links to its replacement.

Statuses:
- **Proposed**: written, awaiting owner approval.
- **Proposed — gated on Pn**: cannot be accepted until prototype Pn reports.
- **Accepted** / **Superseded by ADR-xxxx** / **Rejected**.

| ADR | Title | Status |
|---|---|---|
| [0001](ADR-0001-record-architecture-decisions.md) | Record architecture decisions | Proposed |
| [0002](ADR-0002-process-model.md) | Process model: single app process + out-of-process vcam source | Proposed |
| [0003](ADR-0003-direct3d11-hlsl.md) | Direct3D 11 + HLSL SM5 as the GPU API | Proposed |
| [0004](ADR-0004-media-foundation-capture.md) | Media Foundation Source Reader for camera capture | Proposed — gated on P1 (decode path) |
| [0005](ADR-0005-virtual-camera.md) | Native virtual camera via `MFCreateVirtualCamera` | Proposed — gated on P3, P4 |
| [0006](ADR-0006-inference-runtime.md) | ONNX Runtime as inference API; EP choice deferred | Proposed — gated on P5, Q-01 |
| [0007](ADR-0007-tracking-models.md) | No MediaPipe framework; model bake-off | Proposed — gated on P6 |
| [0008](ADR-0008-qt-quick-ui-and-qt-free-engine.md) | Qt 6 Quick UI; Qt-free engine libraries | Proposed |
| [0009](ADR-0009-dependency-management.md) | vcpkg manifest + official Qt binaries | Proposed |
| [0010](ADR-0010-output-source-routing.md) | Clean/Processed selection in the OutputRouter | Proposed |
| [0011](ADR-0011-no-hooks-global-hotkeys.md) | No hooks/injection; `RegisterHotKey` for global shortcuts | Proposed |
| [0012](ADR-0012-threading-and-frame-flow.md) | Threading, bounded queues, output-clock-driven render | Proposed |
| [0013](ADR-0013-testing-strategy.md) | GoogleTest + WARP GPU tests | Proposed |
| [0014](ADR-0014-error-handling.md) | `std::expected` errors at subsystem boundaries | Proposed |
