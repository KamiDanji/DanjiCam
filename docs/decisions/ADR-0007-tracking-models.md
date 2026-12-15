# ADR-0007: Do not embed the MediaPipe framework; select models by bake-off
- Status: **Proposed — gated on P6**. Not committed.
- Date: 2026-12-15
- Requirements: FR-09, FR-12, FR-04

## Context
The MediaPipe framework builds with Bazel (it conflicts with FR-04), its Windows support is experimental, and its GPU path is OpenGL ES or Metal with no D3D path. Its models (pose, face + blendshapes, hands, segmentation) are high quality and Apache-2.0 licensed (model cards to verify).

## Proposed decision
- Do not link the MediaPipe framework.
- Use models as ONNX through ORT (ADR-0006), with pre- and post-processing reimplemented in C++/HLSL.
- Bake-off P6: (A) MediaPipe model set converted to ONNX vs (B) RTMW whole-body + MediaPipe face/blendshapes, plus segmentation candidates (MediaPipe Multiclass, MODNet, PP-HumanSeg).
- All models map into canonical `danji::tracking` types (`include/danji/tracking/tracking_types.h`), so the choice stays local.

## Rejected
YOLO-pose (AGPL), OpenPose (non-commercial), RobustVideoMatting (GPL-3.0).
