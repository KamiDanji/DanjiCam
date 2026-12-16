// Danji Cam — the output thread: 60 Hz clock, camera upload, Clean path, routing, sinks
// (FR-08, FR-20, ARCHITECTURE §5, §7). Contract: see docs/api/output.md.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/cpu_frame.h>
#include <danji/gpu/gpu_device.h>
#include <danji/output/output.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace danji::output {

struct OutputEngineOptions {
    OutputFormat format{};  // size and rate of the output clock and of every sink frame
    // Without a new camera frame for this long, the output shows the
    // "camera unavailable" frame (ARCHITECTURE §10). Until then it repeats the last.
    std::chrono::milliseconds cameraTimeout{1000};
};

struct OutputStats {
    std::uint64_t sequence = 0;        // output frames emitted
    float         outputFps = 0.f;     // over the last second
    std::uint64_t lateTicks = 0;       // ticks that started more than one period late
    std::uint64_t cameraFrames = 0;    // camera frames uploaded
    bool          cameraAvailable = false;
    OutputSource  effectiveSource = OutputSource::Processed;
    // GPU textures created so far (Clean frames, upload texture, unavailable frame).
    // Flat in steady state: textures are created only on start and on a camera size change.
    std::uint64_t texturesCreated = 0;
};

// Owns the output thread, the only user of the device's immediate context
// (ADR-0012). Each tick:
//   1. uploads the newest submitted camera frame, if any, and converts it to the
//      working format at the output size (the Clean frame);
//   2. reads OutputRouter::source() once and picks the frame to emit;
//   3. calls the frame tap, if any (tracking, M2.4);
//   4. pushes the frame to every sink, then flushes.
// Until the compositor exists (M3) Processed has no effects layer, so it emits
// the Clean frame with effective = Processed.
class OutputEngine {
public:
    [[nodiscard]] static Result<std::unique_ptr<OutputEngine>> create(gpu::GpuDevice& device, OutputRouter& router,
                                                                      const OutputEngineOptions& options);
    ~OutputEngine();  // stops the thread
    OutputEngine(const OutputEngine&) = delete;
    OutputEngine& operator=(const OutputEngine&) = delete;

    // Before start() only. Sinks must outlive stop(); they are opened by start().
    void addSink(IVideoSink& sink);

    // Called on the output thread every tick with the newest Clean frame (null
    // while the camera is unavailable). It may use the immediate context and must
    // not block. The tracking engine's submit() (M2.4). Before start() only.
    using FrameTap = std::function<void(const gpu::GpuFramePtr& clean)>;
    void setFrameTap(FrameTap tap);
    // Any thread, never blocks: the output thread runs the frame tap once more
    // before its next tick (with the same Clean frame), without emitting a frame.
    // Tracking calls it when a run finishes, so the result is published at once
    // instead of at the next tick. Safe to call after stop(), until destruction.
    void wake() noexcept;
    Result<void> start();
    void stop() noexcept;  // no sink is called after it returns; safe to call twice

    // Any thread, never blocks on the output thread. Latest wins: a frame not
    // yet uploaded is replaced (and released) by a newer one.
    void submitCameraFrame(gpu::CpuNv12FramePtr frame);

    [[nodiscard]] OutputStats stats() const;  // thread-safe snapshot
    [[nodiscard]] const OutputEngineOptions& options() const noexcept;

private:
    OutputEngine();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace danji::output
