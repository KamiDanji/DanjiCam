"""MediaPipe's own landmarkers on every frame of a clip (VIDEO mode), as JSON lines
in the same layout as danji_clip_eval, for compare_clip.py (M2.7, P6).

    python mediapipe_video_reference.py <tasks dir> <clip.mp4> <out.jsonl>

Needs: mediapipe==0.10.21 and opencv (the parity venv; see README.md).
Hands are written by the subject's anatomical side, as Danji Cam reports them:
MediaPipe labels hands as if the image were mirrored, and clips are not.
"""
import json
import sys
from pathlib import Path

import cv2
import mediapipe as mp
from mediapipe.tasks import python as mpt
from mediapipe.tasks.python import vision


def pts(lms, conf=False):
    if conf:
        return [[round(p.x, 4), round(p.y, 4), round(p.visibility or 0.0, 4)] for p in lms]
    return [[round(p.x, 4), round(p.y, 4)] for p in lms]


def main():
    tasks, clip, out = Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3])
    video = vision.RunningMode.VIDEO
    base = lambda name: mpt.BaseOptions(model_asset_path=str(tasks / name))
    face = vision.FaceLandmarker.create_from_options(vision.FaceLandmarkerOptions(
        base_options=base("face_landmarker.task"), running_mode=video, output_face_blendshapes=True))
    pose = vision.PoseLandmarker.create_from_options(vision.PoseLandmarkerOptions(
        base_options=base("pose_landmarker_full.task"), running_mode=video))
    hands = vision.HandLandmarker.create_from_options(vision.HandLandmarkerOptions(
        base_options=base("hand_landmarker.task"), running_mode=video, num_hands=2))

    cap = cv2.VideoCapture(clip)
    i, last_ms = 0, -1
    with out.open("w") as f:
        while True:
            ok, bgr = cap.read()
            if not ok:
                break
            ms = int(cap.get(cv2.CAP_PROP_POS_MSEC))
            ms = max(ms, last_ms + 1)  # VIDEO mode needs increasing timestamps
            last_ms = ms
            image = mp.Image(image_format=mp.ImageFormat.SRGB, data=cv2.cvtColor(bgr, cv2.COLOR_BGR2RGB))
            line = {"i": i, "t": round(ms / 1000, 3)}
            r = face.detect_for_video(image, ms)
            if r.face_landmarks:
                line["face"] = {"points": pts(r.face_landmarks[0])}
            r = pose.detect_for_video(image, ms)
            if r.pose_landmarks:
                line["pose"] = pts(r.pose_landmarks[0], conf=True)
            r = hands.detect_for_video(image, ms)
            for lms, h in zip(r.hand_landmarks, r.handedness):
                side = "right" if h[0].category_name == "Left" else "left"  # unmirror the label
                if side not in line:
                    line[side] = pts(lms)
            f.write(json.dumps(line) + "\n")
            i += 1
    print(f"{i} frames", file=sys.stderr)


if __name__ == "__main__":
    main()
