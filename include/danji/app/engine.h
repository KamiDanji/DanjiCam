// Danji Cam — creates the real engine behind EngineController (M1.3).
// Contract header: see docs/api/app.md.
#pragma once

#include <danji/app/engine_controller.h>
#include <danji/core/types.h>
#include <danji/gpu/gpu_device.h>
#include <danji/output/output.h>

#include <chrono>
#include <memory>

namespace danji::app {

struct EngineOptions {
    output::OutputFormat output{};   // the output clock and every sink frame (1080p60)
    Size2D previewSize{1280, 720};   // PreviewSurface::size
    // Lists the synthetic test camera in cameras() (docs/api/app.md, engine.syntheticCamera).
    // It is selected at start only when no real camera is present.
    bool syntheticCamera = false;
    // Off: only the synthetic camera is listed and opened (tests, no-hardware runs).
    bool realCameras = true;
    // Turns on CameraControl::PreferFrameRate whenever a camera opens, so the
    // Brio keeps its frame rate in room light (P1). Restored when the camera closes.
    bool preferFrameRate = true;
    // Body, face, hand and expression tracking and the person matte (M2.4). Off on
    // a software adapter, where inference would be far too slow.
    bool tracking = true;
    // The "Danji Cam" virtual camera (M4): the sink feeding the transport and the
    // System-lifetime camera. Off in tests, which must not touch the real camera.
    bool virtualCamera = true;
    std::chrono::milliseconds statusInterval{250};  // onStatusChanged cadence
    std::chrono::milliseconds busyRetry{3000};      // reopen a camera held by another app
};

// Builds the pipeline on `device` (camera → output thread → preview), opens the
// first real camera in its default mode (1080p60 when offered) and starts the
// output clock. A missing or busy camera is not an error: the output then shows
// the "camera unavailable" frame and the engine reopens the camera when it
// arrives or is released. Fails only if the GPU side cannot be built.
[[nodiscard]] Result<std::unique_ptr<EngineController>> createEngine(
    std::unique_ptr<gpu::GpuDevice> device, const EngineOptions& options = {});

}  // namespace danji::app
