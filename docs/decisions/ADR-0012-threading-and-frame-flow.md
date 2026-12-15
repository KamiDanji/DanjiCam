# ADR-0012: Threading, bounded queues, and an output-clock-driven render loop
- Status: Proposed
- Date: 2026-12-15
- Requirements: FR-07, FR-08, FR-17; principles (bounded queues, monotonic timestamps)

## Decision
- Threads: UI, Hotkey, Capture, Tracking (1..n), Render/Output. Thread roles and MMCSS classes are in ARCHITECTURE §5.
- The render loop runs from a 60 Hz high-resolution waitable timer and uses the latest camera frame. Capture rate (30 or 60) and output rate (60) are decoupled.
- All frame queues are `BoundedQueue<T>` with capacity ≤ 3 and drop-oldest. Tracking and state handoff uses `LatestValue<T>`.
- All timing uses `std::chrono::steady_clock` (QPC). MF sample times are mapped into this domain. Tracking results carry their source capture timestamp, and the compositor extrapolates to output time.
- The D3D11 immediate context is used only on the render thread.

## Consequences
There is no unbounded latency growth and no back-pressure into the camera driver. Effects animate at 60 Hz even with 30 Hz capture.
