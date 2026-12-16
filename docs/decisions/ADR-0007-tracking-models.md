# ADR-0007: Do not embed the MediaPipe framework; use MediaPipe's models as ONNX (set A)
- Status: **Accepted** (owner, 2026-12-16), at the close of M2.
- Date: 2026-12-15, accepted 2026-12-16
- Requirements: FR-09, FR-12, FR-04

## Context
The MediaPipe framework builds with Bazel (it conflicts with FR-04), its Windows support is experimental, and its GPU path is OpenGL ES or Metal with no D3D path. Its models (pose, face + blendshapes, hands, segmentation) are high quality and Apache-2.0 licensed (model cards to verify).

## Decision (as proposed)
- Do not link the MediaPipe framework.
- Use models as ONNX through ORT (ADR-0006), with pre- and post-processing reimplemented in C++/HLSL.
- Bake-off P6: (A) MediaPipe model set converted to ONNX vs (B) RTMW whole-body + MediaPipe face/blendshapes, plus segmentation candidates (MediaPipe Multiclass, MODNet, PP-HumanSeg).
- All models map into canonical `danji::tracking` types (`include/danji/tracking/tracking_types.h`), so the choice stays local.

## Rejected
YOLO-pose (AGPL), OpenPose (non-commercial), RobustVideoMatting (GPL-3.0).

## Outcome (2026-12-16)
- **Set A is used:** MediaPipe's face detector, face landmarks and blendshapes, pose detector and landmarks, palm detector and hand landmarks, and selfie multiclass segmentation, converted to ONNX (`tools/models`, release `models-v1`). Every model is Apache-2.0.
- **Set B (RTMW whole-body) and the other segmenters were not evaluated.** Set A met every M2 requirement (below), and RTMW would add a separate pose and hand pipeline for no measured gain. They stay options behind the canonical types if a need appears.
- **P6 ran without the planned Brio clips.** The owner dropped them on 2026-12-16. The evidence is:
  - MediaPipe parity on its test images (M2.3): face 0.8 px median; pose 1.6 px; hands 2.4–5.9 px; matte IoU 0.99 and 0.95;
  - the clip pipeline (`tools/clip_eval`) on a video made from those images: face 0.4 px median against MediaPipe's video mode, hands 1.9 px, and less jitter than MediaPipe;
  - live performance on the RTX 4070: 30 Hz, about 4–13 ms inference, capture-to-result p95 38 ms (TensorRT-RTX) and 42 ms (DirectML), with no effect on the 60 fps output.
- Recording the clips later stays possible: the tools in `tools/models/README.md` (Clips) remain, and fixtures can be added to `tests/fixtures/gestures` at any time.
- The FR-09 thresholds are recorded in `docs/PRD.md`.

