# ADR-0012: Threading, bounded queues, and an output-clock-driven render loop
- Status: Accepted (2026-12-15)
- Date: 2026-12-15
- Requirements: FR-07, FR-08, FR-17; principles (bounded queues, monotonic timestamps)

## Decision
- Threads: UI, Hotkey, Capture, Tracking (1..n), Compose, Output. Thread roles and MMCSS classes are in ARCHITECTURE §5.
- Composition runs on its own Compose thread and publishes finished Processed packages (command list + target). The Output thread consumes them and never waits on the Compose thread, so the Clean path is independent of composition (ADR-0010).
- The output loop runs from a 60 Hz high-resolution waitable timer and uses the latest camera frame. Capture rate (30 or 60) and output rate (60) are decoupled.
- All frame queues are `BoundedQueue<T>` with capacity ≤ 3 and drop-oldest. Tracking and state handoff uses `LatestValue<T>`.
- All timing uses `std::chrono::steady_clock` (QPC). MF sample times are mapped into this domain. Tracking results carry their source capture timestamp, and the compositor extrapolates to output time.
- The D3D11 immediate context is used only on the Output thread. The Compose thread records into its own deferred context.

## Revision history
- 2026-12-15: split Compose from the former Render/Output thread after review of PR #1. Synchronous composition on the output thread let a stalled compositor block the emergency Clean path.

## Consequences
There is no unbounded latency growth and no back-pressure into the camera driver. Effects animate at 60 Hz even with 30 Hz capture.
