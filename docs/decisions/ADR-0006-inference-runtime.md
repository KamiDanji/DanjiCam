# ADR-0006: ONNX Runtime as the inference API; execution provider deferred
- Status: **Proposed — gated on P5** (Q-01 resolved: NVIDIA RTX first). Not committed.
- Date: 2026-12-15
- Requirements: FR-09, FR-16, FR-17, FR-05

## Context
Candidates: ORT + CUDA EP, ORT + TensorRT-RTX EP, ORT + DirectML EP, and Windows ML. Windows ML is ORT-based with OS-managed EPs that are downloaded at runtime and need Win11 24H2+ for hardware EPs. Details are in TECHNOLOGY_EVALUATION §5.

## Proposed decision
- All tracking models use the ONNX format, and inference code targets the ONNX Runtime C++ API behind a private backend adapter in `src/tracking` (one concrete class per EP configuration; not a public abstraction).
- The shipping EP is selected after P5 against: latency, VRAM, first-run time, install size, D3D11 interop (zero-copy?), **offline operation (FR-16)**, and the vendor scope from Q-01.

## Consequences
The choice of model and the choice of EP are independent. Packaging (DLL sets) differs by EP and is decided with P5.
