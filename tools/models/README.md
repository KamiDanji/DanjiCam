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

## Publishing a new set

1. Bump `--version` and rebuild.
2. Upload the zip: `gh release create models-v<N> <zip> --prerelease --target develop`.
3. Download it back and check its hash.
4. Update the URL and `URL_HASH` in `src/tracking/CMakeLists.txt` and the table above.

Changing the models changes tracking behaviour, so announce it in the PR.
