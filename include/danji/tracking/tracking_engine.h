// Danji Cam — tracking subsystem boundary (FR-09).
// Contract header: see docs/api/tracking.md. Inference runtime is PENDING P5/P6.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_frame.h>
#include <danji/tracking/tracking_types.h>

#include <memory>

namespace danji::tracking {

struct TrackingConfig {
    bool  bodyEnabled         = true;
    bool  faceEnabled         = true;
    bool  handsEnabled        = true;
    bool  expressionsEnabled  = true;
    bool  segmentationEnabled = true;
    float targetRateHz        = 30.f;  // governor may lower this
    float inputScale          = 1.f;   // governor may lower inference resolution
};

// Asynchronous, latest-wins tracking. Owned by app::Pipeline.
class ITrackingEngine {
public:
    virtual ~ITrackingEngine() = default;

    // Non-blocking. If inference is busy, replaces any pending frame (latest-wins).
    // Thread-safe.
    virtual void submit(gpu::GpuFramePtr frame) = 0;

    // Most recent completed result, or nullptr before the first. Thread-safe.
    // Never waits for inference: contends only on an O(1) pointer-copy lock
    // (LatestValue, docs/api/core.md).
    [[nodiscard]] virtual std::shared_ptr<const TrackingResult> latest() const = 0;

    // Applied before the next inference. Thread-safe.
    virtual void configure(const TrackingConfig& config) = 0;
};

}  // namespace danji::tracking
