// Danji Cam — output routing and sinks (FR-08, FR-14, FR-20, EM-01..04).
// Contract header: see docs/api/output.md. Virtual camera sink is PENDING P3/P4.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_frame.h>

#include <atomic>
#include <cstdint>

namespace danji::output {

// EM-01: two independently selectable sources.
enum class OutputSource : std::uint8_t { Processed, Clean };

struct OutputFormat {
    Size2D           size{1920, 1080};
    FrameRate        rate{60, 1};
    gpu::PixelFormat format = gpu::PixelFormat::NV12;
};

// Metadata attached to every emitted output frame.
struct OutputFrameInfo {
    std::uint64_t sequence = 0;
    Timestamp     outputTime{};
    OutputSource  requested = OutputSource::Processed;  // what the user selected
    OutputSource  effective = OutputSource::Processed;  // what was actually emitted (fault fallback)
};

// The single owner of the Clean/Processed selection (ADR-0010).
// setSource/source/toggle are lock-free (static_assert below) and callable from any
// thread (hotkey, UI, tray).
// The output thread samples the selection once per output tick.
class OutputRouter {
public:
    void setSource(OutputSource s) noexcept { source_.store(s, std::memory_order_release); }
    void toggle() noexcept {
        auto cur = source_.load(std::memory_order_acquire);
        while (!source_.compare_exchange_weak(
            cur, cur == OutputSource::Clean ? OutputSource::Processed : OutputSource::Clean,
            std::memory_order_acq_rel)) {}
    }
    [[nodiscard]] OutputSource source() const noexcept { return source_.load(std::memory_order_acquire); }

private:
    std::atomic<OutputSource> source_{OutputSource::Processed};
};
static_assert(std::atomic<OutputSource>::is_always_lock_free);

// A destination for finished output frames (virtual camera, preview, test capture).
// push() is called on the output thread with the routed frame in the working
// format (RGBA16F linear) at the output size; the sink converts to its own format.
// It MUST NOT block beyond a bounded copy/signal, and must not keep the frame.
class IVideoSink {
public:
    virtual ~IVideoSink() = default;
    virtual Result<void> open(const OutputFormat& format) = 0;
    virtual void push(const gpu::GpuFrame& frame, const OutputFrameInfo& info) = 0;
    virtual void close() noexcept = 0;
    [[nodiscard]] virtual bool connected() const noexcept = 0;  // e.g. a consumer is reading
};

}  // namespace danji::output
