# tracking — `include/danji/tracking/*.h`

- **Canonical types** (`tracking_types.h`): model-independent. The body skeleton has 33 named joints (a superset convenient for both candidate model families), hands have 21 points, expressions are ARKit-style channels where unsupported channels are `nullopt`, and the segmentation matte is a GPU texture.
- Coordinates are normalized to the **source frame** (`x, y ∈ [0,1]`). Aspect correction is the consumer's responsibility.
- `ITrackingEngine`:
  - `submit()` is non-blocking and latest-wins. Frames submitted while busy replace the pending one.
  - `latest()` returns the most recent result and never waits for inference. It contends only on `LatestValue`'s O(1) pointer-copy lock (see core.md). The compositor extrapolates it to output time using `sourceCaptureTime`.
  - `configure()` lets the governor lower the rate or resolution and disable parts.
- `degraded = true` means a partial or throttled result. Effects should fade instead of snapping.
- The inference runtime (ADR-0006) and models (ADR-0007) live behind this interface. M2 uses model set A (MediaPipe); ADR-0007 is accepted after P6.

## Conventions (set A, M2.3)

These are the meanings the decoders guarantee. Consumers (VFX anchors, gestures) may rely on them.

| Field | Meaning |
|---|---|
| `Landmark::x, y` | Normalized to the source frame, which is **not mirrored**: the subject's right side appears on image-left. |
| `Landmark::z` | Relative depth in units of the source width; smaller = closer to the camera. Face and hand z follow MediaPipe's scale. Pose z is relative only (about 10% off MediaPipe's scale). |
| `Landmark::confidence` | Face and hand points: the part's presence score, the same for every point (the models have no per-point score). Body joints: per-joint visibility. |
| `Face::landmarks` | 478 points: MediaPipe's 468-point face mesh plus 10 iris points (468–477). Index 1 is the nose tip; 33 and 263 are the outer corners of the subject's right and left eye. |
| `Face::roll` | Radians. Positive = the head tilts **clockwise in the image** (y down). 0 = eyes level. |
| `Face::yaw` | Radians. Positive = the nose turns towards **image-left** (the subject's right). |
| `Face::pitch` | Radians. Positive = the nose turns **down**. |
| `Face::expressions` | From the 52 blendshapes. `Left`/`Right` follow MediaPipe's channel names. `TongueOut` is always `nullopt` in set A. |
| `Hand::handedness` | The subject's **anatomical** hand. MediaPipe labels hands as if the image were mirrored; the decoder corrects for the unmirrored camera image. |
| `TrackingResult::segmentation` | R8 matte, 256×256, **stretched over the whole frame**: matte UV = frame UV (no letterbox). 1 = person (hair, skin, clothes, accessories), 0 = background: 1 − P(background) from the 6-class segmenter. Sample it with linear filtering. |
| `BodyPose::joints` | Indexed by `BodyJoint` (the same 33-point layout as MediaPipe Pose). `Left`/`Right` are the subject's sides. |

The matte stays on the GPU. The segmenter's logits are copied by the provider into one of two shared textures and signalled on an output fence. The output thread waits for that fence on the GPU (`waitForOutputs`) and draws the matte. The two textures alternate. The engine (M2.4) must draw the matte of result N before the input fence of run N + 2 is signalled. Converting a result at the first output tick after it is published, and never rerunning an input, guarantees that.

Parity: on MediaPipe's own test images, our cascade matches MediaPipe's landmarkers as follows (`tools/models/README.md`, Parity):
- face mesh: 0.8 px median;
- pose: 1.6 px median on a full-body image;
- hands: 2–6 px median, which is 1–3 model pixels with no bias;
- blendshapes: within 0.055;
- matte: IoU 0.99 and 0.95.
