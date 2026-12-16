"""Compares danji_clip_eval's output with MediaPipe's on the same clip (M2.7, P6).

    python compare_clip.py <danji.jsonl> <mediapipe.jsonl> [--width 1920 --height 1080]

Per part (face, pose, left and right hand):
- found: frames where each side reports the part, and where both do;
- error: distance in pixels of the 1920x1080 frame between the two, median and
  p95 over the frames where both found it (pose: joints visible in both);
- jitter: median frame-to-frame acceleration |p[t+1] - 2 p[t] + p[t-1]| in pixels,
  for each side (lower is steadier; includes real motion, so compare the two).
Also the matte's person fraction and frame-to-frame IoU, and the gesture events.
"""
import json
import math
import sys
from statistics import median


def load(path):
    with open(path) as f:
        return [json.loads(line) for line in f if line.strip()]


def pct(values, q):
    if not values:
        return float("nan")
    s = sorted(values)
    return s[min(len(s) - 1, int(q * len(s)))]


def part_points(line, part):
    v = line.get(part)
    if v is None:
        return None
    return v["points"] if part == "face" else v


def main():
    args = sys.argv[1:]
    w = int(args[args.index("--width") + 1]) if "--width" in args else 1920
    h = int(args[args.index("--height") + 1]) if "--height" in args else 1080
    ours, ref = load(args[0]), load(args[1])
    n = min(len(ours), len(ref))
    print(f"{len(ours)} frames (Danji Cam), {len(ref)} (MediaPipe); comparing {n}")
    print(f"{'part':6} {'ours':>6} {'mp':>6} {'both':>6}   {'median px':>9} {'p95 px':>7}   jitter px ours / mp")
    for part in ("face", "pose", "left", "right"):
        found_o = sum(part_points(o, part) is not None for o in ours[:n])
        found_r = sum(part_points(r, part) is not None for r in ref[:n])
        errors = []
        both = 0
        for o, r in zip(ours[:n], ref[:n]):
            po, pr = part_points(o, part), part_points(r, part)
            if po is None or pr is None:
                continue
            both += 1
            for a, b in zip(po, pr):
                if part == "pose" and (a[2] < 0.5 or b[2] < 0.5):
                    continue
                errors.append(math.hypot((a[0] - b[0]) * w, (a[1] - b[1]) * h))

        def jitter(lines):
            acc = []
            for prev, cur, nxt in zip(lines, lines[1:], lines[2:]):
                p0, p1, p2 = (part_points(x, part) for x in (prev, cur, nxt))
                if p0 is None or p1 is None or p2 is None:
                    continue
                d = [math.hypot((c[0] - 2 * b[0] + a[0]) * w, (c[1] - 2 * b[1] + a[1]) * h)
                     for a, b, c in zip(p0, p1, p2)]
                acc.append(median(d))
            return median(acc) if acc else float("nan")

        print(f"{part:6} {found_o:6} {found_r:6} {both:6}   {pct(errors, 0.5):9.2f} {pct(errors, 0.95):7.2f}"
              f"   {jitter(ours[:n]):.2f} / {jitter(ref[:n]):.2f}")

    person = [o["person"] for o in ours if "person" in o]
    ious = [o["matteIoU"] for o in ours if "matteIoU" in o]
    if person:
        print(f"matte: person {100 * median(person):.1f}% median; frame-to-frame IoU median {median(ious):.3f},"
              f" p5 {pct(ious, 0.05):.3f}, min {min(ious):.3f}")
    events = [(o["i"], o["t"], e) for o in ours for e in o.get("events", []) if e["phase"] == "begin"]
    print(f"gestures ({len(events)}):")
    for i, t, e in events:
        print(f"  {t:7.2f} s  frame {i:5}  {e['gesture']} ({e['hand']})")


if __name__ == "__main__":
    main()
