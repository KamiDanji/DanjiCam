# gpu — `include/danji/gpu/{gpu_frame,gpu_device,texture_pool}.h`

- `GpuFrame` holds a pooled `ID3D11Texture2D` on the single engine device, plus id, capture time, size and format.
- `GpuFramePtr = shared_ptr<const GpuFrame>`. The deleter returns the texture to `TexturePool`, so no per-frame allocations happen in steady state.
- Consumers must not write to a frame's texture. They must not keep a frame past the current processing step, because pools are bounded and capture starves when consumers hoard frames.
- Contexts: the immediate context belongs to the output thread. The compose thread records into its own deferred context, and its command lists are executed by the output thread (ARCHITECTURE §5).
- On device loss, every `GpuFramePtr` becomes invalid. The pipeline drains and drops them before recreating the device.

## GpuDevice (`gpu_device.h`)
- `GpuDevice::create(options)` uses the high-performance hardware adapter (`DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE`, skipping software adapters) or WARP. It requires feature level 11_1, `ID3D11Device5` and `ID3D11DeviceContext4`, and fails with an `Error` otherwise.
- `videoSupport` (default on) adds `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` and multithread protection, which Media Foundation needs to share the device (ADR-0004). Tests use WARP with `videoSupport = false`.
- `debugLayer` falls back silently when the Graphics Tools optional feature is not installed.
- `removedReason()` is thread-safe and reports device loss (ARCHITECTURE §10).

## TexturePool (`texture_pool.h`)
- `acquire(desc, id, captureTime)` returns a `shared_ptr<GpuFrame>` that the producer may write to. Publishing it as a `GpuFramePtr` makes it read-only for consumers. The texture returns to the pool when the last reference drops.
- Each `TextureDesc` has a hard limit (`maxTexturesPerDesc`). When the limit is reached, `acquire` fails with `ResourceExhausted` instead of growing, so frame hoarding shows up as an error rather than VRAM growth.
- `texturesCreated()` lets tests assert zero creations in steady state. `trim()` releases idle textures. Frames may outlive the pool object.
- Thread-safe. The `GpuFrame` control block is still a small heap allocation per acquire. GPU resources are never created in steady state.

Planned for M1: `ColorConverter` (NV12/YUY2/BGRA → RGBA16F, RGBA16F → NV12 BT.709).
