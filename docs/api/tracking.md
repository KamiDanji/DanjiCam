# tracking — `include/danji/tracking/*.h`

- **Canonical types** (`tracking_types.h`): model-independent. The body skeleton has 33 named joints (a superset convenient for both candidate model families), hands have 21 points, expressions are ARKit-style channels where unsupported channels are `nullopt`, and the segmentation matte is a GPU texture.
- Coordinates are normalized to the **source frame** (`x, y ∈ [0,1]`). Aspect correction is the consumer's responsibility.
- `ITrackingEngine` (`createTrackingEngine(device, options)`, M2.4):
  - `submit(clean)` runs **on the output thread only**, once per tick, with the newest Clean frame (null while the camera is unavailable). It is the output engine's frame tap. It uses the immediate context, which the output thread owns (ADR-0012), and never waits for inference. When the tracking thread is idle, it publishes the finished result (drawing its matte) and prepares the planned model inputs from the frame. When inference is busy, the frame is skipped: latest-wins. Frames are taken at most at `targetRateHz`.
  - `latest()` returns the most recent result and never waits for inference. It contends only on `LatestValue`'s O(1) pointer-copy lock (see core.md). The compositor extrapolates it to output time using `sourceCaptureTime`.
  - `configure()` lets the governor lower the rate and disable parts. It applies from the next run; a disabled part's track is dropped. `inputScale` is not used before M5.
  - `status()`: `state` (`Off`, `Loading`, `Running`, `Unavailable`), `provider`, `rateHz` (results per second), `latencyMs` (capture of the analysed frame to publication), `latencyP95Ms` (its 95th percentile over the last second), `inferenceMs` (one run: every model and decoding), `degraded` and `lastError`.
- Creation fails only if the shaders cannot be built. The models load on the tracking thread: from `models` next to the executable, with the TensorRT-RTX runtime cache in `%LOCALAPPDATA%\DanjiCam\trt-cache`. Without a GPU inference provider, or if a model fails to load, the state becomes `Unavailable` and the output is unaffected.
- `degraded = true` means a partial or throttled result. Effects should fade instead of snapping.
- The inference runtime (ADR-0006) and models (ADR-0007) live behind this interface. M2 uses model set A (MediaPipe); ADR-0007 is accepted after P6.

## Scheduling (M2.4)

The cascade follows MediaPipe's landmarkers in video mode (`src/tracking/tracker.h`):
- A part is found by its detector on the whole frame (letterboxed square), then tracked: each run's crop comes from the previous run's landmarks. The detector runs again only when the part is lost (presence below 0.5, or its model failed). A detection becomes a landmark crop on the next run, so acquiring a part takes one run.
- Up to two hands. With none tracked, the palm detector runs every run; with one, every third run. A palm or crop that overlaps a tracked hand (IoU > 0.5) is that hand.
- Blendshapes run on the raw mesh when the face is present and expressions are enabled. The segmenter runs every run, on the whole frame stretched.
- Landmarks are smoothed with the One-Euro filter (MediaPipe's tuning). Head pose is computed from the smoothed mesh. Crops use the raw landmarks.
- One hand per side in `Subject`. If both crops report the same side, the crop that held that side on the previous run keeps it, so the side never flips between two hands; otherwise the one with the higher presence wins.
- Latency: a result is published at the first output tick after inference, with its matte. Measured on the RTX 4070 (TensorRT-RTX, 1080p Clean frames, all parts on): 30 Hz, about 5–9 ms of inference per run, 30 ms from capture to publication.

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
| `TrackingResult::sourceSize` | The analysed frame's size in pixels (M2.5). Multiply y by `height / width` to compare distances along x and y. |
| `TrackingResult::segmentation` | R8 matte, 256×256, **stretched over the whole frame**: matte UV = frame UV (no letterbox). 1 = person (hair, skin, clothes, accessories), 0 = background: 1 − P(background) from the 6-class segmenter. Sample it with linear filtering. |
| `BodyPose::joints` | Indexed by `BodyJoint` (the same 33-point layout as MediaPipe Pose). `Left`/`Right` are the subject's sides. |

The matte stays on the GPU. The segmenter's logits are copied by the provider into one of two shared textures and signalled on an output fence. The output thread waits for that fence on the GPU (`waitForOutputs`) and draws the matte. The two textures alternate. The engine (M2.4) must draw the matte of result N before the input fence of run N + 2 is signalled. Converting a result at the first output tick after it is published, and never rerunning an input, guarantees that.

Parity: on MediaPipe's own test images, our cascade matches MediaPipe's landmarkers as follows (`tools/models/README.md`, Parity):
- face mesh: 0.8 px median;
- pose: 1.6 px median on a full-body image;
- hands: 2–6 px median, which is 1–3 model pixels with no bias;
- blendshapes: within 0.055;
- matte: IoU 0.99 and 0.95.

## Engine options (M2 exit)
- `allowTensorRt` (default true): false keeps the engine on DirectML. Tests use it to check both providers; it is also the fallback if TensorRT-RTX misbehaves on a machine.
- `onRunFinished`: called on the tracking thread when a run finishes. It must not block. The pipeline passes `OutputEngine::wake()`, and the tracking engine must be destroyed before the output engine.

