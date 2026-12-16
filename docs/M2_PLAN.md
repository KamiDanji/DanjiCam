# M2 — Tracking and gestures (plan, proposed 2026-12-16)

Goal: the engine tracks one person's body, face, expressions, hands and silhouette from
the live Brio at 30 Hz, entirely on the GPU, without disturbing the 60 fps output. Mapped
gestures fire actions. The Studio can show what is tracked. This covers FR-09 and FR-10
(engine side), and the segmentation FR-12 needs. Inputs: ADR-0006 (Windows ML; TensorRT-RTX,
DirectML fallback), P5/P5b (latency and D3D11 → EP interop) and ADR-0007 (models, gated on P6).

## Scope
| Step | Module | Content | PR |
|---|---|---|---|
| M2.1 | `src/tracking` (private) | **Inference runtime.** Windows ML SDK 2.6.93 pinned by SHA-256 (as in P5b), linked only by `src/tracking`, with its DLLs deployed next to the exe. A backend adapter: TensorRT-RTX from the catalog (ensured asynchronously), then DirectML, with CPU for tests; `disable_cpu_ep_fallback`; TensorRT cache in `%LOCALAPPDATA%\DanjiCam\trt-cache`. The P5b interop made production-ready: a shared `R32_FLOAT` NHWC texture plus a shared fence, then one GPU copy (CUDA driver API for TensorRT-RTX, `CopyTextureRegion` for DirectML). Models load on a background thread; the output never waits. | 1 |
| M2.2 | `tools/models`, `resources/models` | **Model pipeline.** Scripts that download the MediaPipe models, convert them (tf2onnx), check parity against TFLite, patch the Resize mode and write `models.json` (name, input, SHA-256, licence). Distribution: see decision 1. | 1 |
| M2.3 | `src/tracking` | **Pre- and post-processing.** HLSL compute shaders: ROI affine (crop, rotate, scale), normalize and write NHWC. C++ decoders: BlazeFace anchors and NMS; face mesh (478) and head pose; blendshapes to `Expression`; palm detector and hand landmarks to `Hand` (21) with handedness; pose landmarks to `BodyPose` (33, the same layout as `BodyJoint`); the segmentation matte as an R8 `GpuFrame` that stays on the GPU. One-Euro smoothing. Tests on recorded tensors (CPU EP). | 2 |
| M2.4 | `src/tracking`, `src/output`, `src/app` | **`TrackingEngine` and the pipeline.** A latest-wins tracking thread with a scheduler: per-model rates; ROIs from the previous result; detectors only when a part is lost; a `degraded` flag on errors. Preprocessing is dispatched by the output thread (decision 3). `EngineStatus` gains tracking state: EP, rate, latency. | 2 |
| M2.5 | `src/gesture`, `src/app` | **Gestures.** A rule-based recognizer with hysteresis and minimum hold times. Static gestures: open palm, fist, peace, thumbs up, point, pinch. Dynamic: wave, swipe left/right. `GestureMapper` with cooldowns. `availableGestures()`, and mappings applied by the engine. Actions that need the compositor (`Disappear`, layer actions) are routed to the app and logged until M3. Tests replay recorded `TrackingResult` JSON fixtures. | 2 |
| M2.6 | `include/danji/app`, Antigravity | **Tracking in the Studio.** `EngineController` gains a read-only tracking snapshot (landmarks, face box, hands, gesture events) for a debug overlay, coordinated with Antigravity through an issue. Antigravity draws the overlay and the gesture-mapping UI. | 1 + UI |
| M2.7 | `docs`, owner | **P6 on Brio clips.** The owner records the clips (deferred until now): lighting, fast motion, occlusion, chair posture. They are measured with the engine itself. ADR-0007 is accepted, FR-09's accuracy and latency thresholds are set, and segmentation stability is checked for FR-12. | 1 |

Not in M2: the compositor, effects anchored to tracking, disappearance rendering (M3);
the governor's quality adaptation (M5); multi-person tracking (Q-06: one subject).

## Decisions for the owner
1. **How the models reach the build.** Converted ONNX files total roughly 20–30 MB. Converting needs a Python/TensorFlow environment that a normal build should not depend on.
   - **(Recommended)** Attach the converted models to a GitHub release, pinned by SHA-256, and have CMake fetch them like the Windows ML SDK. The repo stays small, builds are reproducible, and `tools/models` documents how they were made.
   - Git LFS in the repo. Simple, but LFS quotas apply and every clone pays for it.
   - Local conversion only. Each machine has to set up the Python environment.
2. **Build on model set A before P6.** P6 needs your recorded clips. Set A (MediaPipe models, Apache-2.0) is already favoured on licensing: RTMW's weights have no stated licence. P5 measured set A at 4.1 ms per tracking frame on TensorRT-RTX, about 2 ms per output frame at 30 Hz. **(Recommended)** Build M2 on set A now, behind adapters that map into the canonical types so a change stays local, and run P6 on your clips before M2 closes.

