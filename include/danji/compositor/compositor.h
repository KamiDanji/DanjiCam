// Danji Cam — compositor boundary (FR-11, FR-12).
// Contract header: see docs/api/compositor.md.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/gpu_frame.h>
#include <danji/tracking/tracking_types.h>
#include <danji/vfx/effect.h>
#include <danji/vfx/registry.h>

#include <memory>
#include <string_view>

namespace danji::compositor {

// Disappearance state (FR-12). Owned by the Compositor. INDEPENDENT of
// output::OutputSource (EM-04): neither is ever derived from the other.
enum class PresenceState : std::uint8_t { Visible, Disappearing, Disappeared, Reappearing };

struct CompositorInput {
    gpu::GpuFramePtr                                camera;     // required
    std::shared_ptr<const tracking::TrackingResult> tracking;   // may be null
    std::shared_ptr<const vfx::LayerStack>          layers;     // may be null (no effects)
    Timestamp                                       outputTime{};
    ID3D11DeviceContext3*                           context = nullptr;  // the compose thread's deferred context
    const vfx::IAssetResolver*                      assets = nullptr;   // may be null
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

    // Thread-safe: latch a request that the next compose() applies. Disappearing
    // needs a background plate; without one the request is ignored (logged).
    // A request in the middle of a transition reverses it from where it is.
    virtual void requestDisappear() noexcept = 0;
    virtual void requestReappear() noexcept = 0;
    [[nodiscard]] virtual PresenceState presence() const noexcept = 0;  // thread-safe

    // Any thread but the compose thread (it compiles shaders: slow). Creates and
    // prepares effects for the layers of `stack` that have none yet; compose()
    // adopts them when it first sees a snapshot with those layers. Call it before
    // handing the snapshot to the compose thread; a layer whose effect was not
    // prepared is skipped. Calls must not overlap.
    virtual void prepareLayers(const vfx::LayerStack& stack) = 0;

    // Thread-safe: the layer's effect sees a new trigger on the next compose
    // (EffectRenderContext::triggerGeneration, timeSinceTrigger).
    virtual void trigger(std::string_view layerId) = 0;

    // Background plate for disappearance (thread-safe latches). capture: the next
    // compose() copies its camera frame into the plate (the user is out of view).
    // clear: drops the plate; a user who is gone reappears at once.
    virtual void captureBackgroundPlate() noexcept = 0;
    virtual void clearBackgroundPlate() noexcept = 0;
    [[nodiscard]] virtual bool hasBackgroundPlate() const noexcept = 0;  // thread-safe
};

struct CompositorOptions {
    Size2D   outputSize{1920, 1080};
    Duration transition = std::chrono::milliseconds(500);  // the disappear / reappear dissolve
};

// The compositor (M3.1). Effects come from `registry`, which must outlive it.
// Without enabled layers compose() returns the camera frame itself (no GPU work).
[[nodiscard]] Result<std::unique_ptr<Compositor>> createCompositor(gpu::GpuDevice& device,
                                                                   const vfx::EffectRegistry& registry,
                                                                   const CompositorOptions& options = {});

}  // namespace danji::compositor
