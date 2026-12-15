// Danji Cam — VFX effect contract (FR-11, FR-13). Implemented by Antigravity in src/vfx.
// Contract header: see docs/api/vfx.md.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_frame.h>
#include <danji/tracking/tracking_types.h>

#include <d3d11_4.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace danji::vfx {

using ParamValue = std::variant<bool, std::int32_t, float, std::array<float, 2>,
                                std::array<float, 4> /*color*/,
                                std::string /*asset id / enum*/>;

// Transparent comparator allows zero-allocation std::string_view lookups in render().
using ParamMap = std::map<std::string, ParamValue, std::less<>>;

// UI widget hint for auto-generated editor controls (FR-13).
enum class ParamHint : std::uint8_t { Default, Color, Enum, AssetImage, Vec2, Integer };

struct ParamSpec {
    std::string              id;
    std::string              displayName;
    std::string              group;         // optional inspector section name
    ParamValue               defaultValue;
    ParamHint                hint = ParamHint::Default;
    float                    min  = 0.f;    // numeric bounds
    float                    max  = 1.f;
    float                    step = 0.f;    // 0 = continuous
    std::vector<std::string> enumOptions;   // valid choices when hint == ParamHint::Enum
    bool                     animatable = true;
};

enum class QualityTier : std::uint8_t { Low, Medium, High };
enum class BlendMode   : std::uint8_t { Normal, Add, Screen, Multiply, Overlay };

enum class AnchorKind : std::uint8_t { Screen, BodyJoint, Face, LeftHand, RightHand, Silhouette };
struct Anchor {
    AnchorKind   kind  = AnchorKind::Screen;
    std::uint8_t index = 0;  // BodyJoint value / hand landmark index when applicable
};

// Read-only lookup for custom imported GPU textures (FR-13).
// Valid on the compose thread for the duration of render().
// Ownership: the returned SRV is borrowed and valid until render() returns; the
// caller must NOT Release() it or retain it across frames. Missing or unloaded
// asset IDs return nullptr, which the effect must handle safely (e.g. skip draw).
class IAssetResolver {
public:
    virtual ~IAssetResolver() = default;
    [[nodiscard]] virtual ID3D11ShaderResourceView* resolveTexture(
        std::string_view assetId) const noexcept = 0;
};

// Static metadata describing a registered effect for the Effect Library and
// VFX Editor UI without instantiating GPU resources.
struct EffectDescriptor {
    std::string            typeId;          // e.g. "danji.heart_particles"
    std::string            displayName;     // e.g. "Heart Particles"
    std::string            category;        // e.g. "Particles", "Aura", "Lighting"
    std::string            description;
    BlendMode              defaultBlend    = BlendMode::Normal;
    Anchor                 defaultAnchor{};
    bool                   supportsTrigger = false;
    std::vector<ParamSpec> parameters;
};

// Everything an effect may read during render(). Valid only for the duration of render().
struct EffectRenderContext {
    ID3D11DeviceContext3*           context           = nullptr;  // compose thread's deferred context
    const gpu::GpuFrame*            camera            = nullptr;  // current camera frame (read-only)
    ID3D11ShaderResourceView*       cameraSrv         = nullptr;  // SRV for camera (working format)
    ID3D11ShaderResourceView*       sceneBelow        = nullptr;  // composite of layers below this one
    ID3D11RenderTargetView*         target            = nullptr;  // this layer's output (RGBA16F premultiplied)
    Size2D                          targetSize{};                 // dimensions of target
    const tracking::TrackingResult* tracking          = nullptr;  // extrapolated to outputTime; may be null
    ID3D11ShaderResourceView*       segmentationSrv   = nullptr;  // SRV for tracking->segmentation; may be null
    const IAssetResolver*           assets            = nullptr;  // borrowed per-frame asset snapshot; may be null
    Timestamp                       outputTime{};
    Duration                        deltaTime{};                  // clamped step since previous compose tick
    std::uint64_t                   frameIndex        = 0;        // monotonic output frame counter
    std::optional<Duration>         timeSinceTrigger;             // nullopt if never triggered
    std::uint64_t                   triggerGeneration = 0;        // increments on each TriggerEffect event
    QualityTier                     quality           = QualityTier::High;
    Anchor                          anchor{};                     // this layer's anchor
    const ParamMap*                 params            = nullptr;  // this layer's parameters
};

// One IEffect instance is owned per Layer::id by the compositor so stateful
// effects (e.g. GPU particle buffers) maintain independent per-layer state.
//
// Rules (enforced in review, ADR-0012):
// - Deferred context only: Map only dynamic resources with WRITE_DISCARD or
//   NO_OVERWRITE; no queries, fences, or Flush.
// - No CPU readbacks, no blocking, no GPU resource creation, and no heap
//   allocations anywhere inside render().
// - Keep no references to context pointers or borrowed SRVs after render() returns.
class IEffect {
public:
    virtual ~IEffect() = default;
    [[nodiscard]] virtual std::string_view typeId() const noexcept = 0;   // e.g. "danji.aura"
    [[nodiscard]] virtual std::vector<ParamSpec> parameters() const = 0;

    // Create GPU resources once (or after device loss) for the given output size.
    virtual Result<void> prepare(ID3D11Device5& device, Size2D outputSize) = 0;
    // Update size-dependent GPU resources if output resolution changes without device loss.
    virtual Result<void> resize(ID3D11Device5& /*device*/, Size2D /*outputSize*/) { return {}; }
    // Clear transient simulation state (e.g. particles on layer re-enable or preset switch).
    virtual void reset() noexcept {}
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
    BlendMode   blend   = BlendMode::Normal;
    Anchor      anchor{};
    ParamMap    params;
};

struct LayerStack {
    std::vector<Layer> layers;  // bottom to top
};

}  // namespace danji::vfx
