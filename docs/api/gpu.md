# gpu — `include/danji/gpu/gpu_frame.h`

- `GpuFrame` holds a pooled `ID3D11Texture2D` on the single engine device, plus id, capture time, size and format.
- `GpuFramePtr = shared_ptr<const GpuFrame>`. The deleter returns the texture to `TexturePool`, so no per-frame allocations happen in steady state.
- Consumers must not write to a frame's texture. They must not keep a frame past the current processing step, because pools are bounded and capture starves when consumers hoard frames.
- Contexts: the immediate context belongs to the output thread. The compose thread records into its own deferred context, and its command lists are executed by the output thread (ARCHITECTURE §5).
- On device loss, every `GpuFramePtr` becomes invalid. The pipeline drains and drops them before recreating the device.

Planned for M0: `GpuDevice` (creation on a hardware or WARP adapter, feature level 11_1, `ID3D11Device5` required), `TexturePool`, `ColorConverter` (NV12/YUY2/BGRA → RGBA16F, RGBA16F → NV12 BT.709).
