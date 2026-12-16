# Runs MediaPipe's own Face, Pose and Hand Landmarkers (IMAGE mode) on an image and
# writes their results as JSON, for comparison with danji_tracking_probe
# (compare_tracking.py). Uses the same .task files that build_models.py converts.
#
#   python mediapipe_reference.py <tasks dir> <image> <out.json>
# Needs: mediapipe==0.10.21 (separate venv; see README.md).
import json
import sys
from pathlib import Path

import mediapipe as mp
import numpy as np
from mediapipe.tasks import python as mpt
from mediapipe.tasks.python import vision


def points(lms):
    return [[p.x, p.y, p.z, getattr(p, "visibility", None) or 0.0] for p in lms]


def main() -> None:
    tasks, image_path, out = Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3])
    image = mp.Image.create_from_file(image_path)
    result = {"width": image.width, "height": image.height}

    face = vision.FaceLandmarker.create_from_options(vision.FaceLandmarkerOptions(
        base_options=mpt.BaseOptions(model_asset_path=str(tasks / "face_landmarker.task")),
        output_face_blendshapes=True, num_faces=1))
    r = face.detect(image)
    if r.face_landmarks:
        result["face"] = {
            "landmarks": points(r.face_landmarks[0]),
            "blendshapes": {c.category_name: c.score for c in r.face_blendshapes[0]},
        }

    pose = vision.PoseLandmarker.create_from_options(vision.PoseLandmarkerOptions(
        base_options=mpt.BaseOptions(model_asset_path=str(tasks / "pose_landmarker_full.task")), num_poses=1))
    r = pose.detect(image)
    if r.pose_landmarks:
        result["pose"] = {"landmarks": points(r.pose_landmarks[0])}

    hands = vision.HandLandmarker.create_from_options(vision.HandLandmarkerOptions(
        base_options=mpt.BaseOptions(model_asset_path=str(tasks / "hand_landmarker.task")), num_hands=2))
    r = hands.detect(image)
    result["hands"] = [
        {"label": h[0].category_name, "score": h[0].score, "landmarks": points(lm)}
        for lm, h in zip(r.hand_landmarks, r.handedness)
    ]
    # Person matte: 1 - P(background) from the multiclass segmenter, saved as PGM.
    seg_model = tasks / "selfie_multiclass_256x256.tflite"
    if seg_model.exists():
        seg = vision.ImageSegmenter.create_from_options(vision.ImageSegmenterOptions(
            base_options=mpt.BaseOptions(model_asset_path=str(seg_model)), output_confidence_masks=True))
        bg = seg.segment(image).confidence_masks[0].numpy_view()
        person = (np.clip(1.0 - bg, 0, 1) * 255 + 0.5).astype(np.uint8)
        pgm = Path(str(out) + ".matte.pgm")
        pgm.write_bytes(f"P5\n{person.shape[1]} {person.shape[0]}\n255\n".encode() + person.tobytes())
        result["matte"] = str(pgm)
    out.write_text(json.dumps(result, indent=1))


if __name__ == "__main__":
    main()
