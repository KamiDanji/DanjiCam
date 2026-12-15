# P5 — inference runtime benchmark (throwaway prototype)

Python scripts that time ONNX models under each candidate execution provider
(EP). Python drives the same native ONNX Runtime as C++, so latency, startup
and VRAM are comparable. The D3D11 interop question needs C++ and is not covered
here (see `docs/prototypes/P5.md`). Results: `docs/prototypes/P5.md` and
`docs/prototypes/P5_results.jsonl`.

Nothing here is built by CMake, and models and environments are not committed.
Everything below lives in the git-ignored `out/p5/`.

## Setup (uv, Python 3.12; 3.11 for conversion)
```
cd out/p5
uv venv -p 3.12 venv-cuda  ; $env:VIRTUAL_ENV="venv-cuda";  uv pip install "onnxruntime-gpu[cuda,cudnn]" numpy onnx
uv venv -p 3.12 venv-dml   ; $env:VIRTUAL_ENV="venv-dml";   uv pip install onnxruntime-directml numpy onnx
uv venv -p 3.12 venv-winml ; $env:VIRTUAL_ENV="venv-winml"; uv pip install "wasdk-Microsoft.Windows.AI.MachineLearning[all]" wasdk-Microsoft.Windows.ApplicationModel.DynamicDependency.Bootstrap onnxruntime-windowsml numpy onnx
uv venv -p 3.11 venv-convert ; $env:VIRTUAL_ENV="venv-convert"; uv pip install tensorflow-cpu==2.15.1 tf2onnx==1.16.1 "numpy<2" onnx==1.16.2 "protobuf<4" onnxruntime==1.19.2
venv-winml\Scripts\python winml_eps.py --ensure     # downloads the TensorRT-RTX EP (Windows 11 24H2+)
```

## Models
- MediaPipe (Apache-2.0): `storage.googleapis.com/mediapipe-models/...` `pose_landmarker_full.task`,
  `face_landmarker.task`, `hand_landmarker.task` (zip files of `.tflite` models) and
  `selfie_multiclass_256x256.tflite`. Convert each with
  `python -m tf2onnx.convert --tflite X.tflite --output X.onnx --opset 17` and check the result with
  `verify_conversion.py`. Run `patch_resize.py` on the segmenter before using TensorRT-RTX.
- OpenMMLab RTMW and detectors: ONNX zips from `download.openmmlab.com/mmpose/v1/projects/`
  (URLs as listed in the `rtmlib` package). The weights' licence is unresolved: see P5.md.

## Run
```
venv-winml\Scripts\python bench.py trtrtx models\mp_face_landmarks_detector.onnx cache\face
venv-dml\Scripts\python   bench.py dml    models\mp_face_landmarks_detector.onnx
venv-cuda\Scripts\python  bench.py cuda   models\mp_face_landmarks_detector.onnx
```
Set `P5_NO_CPU_FALLBACK=1` to fail instead of silently running unsupported
nodes on the CPU. Always check new models with it.
