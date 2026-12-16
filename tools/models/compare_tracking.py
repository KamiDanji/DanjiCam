# Compares danji_tracking_probe output with mediapipe_reference.py output for one image.
# Distances are in pixels of the image; blendshapes as absolute score differences.
#
#   python compare_tracking.py <danji.json> <mediapipe.json>
import json
import math
import sys


def dist(a, b, w, h):
    return math.hypot((a[0] - b[0]) * w, (a[1] - b[1]) * h)


def stats(ours, ref, w, h):
    d = sorted(dist(a, b, w, h) for a, b in zip(ours, ref))
    return f"n={len(d)} median {d[len(d) // 2]:.2f}px  p95 {d[int(len(d) * 0.95)]:.2f}px  max {d[-1]:.2f}px"


def main() -> int:
    ours, ref = (json.load(open(p)) for p in sys.argv[1:3])
    w, h = ref["width"], ref["height"]
    ok = True
    for part in ("face", "pose"):
        if (part in ours) != (part in ref):
            print(f"{part}: found by {'us' if part in ours else 'MediaPipe'} only")
            ok = False
        elif part in ref:
            print(f"{part}: {stats(ours[part]['landmarks'], ref[part]['landmarks'], w, h)}")
            if part == "pose":  # joints MediaPipe sees (visibility > 0.5); others are guesses
                seen = [(a, b) for a, b in zip(ours[part]["landmarks"], ref[part]["landmarks"]) if b[3] > 0.5]
                print(f"  visible: {stats([a for a, _ in seen], [b for _, b in seen], w, h)}")
            roi = ours[part].get("detectionRoi")
            if roi:
                print(f"  (one model pixel = {roi[2] / 256:.2f} image px)")
            zs = [(a[2], b[2]) for a, b in zip(ours[part]["landmarks"], ref[part]["landmarks"])]
            num = sum(a * b for a, b in zs)
            den = sum(a * a for a, _ in zs) or 1
            print(f"  z scale (MediaPipe / ours, least squares): {num / den:.3f}")
    if "face" in ours and "face" in ref:
        diffs = sorted(((abs(ours["face"]["blendshapes"][k] - v), k) for k, v in ref["face"]["blendshapes"].items()),
                       reverse=True)
        print(f"  blendshapes: max |diff| {diffs[0][0]:.4f} ({diffs[0][1]}); names match: "
              f"{list(ours['face']['blendshapes']) == list(ref['face']['blendshapes'])}")
        print(f"  head pose (ours): yaw {ours['face']['yaw']:.3f} pitch {ours['face']['pitch']:.3f} "
              f"roll {ours['face']['roll']:.3f}")
    oh, rh = ours.get("hands", []), ref.get("hands", [])
    print(f"hands: ours {len(oh)}, MediaPipe {len(rh)}")
    for r in rh:
        # Pair by nearest wrist.
        best = min(oh, key=lambda o: dist(o["landmarks"][0], r["landmarks"][0], w, h), default=None)
        if best is None:
            ok = False
            continue
        print(f"  {r['label']} vs ours {best['label']}: {stats(best['landmarks'], r['landmarks'], w, h)}"
              f"  (one model pixel = {best['detectionRoi'][2] / 224:.2f} image px)")
        ok &= best["label"] == r["label"]
    if "matte" in ours and "matte" in ref:
        # Needs numpy and Pillow (the MediaPipe venv has both).
        import numpy as np
        from PIL import Image
        a = np.asarray(Image.open(ours["matte"]), np.float32) / 255
        b = np.asarray(Image.open(ref["matte"]).resize(a.shape[::-1], Image.BILINEAR), np.float32) / 255
        inter = np.logical_and(a > 0.5, b > 0.5).sum()
        union = np.logical_or(a > 0.5, b > 0.5).sum() or 1
        print(f"matte: mean |diff| {np.abs(a - b).mean():.4f}, IoU at 0.5 {inter / union:.4f}, "
              f"person {100 * (a > 0.5).mean():.1f}% (MediaPipe {100 * (b > 0.5).mean():.1f}%)")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
