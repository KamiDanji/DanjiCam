# Gesture fixtures (M2.7)

Recorded Brio clips, turned into hand landmarks only by `tools/clip_eval` and
`tools/models/make_gesture_fixture.py` (see `tools/models/README.md`, Clips). Each
`.jsonl` file is replayed by `tests/unit/gesture/fixture_test.cpp`: its Begin events
must be exactly the gestures listed on its first line. No images, faces or bodies
are kept.
