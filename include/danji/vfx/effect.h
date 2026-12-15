// Danji Cam — VFX effect contract (FR-11, FR-13). Implemented by Antigravity in src/vfx.
// Contract header: see docs/api/vfx.md.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_frame.h>
#include <danji/tracking/tracking_types.h>

#include <d3d11_4.h>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace danji::vfx {

using ParamValue = std::variant<bool, float, std::array<float, 2>, std::array<float, 4> /*color*/,
                                std::string /*asset id / enum*/>;

struct ParamSpec {
    std::string id;
    std::string displayName;
    ParamValue  defaultValue;
    float       min = 0.f, max = 1.f;   // numeric params
    bool        animatable = true;
};

enum class QualityTier : std::uint8_t { Low, Medium, High };
enum class BlendMode   : std::uint8_t { Normal, Add, Screen, Multiply, Overlay };

enum class AnchorKind : std::uint8_t { Screen, BodyJoint, Face, LeftHand, RightHand, Silhouette };
struct Anchor {
    AnchorKind kind = AnchorKind::Screen;
    std::uint8_t index = 0;  // BodyJoint value / hand landmark index when applicable
};

// Everything an effect may read during render. Valid only for the duration of render().
struct EffectRenderContext {
    ID3D11DeviceContext3*           context = nullptr;   // compose thread's DEFERRED context
    const gpu::GpuFrame*            camera = nullptr;    // current camera frame (read-only)
    ID3D11ShaderResourceView*       sceneBelow = nullptr; // composite of layers below this one
    ID3D11RenderTargetView*         target = nullptr;     // this layer's output (RGBA16F premultiplied)
    const tracking::TrackingResult* tracking = nullptr;   // extrapolated to outputTime; may be null
    Timestamp                       outputTime{};
    Duration                        timeSinceTrigger{};   // for one-shot effects
    QualityTier                     quality = QualityTier::High;
    const std::map<std::string, ParamValue>* params = nullptr;
};

// Rules (enforced in review): no CPU readbacks, no blocking, no resource
// creation inside render(), no references kept to context data after return.
// ctx.context is a deferred context: Map only dynamic resources with
// WRITE_DISCARD/NO_OVERWRITE; no queries, fences or Flush.
class IEffect {
public:
    virtual ~IEffect() = default;
    [[nodiscard]] virtual std::string_view typeId() const noexcept = 0;   // e.g. "danji.aura"
    [[nodiscard]] virtual std::vector<ParamSpec> parameters() const = 0;
    // Create GPU resources once (or after device loss).
    virtual Result<void> prepare(ID3D11Device5& device) = 0;
    virtual void render(const EffectRenderContext& ctx) = 0;
    virtual void release() noexcept = 0;  // drop GPU resources (device loss / unload)
};

using EffectFactory = std::function<std::unique_ptr<IEffect>()>;

// One layer in the stack. LayerStack is an immutable value snapshot handed to
// the compose thread each frame (UI edits produce a new snapshot).
struct Layer {
    std::string id;
    std::string effectType;
    bool        enabled = true;
    float       opacity = 1.f;
    BlendMode   blend = BlendMode::Normal;
    Anchor      anchor{};
    std::map<std::string, ParamValue> params;
};

struct LayerStack {
    std::vector<Layer> layers;  // bottom to top
};

}  // namespace danji::vfx
