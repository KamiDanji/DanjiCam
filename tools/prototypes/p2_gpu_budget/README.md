# P2 — D3D11 pipeline budget (throwaway prototype)

Times one 1080p60 output frame on the GPU: camera NV12 upload → conversion to
the working format → 8 full-screen effect passes → NV12 output → staging
readback. It also counts heap allocations and texture and view creations per
frame. It uses the engine's `GpuDevice` and `TexturePool`. Results: `docs/prototypes/P2.md`.

```
danji_gpu_budget [--working rgba16f|rgba8] [--camera 4k30|1080p60]
                 [--seconds N] [--unpaced] [--deferred]
```

- `--working`: the format of the working targets (default `rgba16f`).
- `--camera`: the camera frame's size and rate. At 4k30, a new frame is uploaded every other output frame.
- `--deferred`: records the passes on a deferred context and executes them on
  the immediate one, as the Compose and Output threads will.
- `--unpaced`: renders as fast as possible instead of at 60 fps.

Shaders are compiled at startup from `pipeline.hlsl` with `D3DCompileFromFile`;
the source path is built into the exe. The camera frame is synthetic, so no camera is needed.
Use a Release build for CPU numbers: Debug's iterator checks inflate them.
