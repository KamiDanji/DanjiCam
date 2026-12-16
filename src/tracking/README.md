# src/tracking

Inference runtime adapter and the body, face, hand, expression and segmentation pipelines.
Owner: Claude. Decisions: ADR-0006 (runtime) and ADR-0007 (models; gated on P6). Plan:
`docs/M2_PLAN.md`.

| File | Role |
|---|---|
| `inference_runtime.{h,cpp}` | Windows ML backend (private). Uses TensorRT-RTX from the Windows ML catalog, then DirectML, then the CPU provider (tests). CPU fallback is disabled on GPU providers. Model inputs reach the provider on the GPU through a shared texture and the input fence (P5b). Outputs come back to the CPU, or stay on the GPU in two alternating shared textures signalled on the output fence. |
| `detection`, `roi`, `landmarks`, `smoothing` | Set-A decoders (M2.3a): SSD decoding and NMS, MediaPipe's crop rules, landmark projection, head pose, blendshapes, One-Euro smoothing. |
| `tracking_engine.cpp` | `createTrackingEngine` (M2.4): the tracking thread, the hand-off with the output thread, decoding into `TrackingResult`, smoothing and status. |
| `tracker.{h,cpp}` | The cascade's scheduling: which crops run next, from what the last run found. Pure CPU. |
| `matte.{h,cpp}` | The person matte (R8) from the segmenter's GPU-resident logits. Shader: `resources/shaders/tracking/matte.hlsl`. |
| `preprocess.{h,cpp}` | The D3D11 compute dispatch that writes a model input from a rotated crop (`roi.h`). Shader: `resources/shaders/tracking/preprocess.hlsl`. |

## Runtime dependencies

`CMakeLists.txt` fetches Windows ML 2.6.93 and the `models-v1` release, both pinned by SHA-256.
`danji_deploy_tracking_runtime(<target>)` copies the following next to an executable:
- `onnxruntime.dll`, `DirectML.dll` and `Microsoft.Windows.AI.MachineLearning.dll`;
- the models, into `models/`.

The DLLs are delay-loaded and loaded explicitly from the executable's folder. System32
has an older `onnxruntime.dll`, so a missing runtime is reported as an error rather than
picked up from there.

## Tensor layout

Each model input is an `R32_FLOAT` texture used as a flat array of 64 floats per row
(256 bytes). Element `i` of the NHWC tensor sits at texel `(i % 64, i / 64)`. With 256-byte
rows, the copy into the provider's linear buffer is one dense, aligned copy for any model size.
