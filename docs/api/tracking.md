# tracking — `include/danji/tracking/*.h`

- **Canonical types** (`tracking_types.h`): model-independent. The body skeleton has 33 named joints (a superset convenient for both candidate model families), hands have 21 points, expressions are ARKit-style channels where unsupported channels are `nullopt`, and the segmentation matte is a GPU texture.
- Coordinates are normalized to the **source frame** (`x, y ∈ [0,1]`). Aspect correction is the consumer's responsibility.
- `ITrackingEngine`:
  - `submit()` is non-blocking and latest-wins. Frames submitted while busy replace the pending one.
  - `latest()` returns the most recent result and never waits for inference. It contends only on `LatestValue`'s O(1) pointer-copy lock (see core.md). The compositor extrapolates it to output time using `sourceCaptureTime`.
  - `configure()` lets the governor lower the rate or resolution and disable parts.
- `degraded = true` means a partial or throttled result. Effects should fade instead of snapping.
- The inference runtime (ADR-0006) and models (ADR-0007) are **not committed**. They live behind this interface.
