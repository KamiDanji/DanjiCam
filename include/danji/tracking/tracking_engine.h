// Danji Cam — tracking subsystem boundary (FR-09).
// Contract header: see docs/api/tracking.md.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_frame.h>
#include <danji/tracking/tracking_types.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace danji::gpu {
class GpuDevice;
}

namespace danji::tracking {

struct TrackingConfig {
    bool  bodyEnabled         = true;
    bool  faceEnabled         = true;
    bool  handsEnabled        = true;
    bool  expressionsEnabled  = true;
    bool  segmentationEnabled = true;
    float targetRateHz        = 30.f;  // governor may lower this
    float inputScale          = 1.f;   // governor may lower inference resolution (not used before M5)
};

enum class TrackingState : std::uint8_t {
    Off,          // no tracking engine (disabled, software adapter, synthetic controller)
    Loading,      // the models are being prepared (TensorRT-RTX: up to ~20 s on a cold cache)
    Running,
    Unavailable,  // no GPU inference provider, or the models failed to load: see lastError
};

struct TrackingStatus {
    TrackingState state = TrackingState::Off;
    std::string   provider;          // "TensorRT-RTX" or "DirectML" once loaded
    float         rateHz = 0.f;      // results published per second (last second)
    float         latencyMs = 0.f;   // capture of the analysed frame -> result published
    float         latencyP95Ms = 0.f;  // the same, 95th percentile over the last second
    float         inferenceMs = 0.f; // one run: every model of the frame and decoding
    bool          degraded = false;  // the last result was degraded
    std::string   lastError;         // the last inference error; empty when none
};

// Asynchronous, latest-wins tracking. Owned by app::Pipeline.
class ITrackingEngine {
public:
    virtual ~ITrackingEngine() = default;

    // Output thread only, once per output tick, with the newest Clean frame (null
    // while there is none). Never waits for inference. It uses the device's
    // immediate context, which the output thread owns (ADR-0012):
    //  - publishes a result finished since the last call, drawing its matte;
    //  - if inference is idle and `frame` is new, prepares the model inputs from
    //    it and hands them over. Otherwise the frame is skipped (latest-wins).
    virtual void submit(gpu::GpuFramePtr frame) = 0;

    // Most recent completed result, or nullptr before the first. Thread-safe.
    // Never waits for inference: contends only on an O(1) pointer-copy lock
    // (LatestValue, docs/api/core.md).
    [[nodiscard]] virtual std::shared_ptr<const TrackingResult> latest() const = 0;

    // Applied before the next inference. Thread-safe.
    virtual void configure(const TrackingConfig& config) = 0;

    [[nodiscard]] virtual TrackingStatus status() const = 0;  // thread-safe snapshot
};

struct TrackingEngineOptions {
    std::filesystem::path modelDir;     // empty: "models" next to the executable
    std::filesystem::path trtCacheDir;  // empty: %LOCALAPPDATA%\DanjiCam\trt-cache
    bool                  allowTensorRt = true;  // false: DirectML only (tests; a fallback setting)
    // Called on the tracking thread when a run has finished, so the output thread
    // can call submit() at once (OutputEngine::wake) rather than at its next tick.
    // Must not block, and must stay valid until the engine is destroyed.
    std::function<void()> onRunFinished;
    TrackingConfig        config{};
};

// Starts the tracking thread, which loads the models in the background (status
// Loading, then Running or Unavailable). Fails only if the D3D11 side (shaders)
// cannot be built. `device` must outlive the engine.
[[nodiscard]] Result<std::unique_ptr<ITrackingEngine>> createTrackingEngine(gpu::GpuDevice& device,
                                                                            const TrackingEngineOptions& options = {});

}  // namespace danji::tracking
