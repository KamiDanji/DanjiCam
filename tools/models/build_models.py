# Builds Danji Cam's tracking model set (set A, MediaPipe, Apache-2.0) as ONNX.
# Reproducible: pinned sources, the same conversion every time, parity checked
# against the TFLite originals. The output zip is attached to a GitHub release and
# fetched by CMake (docs/M2_PLAN.md, decision 1). Not part of the normal build.
#
#   python build_models.py <work dir> [--version N]
# Needs: tensorflow-cpu 2.15.1, tf2onnx 1.16.1, numpy<2, onnx 1.16.2, protobuf<4,
# onnxruntime 1.19.2 (see README.md).
import argparse
import hashlib
import json
import shutil
import subprocess
import sys
import urllib.request
import zipfile
from pathlib import Path

import numpy as np
import onnx
import onnxruntime as ort
import tensorflow as tf
from onnx import numpy_helper

sys.path.insert(0, str(Path(__file__).parent))
from densify_tflite import main as densify  # noqa: E402

BASE = "https://storage.googleapis.com/mediapipe-models"
SOURCES = {
    "pose_landmarker_full.task": (
        f"{BASE}/pose_landmarker/pose_landmarker_full/float16/latest/pose_landmarker_full.task",
        "4eaa5eb7a98365221087693fcc286334cf0858e2eb6e15b506aa4a7ecdcec4ad"),
    "face_landmarker.task": (
        f"{BASE}/face_landmarker/face_landmarker/float16/latest/face_landmarker.task",
        "64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff"),
    "hand_landmarker.task": (
        f"{BASE}/hand_landmarker/hand_landmarker/float16/latest/hand_landmarker.task",
        "fbc2a30080c3c557093b5ddfc334698132eb341044ccee322ccf8bcf3607cde1"),
    "selfie_multiclass_256x256.tflite": (
        f"{BASE}/image_segmenter/selfie_multiclass_256x256/float32/latest/selfie_multiclass_256x256.tflite",
        "c6748b1253a99067ef71f7e26ca71096cd449baefa8f101900ea23016507e0e0"),
}

# name -> (source file, member inside a .task or None, densify, patch resize, max abs error)
MODELS = {
    "pose_detector":           ("pose_landmarker_full.task", "pose_detector.tflite", True, False, 1e-3),
    # The landmark outputs are in input pixels (0..256), hence the looser bound (P5: 0.15 px).
    "pose_landmarks":          ("pose_landmarker_full.task", "pose_landmarks_detector.tflite", False, False, 0.25),
    "face_detector":           ("face_landmarker.task", "face_detector.tflite", False, False, 1e-3),
    "face_landmarks":          ("face_landmarker.task", "face_landmarks_detector.tflite", False, False, 1e-3),
    "face_blendshapes":        ("face_landmarker.task", "face_blendshapes.tflite", False, False, 1e-3),
    "hand_detector":           ("hand_landmarker.task", "hand_detector.tflite", False, False, 1e-3),
    "hand_landmarks":          ("hand_landmarker.task", "hand_landmarks_detector.tflite", False, False, 1e-3),
    # Patched for TensorRT-RTX: its Resize nodes are rewritten to an equivalent mode (P5).
    "selfie_multiclass":       ("selfie_multiclass_256x256.tflite", None, False, True, 1e-3),
}

LICENSE = ("Apache-2.0 (Google MediaPipe model cards). Converted to ONNX by tools/models/build_models.py; "
           "the pose detector's sparse weights were densified and the segmenter's Resize mode rewritten "
           "to an equivalent one. Outputs are checked against the TFLite originals.")


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch(dl: Path) -> None:
    dl.mkdir(parents=True, exist_ok=True)
    for name, (url, digest) in SOURCES.items():
        path = dl / name
        if not path.exists():
            print(f"download {url}")
            urllib.request.urlretrieve(url, path)
        if sha256(path) != digest:
            sys.exit(f"{name}: SHA-256 mismatch. Upstream changed 'latest'; review the new model, then update SOURCES.")


def patch_resize(model: onnx.ModelProto) -> int:
    inits = {i.name: numpy_helper.to_array(i) for i in model.graph.initializer}
    patched = 0
    for node in model.graph.node:
        if node.op_type != "Resize":
            continue
        for attr in node.attribute:
            if attr.name == "coordinate_transformation_mode" and attr.s == b"tf_half_pixel_for_nn":
                scales = inits.get(node.input[2]) if len(node.input) > 2 else None
                if scales is None or any(abs(s - round(s)) > 1e-6 or s < 1 for s in scales):
                    sys.exit(f"{node.name}: non-integer scales {scales}; the rewrite would not be equivalent")
                attr.s = b"asymmetric"  # same source pixel at integer scales
                patched += 1
    return patched