## Decision 3 (engineering): preprocessing runs on the output thread
ADR-0012 gives the D3D11 immediate context to the output thread, and the camera frame is
uploaded there (M1). Preprocessing a ROI into the NHWC tensor is one small compute dispatch
(P5b: well under 0.1 ms). So:
- When a new camera frame is uploaded, the output thread reads the ROIs that tracking last
  requested (`LatestValue`), dispatches the preprocessing into the shared tensor textures and
  signals the shared fence. That is cheap, and the frame is already on the GPU.
- The tracking thread waits on that fence on the EP's own queue (CUDA stream or DirectML's
  D3D12 queue), runs inference and decodes on the CPU. The camera image is never read back.
- The segmentation matte comes back as a GPU texture for M3.
- This alternative was rejected: a deferred context on the tracking thread, executed by the
  output thread. It adds a command-list hop per model and makes the tracking rate depend on
  output ticks anyway.

ARCHITECTURE §4.4 and §5 are updated in M2.4.

## Risks
- ~~**The pose detector failed to convert** with tf2onnx (P5).~~ Resolved in M2.2. Its sparse
  (DENSIFY) weights are made dense before conversion (`tools/models/densify_tflite.py`); max
  error against TFLite is 4.9e-4.
- ~~**Hand landmarks on DirectML** need a 256-byte-aligned row pitch.~~ Resolved in M2.1. Every
  tensor texture holds 64 floats per row (256 bytes), whatever the model size.
- **`face_landmarks` has a dynamic batch dimension.** TensorRT-RTX warns and builds a dynamic
  profile, which works and matches exactly. `models-v2` should fix the batch at 1.
- **Budget under games (R-05):** the per-model rates and ROI cascades are in M2.4; the governor
  is in M5.
- **TensorRT-RTX cold start** (about 20 s for the first build of the full set): tracking starts
  degraded and switches on when ready. The Studio shows the state.

## Progress
- **M2.1 and M2.2 (2026-12-16).** `src/tracking/inference_runtime` and `preprocess`, `tools/models`,
  release `models-v1`. The hardware test feeds each of the 7 image models through the D3D11
  interop and through the CPU with the same tensor. Outputs are identical (|diff| 0) on
  TensorRT-RTX and on DirectML, with CPU fallback disabled. p50 on the RTX 4070 includes
  preprocessing, the fence hand-off and the output copy:

  | Model | TensorRT-RTX p50 | DirectML p50 |
  |---|---|---|
  | pose_detector | 0.80 ms | 0.97 ms |
  | pose_landmarks | 1.12 ms | 1.29 ms |
  | face_detector | 0.42 ms | 0.51 ms |
  | face_landmarks | 1.34 ms | 2.20 ms |
  | hand_detector | 0.77 ms | 0.95 ms |
  | hand_landmarks | 0.75 ms | 0.85 ms |
  | selfie_multiclass | 2.15 ms | 2.36 ms |

  With no runtime cache, each model takes 1.2–3.4 s to load on TensorRT-RTX (the TensorRT
  engine build), against 0.1–0.9 s on DirectML. The TensorRT cache lives in
  `%LOCALAPPDATA%\DanjiCam\trt-cache`. M2.4 sets it and loads models on the tracking
  thread, so the output never waits.

- **M2.3a, decoders (2026-12-16).** `src/tracking`:
  - `detection`: SSD anchors, box decoding and weighted NMS for the face, pose and palm detectors;
  - `roi`: MediaPipe's crop rules from detections and from the previous frame's landmarks;
  - `landmarks`: face mesh (478) with head pose, blendshapes to `Expression`, pose with heatmap
    refinement, hands with anatomical handedness;
  - `smoothing`: a One-Euro filter in MediaPipe's form.

  Conventions are pinned in `docs/api/tracking.md`. On MediaPipe's test images the cascade matches
  MediaPipe's own landmarkers (see `tools/models/README.md`, Parity):
  - face mesh: 0.8 px median;
  - pose: 1.6 px median;
  - hands: 1–3 model pixels with no bias;
  - blendshapes: within 0.055.

  The comparison found three facts used by the pipeline: face presence is a logit, while hand
  presence, handedness and pose presence are probabilities. The mesh rejects a false face
  detection (presence 0.000).
- **M2.3b, matte (2026-12-16).** Model outputs can now stay on the GPU:
  - the provider writes its own buffer and copies it into one of two shared D3D11 textures;
  - a second shared fence (the output fence) is signalled by the provider and waited on by D3D11;
  - TensorRT-RTX copies with CUDA and signals the fence from CUDA; DirectML runs a recorded
    `CopyTextureRegion` on its queue.

  `MatteRenderer` draws the R8 person matte (1 − softmax background) without creating resources per
  frame. The segmenter sees the whole frame stretched, as MediaPipe's ImageSegmenter does, so matte UV
  = frame UV. Against MediaPipe the matte reaches IoU 0.992 (portrait) and 0.946 (pose). On both
  providers the GPU path matches the CPU path within 1/255.
