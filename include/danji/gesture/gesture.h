// Danji Cam — gesture recognition and mapping boundary (FR-10, FR-12).
// Contract header: see docs/api/gesture.md.
#pragma once

#include <danji/core/types.h>
#include <danji/tracking/tracking_types.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace danji::gesture {

// Stable string id, e.g. "builtin.open_palm", "builtin.snap_motion", "user.my_pose".
struct GestureId {
    std::string value;
    friend bool operator==(const GestureId&, const GestureId&) = default;
};

// Catalog entry for the gesture mapping UI (FR-10).
struct GestureDescriptor {
    GestureId   id;
    std::string displayName;   // e.g. "Open palm"
    std::string description;   // how to perform it
    bool        supportsHold = false;  // emits Hold events while sustained
};

enum class GesturePhase : std::uint8_t { Begin, Hold, End };

struct GestureEvent {
    GestureId    gesture;
    GesturePhase phase = GesturePhase::Begin;
    float        confidence = 0.f;
    Timestamp    time{};             // source capture time of the triggering frame
    std::optional<tracking::Handedness> hand;  // the subject's hand that made it (anatomical)
};

// The built-in catalog (M2.5): open palm, fist, peace, thumbs up, point, pinch
// (static, with Hold), wave and swipe left/right (instant: Begin and End together).
[[nodiscard]] std::vector<GestureDescriptor> builtinGestures();

// ---- Actions a mapping can trigger --------------------------------------
// NOTE: there is intentionally no "emergency output" action (ADR-0010, Q-05).
struct TriggerEffect  { std::string layerId; };
struct ToggleLayer    { std::string layerId; };
struct SetLayerParam  { std::string layerId; std::string param; float value = 0.f; };
struct Disappear      {};
struct Reappear       {};
struct SwitchPreset   { std::string presetId; };

using Action = std::variant<TriggerEffect, ToggleLayer, SetLayerParam, Disappear, Reappear, SwitchPreset>;

struct GestureMapping {
    GestureId    gesture;
    GesturePhase phase = GesturePhase::Begin;
    float        minConfidence = 0.7f;
    Duration     cooldown = std::chrono::milliseconds(500);
    Action       action;
};

// Deterministic, CPU-only, single-threaded. Owned by app::Pipeline.
class GestureRecognizer {
public:
    GestureRecognizer();
    ~GestureRecognizer();
    GestureRecognizer(const GestureRecognizer&) = delete;
    GestureRecognizer& operator=(const GestureRecognizer&) = delete;

    // Feed results in capture-time order; returns events detected by this update.
    // A static gesture begins after it is held steadily (about 150 ms), emits Hold
    // on every later update while it lasts, and ends shortly after it is released
    // or the hand is lost. Hysteresis keeps it from flickering at the threshold.
    [[nodiscard]] std::vector<GestureEvent> update(const tracking::TrackingResult& result);
    void reset();

private:
    struct State;
    std::unique_ptr<State> state_;
};

// Resolves events to actions using user mappings (cooldowns, confidence).
class GestureMapper {
public:
    void setMappings(std::vector<GestureMapping> mappings);
    [[nodiscard]] std::vector<Action> resolve(const std::vector<GestureEvent>& events);

private:
    std::vector<GestureMapping>          mappings_;
    std::vector<std::optional<Timestamp>> lastFired_;  // per mapping
};

}  // namespace danji::gesture
