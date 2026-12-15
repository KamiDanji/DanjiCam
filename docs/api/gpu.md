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

- Every pooled texture gets its views once, recycled with it: `srv`/`rtv` when the bind flags allow, and for NV12 one view per plane (`srv`/`rtv` = Y as R8, `srvUV`/`rtvUV` = chroma as R8G8). Consumers no longer create views per frame (P2).

## CpuNv12Frame (`cpu_frame.h`)
- An NV12 image in system memory with id, capture time, size, one pitch for both planes, and its colour encoding (`YuvMatrix` BT.601/BT.709, `fullRange`). `capture::CameraFrame` is this type. The Brio reports BT.601 full range at 1080p.

## ColorConverter (`color_converter.h`)
- Full-screen-triangle passes on the context passed in. Shaders are compiled offline by fxc (`resources/shaders/gpu/color.hlsl`). No allocation or resource creation per call.
- `nv12ToRgb`: NV12 planes to linear RGB, honouring the matrix and range, scaled with `ScaleMode::Fill` (crop) or `Fit` (bars). Minification of 1.5x or more takes 4 bilinear taps per pixel.
- `blit`: linear RGB to any target, scaled. An `_SRGB` target encodes on write.
- `rgbToNv12`: linear RGB to BT.709 limited-range NV12 (Y pass, then a half-size chroma pass).
- `drawUnavailable`: the "camera unavailable" frame.
- Pure helpers, unit-tested: `scaleRect(src, dst, mode)` and `yuvCoefficients(matrix, fullRange)`.