- **M2.4, tracking engine (2026-12-16).** `createTrackingEngine` (`src/tracking/tracking_engine.cpp`)
  and the pure-CPU scheduler `Tracker` (`tracker.h`). The output engine has a frame tap, which the
  pipeline points at `submit()`. `EngineStatus::tracking` reports state, provider, rate and latency.
  - The output thread publishes the last result (matte drawn first) and preprocesses the next crops
    only while the tracking thread is idle. With one run in flight, the double-buffered GPU outputs
    are always read in time.
  - Detectors run only while a part is lost. Crops follow the previous run's landmarks. Up to two
    hands; the palm detector runs every third run while one hand is tracked.
  - On the RTX 4070 with TensorRT-RTX, all parts on: 30 Hz, 5–9 ms of inference per run, 30 ms from
    capture to publication. Models load in 4.6 s with a warm TensorRT cache (about 20 s cold); the
    output never waits for them.
- **M2.5, gestures (2026-12-16).** `src/gesture`: hand features in 3D (frame-width units),
  six static gestures with a 150 ms hold, hysteresis (0.6 to begin, 0.35 to hold) and release
  times, and three instant gestures (wave, swipe left and right, named from the subject's side).
  `GestureMapper` with per-mapping cooldowns. The pipeline's control thread polls the tracking
  result every 10 ms and applies mapped actions; layer actions edit the layer stack now, and the
  compositor actions wait for M3.
  - Tested with a synthetic 3D hand (every pose, rotation, aspect, timing and motion rule) and on
    real landmarks: MediaPipe's thumbs-up and two-hands images through the live engine.
  - The real two-hands image (two right hands) found a bug: the hand shown for a side flipped
    between the two hands, which read as a swipe and a wave. The engine now keeps a side on the
    same hand, and the recognizer restarts a hand's motion history on a jump.
  - `TrackingResult::sourceSize` (additive) gives consumers the frame's aspect.
  - Recorded fixtures come with the Brio clips of M2.7.
- **M2.6, tracking in the Studio, engine side (2026-12-16).** `EngineController::latestTracking()`
  and `onGestureEvent()`, with default implementations so the synthetic controller is unchanged.
  The hardware test runs the whole app pipeline (synthetic camera, RTX 4070): results reach the API
  at 30.2 Hz, 30 ms from capture, 3.5 ms of inference, with the output still at 60 fps. The UI
  side (feeding `applyTrackingSnapshot`, the gesture label, mapping UI) is Antigravity's, tracked
  in an issue.
- **M2.7 preparation (2026-12-16).** `tools/clip_eval` runs the engine on every frame of a video,
  through the same GPU conversion as the camera. `mediapipe_video_reference.py` and
  `compare_clip.py` compare it with MediaPipe on the same frames. Gesture clips become fixtures
  (hand landmarks only) that `tests/unit/gesture/fixture_test.cpp` replays. The first run found
  pose jitter from unsmoothed crop placement: fixed by smoothing the alignment points as MediaPipe
  does (still-image jitter 3.1 → 0.19 px).
- **M2 exit checks (2026-12-16).** `tests/hardware/tracking/tracking_steady_state_test.cpp` runs
  the output engine at 1080p60 with tracking fed by a 60 fps camera showing a person, on both
  providers. Over 240 output frames: no heap allocation and no texture creation on the output
  thread, 0 late ticks, 60.0 fps; tracking at 30.0 Hz. Capture-to-result p95 was 45.6 ms, close to
  the 50 ms target, because a finished result waited for the next tick. `OutputEngine::wake()` now
  lets tracking publish at once: p95 38.3 ms on TensorRT-RTX and 41.6 ms on DirectML; the app's
  mean latency fell from about 30 ms to 18 ms.
- **M2 closed (2026-12-16).** The owner dropped the Brio clips. ADR-0007 is accepted (set A) on the
  parity, clip-pipeline and live measurements above, and the FR-09 thresholds are in `docs/PRD.md`.
  Not done, by the owner's decision: P6 on real Brio footage (lighting, occlusion, posture) and
  recorded gesture fixtures. The tools stay for later. The live gesture check with the debug overlay
  is left to the owner, in normal use.

## Exit criteria
- The live Brio is tracked at ≥ 30 Hz on the RTX 4070. Output stays at 60.0 fps with 0 late
  ticks while tracking runs.
- Tracking costs ≤ 6 ms of GPU time per output frame, amortized (P6 target), on TensorRT-RTX.
  DirectML works with the network off.
- Every `TrackingResult` carries the capture time of its source frame. Capture-to-result
  latency is logged; target ≤ 50 ms p95 on TensorRT-RTX.
- No CPU readback of camera images. Steady state: no texture creation and no per-frame heap
  allocation on the output thread, as checked in M1.
- Gestures are recognized from recorded fixtures with tests, and live with the debug overlay
  (owner check).
- ADR-0007 accepted after P6, and the FR-09 thresholds recorded.
- Unit tests (decoders, smoothing, scheduler, recognizer), GPU tests (WARP/CPU EP with a tiny
  test model) and hardware tests (TensorRT-RTX/DirectML, skipped without the GPU or models).
