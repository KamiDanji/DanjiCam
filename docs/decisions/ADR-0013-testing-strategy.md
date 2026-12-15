# ADR-0013: GoogleTest + WARP-based GPU tests
- Status: Accepted (2026-12-15)
- Date: 2026-12-15

## Decision
- GoogleTest for all C++ tests, registered with CTest (`gtest_discover_tests`).
- GPU tests create a D3D11 device on the WARP adapter, render, and compare against golden images with tolerance. They run on hosted CI.
- `SyntheticCameraSource` and `CaptureSink` make the pipeline testable end to end without hardware.
- Virtual camera, Discord, tracking accuracy and the gaming matrix are release-gate tests on a self-hosted or manual machine.
- Test labels: `unit`, `gpu`, `integration`, `hardware` (CI excludes `hardware`).
