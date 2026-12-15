// Danji Cam — compositor boundary (FR-11, FR-12).
// Contract header: see docs/api/compositor.md.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_frame.h>
#include <danji/tracking/tracking_types.h>
#include <danji/vfx/effect.h>

#include <memory>

namespace danji::compositor {

// Disappearance state (FR-12). Owned by the Compositor. INDEPENDENT of
// output::OutputSource (EM-04): neither is ever derived from the other.
enum class PresenceState : std::uint8_t { Visible, Disappearing, Disappeared, Reappearing };

struct CompositorInput {
    gpu::GpuFramePtr                                camera;     // required
    std::shared_ptr<const tracking::TrackingResult> tracking;   // may be null
    std::shared_ptr<const vfx::LayerStack>          layers;     // may be null (no effects)
    Timestamp                                       outputTime{};
};

// Threading (ARCHITECTURE §5): compose-thread only, recording into the compose
// thread's deferred context, EXCEPT requestDisappear/requestReappear/presence,
// which are thread-safe. Never called from the output thread. Owned by app::Pipeline.
class Compositor {
public:
    virtual ~Compositor() = default;

    // Records the Processed frame (RGBA16F, output resolution) into the deferred
    // context; the Pipeline finishes the command list and publishes it with the
    // returned frame. Never blocks on tracking. On error the output thread applies
    // the fault policy (ARCHITECTURE §7.4).
    [[nodiscard]] virtual Result<gpu::GpuFramePtr> compose(const CompositorInput& input) = 0;

    // Thread-safe: latch a request that the next compose() applies.
    virtual void requestDisappear() noexcept = 0;
    virtual void requestReappear() noexcept = 0;
    [[nodiscard]] virtual PresenceState presence() const noexcept = 0;  // thread-safe

    // Background plate for disappearance: capture now from the current camera frame
    // (user out of frame), or clear.
    virtual Result<void> captureBackgroundPlate(const gpu::GpuFramePtr& camera) = 0;
    virtual void clearBackgroundPlate() = 0;
};

}  // namespace danji::compositor