def max_error(tflite: Path, model: Path) -> float:
    it = tf.lite.Interpreter(model_path=str(tflite))
    it.allocate_tensors()
    rng = np.random.default_rng(0)
    feeds = []
    for d in it.get_input_details():
        x = rng.random(d["shape"], dtype=np.float32).astype(d["dtype"])
        it.set_tensor(d["index"], x)
        feeds.append(x)
    it.invoke()
    ref = [it.get_tensor(o["index"]) for o in it.get_output_details()]
    s = ort.InferenceSession(str(model), providers=["CPUExecutionProvider"])
    out = s.run(None, {i.name: f for i, f in zip(s.get_inputs(), feeds)})
    errs = []
    for r in ref:
        same = [o for o in out if o.shape == r.shape]
        if not same:
            sys.exit(f"{model.name}: no output with shape {r.shape}")
        errs.append(min(float(np.max(np.abs(o - r))) for o in same))
    return max(errs)


def describe(path: Path) -> dict:
    s = ort.InferenceSession(str(path), providers=["CPUExecutionProvider"])
    return {
        "inputs": [{"name": i.name, "shape": i.shape, "type": i.type} for i in s.get_inputs()],
        "outputs": [{"name": o.name, "shape": o.shape, "type": o.type} for o in s.get_outputs()],
    }


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("work", type=Path)
    ap.add_argument("--version", type=int, default=1)
    args = ap.parse_args()
    work: Path = args.work
    dl, tmp, out = work / "dl", work / "tmp", work / f"danji-models-v{args.version}"
    fetch(dl)
    if out.exists():
        shutil.rmtree(out)
    tmp.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True)

    manifest = {"version": args.version, "set": "A (MediaPipe)", "license": LICENSE, "models": {}}
    for name, (source, member, needs_densify, needs_patch, bound) in MODELS.items():
        src = dl / source
        if member is not None:
            with zipfile.ZipFile(src) as z:
                tflite = tmp / member
                tflite.write_bytes(z.read(member))
        else:
            tflite = src
        convert_from = tflite
        if needs_densify:
            convert_from = tmp / f"{name}_dense.tflite"
            densify(str(tflite), str(convert_from))
        target = out / f"{name}.onnx"
        cmd = [sys.executable, "-m", "tf2onnx.convert", "--tflite", str(convert_from), "--output", str(target),
               "--opset", "17"]
        result = subprocess.run(cmd, capture_output=True, text=True)
        if result.returncode != 0 or not target.exists():
            sys.exit(f"{name}: tf2onnx failed ({result.returncode})\n{result.stderr[-2000:]}")
        if needs_patch:
            model = onnx.load(str(target))
            print(f"{name}: {patch_resize(model)} Resize nodes rewritten")
            onnx.save(model, str(target))
        err = max_error(tflite, target)
        if err > bound:
            sys.exit(f"{name}: max abs error {err:.2e} exceeds {bound:.0e}")
        manifest["models"][name] = {
            "file": target.name, "sha256": sha256(target), "bytes": target.stat().st_size,
            "source": SOURCES[source][0] + (f" ({member})" if member else ""),
            "maxAbsErrorVsTflite": float(f"{err:.3g}"), **describe(target),
        }
        print(f"{name:18} max abs error {err:.2e}  {target.stat().st_size / 1e6:.1f} MB")

    (out / "models.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    # Apache-2.0 section 4: redistributions carry the licence and a modification notice.
    shutil.copy(Path(__file__).parent / "LICENSE-Apache-2.0.txt", out / "LICENSE-Apache-2.0.txt")
    (out / "NOTICE.txt").write_text(
        "Danji Cam tracking models, set A.\n"
        "Models by Google (MediaPipe), licensed under the Apache License 2.0 (LICENSE-Apache-2.0.txt).\n"
        "Modified by Danji Cam: converted from TFLite to ONNX; see models.json for each source and change.\n",
        encoding="utf-8")
    archive = shutil.make_archive(str(out), "zip", root_dir=out)
    print(f"{archive}  sha256 {sha256(Path(archive))}")


if __name__ == "__main__":
    main()
