# P5b — D3D11 → inference EP interop (throwaway prototype)

Proves that a tensor preprocessed by the engine on D3D11 can reach the
TensorRT-RTX and DirectML execution providers without a CPU round trip, and
compares that with the readback path. Results: `docs/prototypes/P5.md` (P5b section).

```
danji_inference_interop --model <NHWC float model>.onnx --ep trtrtx|dml [--frames N]
```

How it works:
- A compute shader samples a 1920×1080 "camera" texture into a **shared D3D11
  `R32_FLOAT` texture** of (W·3)×H texels holding the NHWC tensor. D3D11 can't
  share buffers in either direction (`E_INVALIDARG`), so a texture carries the tensor.
- A **shared D3D12 fence** is opened in D3D11 (`OpenSharedFence`), in D3D12 and
  in CUDA. D3D11 signals it after the dispatch, and the EP side waits on the GPU.
- **TensorRT-RTX:** CUDA (driver API from `nvcuda.dll`, no toolkit) imports the
  texture as an array. `cuMemcpy2DAsync` on the EP's user compute stream
  copies it into a linear tensor bound with ORT IO binding.
- **DirectML:** D3D12 opens the texture. `CopyTextureRegion` on DirectML's
  own queue copies it into a buffer, which is wrapped with
  `CreateGPUAllocationFromD3DResource`. The row pitch must be a multiple of
  256 bytes (W = 256 is fine, W = 224 is not).
- Before timing, the first frame goes through both paths with outputs read
  back, and the outputs are compared.

Windows ML 2.6.93 (ONNX Runtime and DirectML) comes from NuGet through
FetchContent, pinned by SHA-256. Its DLLs are copied next to the exe because
System32 has an older `onnxruntime.dll`. The TensorRT-RTX EP comes from the
Windows ML catalog (`WinMLEpEnsureReady`).

Models: see `tools/prototypes/p5_inference/README.md`. Use
`mp_selfie_multiclass_trt.onnx` (with the Resize patch) for TensorRT-RTX.
