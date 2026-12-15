# ADR-0006: Windows ML (ONNX Runtime) with TensorRT-RTX, falling back to DirectML
- Status: **Accepted** (owner, 2026-12-15) after P5. D3D11 interop proven in P5b. See `docs/prototypes/P5.md`.
- Date: 2026-12-15
- Requirements: FR-09, FR-16, FR-17, FR-05

## Context
Candidates: ORT + CUDA EP, ORT + TensorRT-RTX EP, ORT + DirectML EP, and Windows ML. Windows ML is ORT-based with OS-managed EPs that are downloaded at runtime and need Win11 24H2+ for hardware EPs. Details are in TECHNOLOGY_EVALUATION §5.

## Decision
- All tracking models use the ONNX format. Inference code targets the ONNX Runtime C++ API behind a private backend adapter in `src/tracking`, which is not a public abstraction.
- Runtime: **Windows ML, deployed self-contained** (about 41 MB: ONNX Runtime plus DirectML). It supports Windows 11 22H2+, so Q-02 is unchanged.
- EP order:
  1. **TensorRT-RTX** from the Windows ML EP catalog (Win11 24H2+, RTX 30-series+). It was fastest on every model in P5: set A tracking takes 4.1 ms per tracking frame against 7.1 ms on DirectML and 14.9 ms on CUDA. Windows downloads it once and shares it between apps, so our installer doesn't carry it.
  2. **DirectML**, built into Windows ML: offline, any supported OS, RTX 20-series and other vendors (Q-01's vendor-neutral path).
  3. CPU, for tests only.
- The **CUDA EP is rejected:** it was the slowest on nearly every model, and its install is 1.9 GB.
- The TensorRT-RTX runtime cache lives in `%LOCALAPPDATA%\DanjiCam\trt-cache`. A cold start takes about 20 s for the full model set and a warm start about 6 s, so tracking loads asynchronously and output never waits for it.
- Model pipeline rules: every model must load with `session.disable_cpu_ep_fallback` under both EPs, because a fallback is silent and costly (P5: 19.8 ms vs 1.45 ms). NMS stays out of model graphs, because TensorRT-RTX has no implementation of it.
- FR-16: the only network use is Windows' one-time EP download. Without it, the app works fully on DirectML. P5b verifies this with the network disabled.

## Consequences
- The model choice (ADR-0007) stays independent of this decision. Both EPs must pass each model's checks.
- `src/tracking` gets a Windows ML dependency (Windows App SDK ML NuGet package, self-contained). Packaging is updated in M2.
- R-06 (EP download vs FR-16) is mitigated by the DirectML fallback rather than eliminated.
- D3D11 → EP input without a CPU round trip is proven (P5b), with outputs bit-identical to the readback path. The carrier is a shared D3D11 texture, because D3D11 can't share buffers. One GPU copy per inference goes into the EP's tensor. The DirectML copy needs 256-byte-aligned rows, otherwise a D3D12 compaction pass.
