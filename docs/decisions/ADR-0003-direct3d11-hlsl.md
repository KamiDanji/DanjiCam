# ADR-0003: Direct3D 11 + HLSL (SM 5.0) as the GPU API
- Status: Accepted (2026-12-15)
- Date: 2026-12-15
- Requirements: FR-05, FR-03, FR-08, FR-11

## Context
The GPU API must interoperate with Media Foundation capture (D3D11 device manager), Qt 6 RHI (D3D11 default on Windows), and an ML runtime that might use CUDA or D3D12. It must also be testable in CI without a GPU.

## Decision
- Direct3D 11, feature level 11_1, requiring `ID3D11Device5` (shared fences).
- HLSL Shader Model 5.0, compiled offline with FXC at build time for built-in shaders and with `D3DCompile` at runtime only for development hot reload.
- Working color format: RGBA16F linear, output NV12 BT.709. Confirmed by P2 (`docs/prototypes/P2.md`): the full frame (upload, conversion, 8 effect passes, NV12 output, readback) takes about 1.5 ms p50 and 4 ms p99 of GPU time on an RTX 4070. RGBA16F costs about 0.5 ms more than RGBA8.
- One immediate context, owned by the output thread. Composition is recorded on a deferred context on the compose thread and executed by the output thread (ADR-0012).

## Alternatives
- *D3D12*: better scheduling and native DirectML interop, but much higher complexity, and MF and Qt would need interop layers. Revisit if P5 selects the DirectML EP and D3D11↔D3D12 sharing proves too costly.
- *Vulkan*: no native MF interop, and not idiomatic for the Windows camera stack.

## Consequences
No SM6 features (wave ops, 16-bit types). WARP gives deterministic CI tests. CUDA interop is straightforward if the CUDA or TensorRT EP is chosen.
