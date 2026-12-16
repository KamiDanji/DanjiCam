# tools/models — tracking model pipeline (M2.2)

Builds model set A (MediaPipe, Apache-2.0) as ONNX for `src/tracking`. This is not part of
the normal build: the output is attached to a GitHub release. CMake downloads it, pinned
by SHA-256 (`src/tracking/CMakeLists.txt`), and copies it to `<exe dir>/models`.

| Release | Asset | SHA-256 |
|---|---|---|
| `models-v1` | `danji-models-v1.zip` (37.6 MB; 63.9 MB unzipped) | `8769cf9a573da0d01370a879627ee6f5ec70163023c1893aba35d0a447a0d965` |

## What it does

1. Downloads the official MediaPipe `.task` and `.tflite` files, pinned by SHA-256, and
   unpacks the TFLite graphs from the `.task` bundles.
2. Converts each graph with tf2onnx (opset 17). The pose detector stores sparse weights
   (DENSIFY), which tf2onnx cannot convert, so `densify_tflite.py` first replaces them
   with dense constants. The selfie segmenter's three Resize nodes are rewritten to a
   mode that DirectML and TensorRT-RTX both run.
3. Runs every model through ONNX Runtime and through TFLite on the same random input,
   and fails if they disagree beyond the bound. The pose landmark model gets a looser
   bound (0.25) because of its float16 weights. It measures 0.146; the others are at or below 6.4e-4.
4. Writes `models.json`: for each model its file, SHA-256, size, source, parity error,
   inputs and outputs. Also writes `LICENSE-Apache-2.0.txt` and `NOTICE.txt`.
5. Zips the result as `danji-models-v<N>.zip`.

## Running it

Use a separate Python 3.11 virtual environment. These versions are the ones that convert
cleanly together:

```
python -m venv .venv-models
.venv-models\Scripts\pip install tensorflow-cpu==2.15.1 tf2onnx==1.16.1 "numpy<2" onnx==1.16.2 "protobuf<4" onnxruntime==1.19.2
.venv-models\Scripts\python tools\models\build_models.py out\models-build --version 1
```

## Parity with MediaPipe (M2.3)

`danji_tracking_probe` (built with the tests) runs Danji Cam's whole set-A cascade on one image:
the real preprocessing shader, then detector, crop and landmarks, as MediaPipe does in IMAGE mode.
`mediapipe_reference.py` runs MediaPipe's own landmarkers on the same image, and
`compare_tracking.py` compares the two. Use MediaPipe's test images (the `mediapipe-assets`
bucket: `portrait.jpg`, `pose.jpg`, `thumb_up.jpg`, `right_hands.jpg`). Keep them in `out/`;
do not commit them.

```
py -3.12 -m venv out\p5\venv-mp
out\p5\venv-mp\Scripts\pip install mediapipe==0.10.21
out\p5\venv-mp\Scripts\python -I tools\models\mediapipe_reference.py <tasks dir> img.jpg img.mp.json
out\build\windows-msvc-debug\tools\tracking_probe\danji_tracking_probe.exe img.jpg img.danji.json [--gpu]
out\p5\venv-mp\Scripts\python -I tools\models\compare_tracking.py img.danji.json img.mp.json
```

Results on 2026-12-16, CPU provider. On TensorRT-RTX the face mesh and blendshapes are identical
and `pose` is 1.74 px median; `portrait`'s visible joints come to 1.1 model px.

| Image | Face mesh | Pose | Hands | Blendshapes |
|---|---|---|---|---|
| portrait | 0.79 px median, 1.5 px p95 | 1.5 model px median on visible joints (legs out of frame) | – | max diff 0.055 |
| pose | – | 1.63 px median, 4.6 px p95 | – | – |
| thumb_up | – | – | 5.9 px median (1.4 px per model px), label correct | – |
| right_hands | – | – | 2.4 and 2.8 px median, labels correct | – |

Hand points scatter by 1–3 model pixels with no systematic offset. That is the model reacting to small resampling differences, not a decoding error.

The matte, compared with MediaPipe's ImageSegmenter (1 − background confidence), on the CPU and through the GPU output path:
- portrait: mean difference 0.0045, IoU at 0.5 0.992;
- pose: mean difference 0.0043, IoU at 0.5 0.946 (the person covers 6.8% of the frame, so edge pixels weigh more).

One difference remains. On `portrait`, a half-visible hand scores 0.69 hand presence for us but below 0.5 for MediaPipe, so we report a hand that MediaPipe does not.

## Publishing a new set

1. Bump `--version` and rebuild.
2. Upload the zip: `gh release create models-v<N> <zip> --prerelease --target develop`.
3. Download it back and check its hash.
4. Update the URL and `URL_HASH` in `src/tracking/CMakeLists.txt` and the table above.

Changing the models changes tracking behaviour, so announce it in the PR.

## Clips (M2.7, P6)

The engine on real camera footage, compared with MediaPipe on the same frames.

1. Record clips with the Brio, for example in the Windows Camera app at 1080p. Keep them out of
   the repository (`out/clips/`): they show people.
2. Run the engine on every frame (TensorRT-RTX or DirectML; frames are tracked one at a time, so
   results do not depend on the machine's speed):
   `out/build/windows-msvc-release/tools/clip_eval/danji_clip_eval.exe clip.mp4 clip.danji.jsonl`
3. Run MediaPipe's landmarkers in VIDEO mode on the same clip (parity venv; needs opencv, which
   mediapipe installs):
   `python mediapipe_video_reference.py out/models-build/dl clip.mp4 clip.mp.jsonl`
4. Compare: `python compare_clip.py clip.danji.jsonl clip.mp.jsonl` prints, per part, how often
   each side finds it, the pixel difference (median, p95), frame-to-frame jitter for both, the
   matte's person fraction and stability, and the recognized gestures.
5. A gesture clip becomes a test fixture (hand landmarks only):
   `python make_gesture_fixture.py clip.danji.jsonl tests/fixtures/gestures/<name>.jsonl builtin.open_palm:right ...`

What the first run found: on a still image our pose jittered more than MediaPipe's, because the
crop for the next frame came from raw alignment points. The tracker now smooths them first, as
MediaPipe does (One-Euro, min cutoff 0.01, beta 10). Visible-joint jitter on a still portrait went
from 3.1 to 0.19 px (MediaPipe's Python landmarker: 1.9 px).

