"""Turns danji_clip_eval output into a gesture test fixture (M2.7): hands only,
plus the gestures the clip is expected to produce, in order.

    python make_gesture_fixture.py <danji.jsonl> <fixture.jsonl> <gesture>[:<hand>] ...

Example: ... builtin.open_palm:right builtin.fist:right builtin.wave:left
The first line holds {"expect": [...], "width": 1920, "height": 1080}; then one line
per frame with "t" (seconds) and "left"/"right" hand points. Nothing of the face,
body or image is kept.
"""
import json
import sys


def main():
    src, dst, expected = sys.argv[1], sys.argv[2], sys.argv[3:]
    expect = []
    for item in expected:
        gesture, _, hand = item.partition(":")
        expect.append({"gesture": gesture, "hand": hand or None})
    with open(src) as f, open(dst, "w", newline="\n") as out:
        out.write(json.dumps({"expect": expect, "width": 1920, "height": 1080}) + "\n")
        for line in f:
            frame = json.loads(line)
            kept = {"t": frame["t"]}
            for side in ("left", "right"):
                if side in frame:
                    kept[side] = frame[side]
            out.write(json.dumps(kept, separators=(",", ":")) + "\n")


if __name__ == "__main__":
    main()
