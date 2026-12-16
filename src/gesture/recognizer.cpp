// Danji Cam — rule-based gesture recognition and mapping (M2.5, FR-10).
#include "hand_pose.h"

#include <danji/gesture/gesture.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>

namespace danji::gesture {
namespace {

using namespace detail;
using namespace std::chrono_literals;

// Static gestures: a pose starts above kEnter and lasts while above kExit.
constexpr float    kEnter = 0.6f;
constexpr float    kExit = 0.35f;
constexpr Duration kMinHold = 150ms;    // a pose must be steady this long to begin
constexpr Duration kRelease = 120ms;    // ... and gone this long to end
constexpr Duration kHandTimeout = 300ms;  // a hand missing this long ends everything

// Dynamic gestures, on the palm centre (source-width units).
constexpr Duration kHistory = 1500ms;
constexpr Duration kSwipeWindow = 500ms;
constexpr float    kSwipeDistance = 0.18f;   // of the frame width
constexpr float    kSwipeStraightness = 0.5f;  // |dy| <= this * |dx|
constexpr float    kWaveAmplitude = 0.35f;   // palm sizes between turning points
constexpr int      kWaveTurns = 3;
constexpr float    kWaveOpen = 0.5f;         // open-palm score needed while waving
constexpr float    kJump = 2.5f;           // palm sizes in one update: another hand, not motion
constexpr Duration kSwipeCooldown = 700ms;
constexpr Duration kWaveCooldown = 1500ms;  // a wave that goes on is one event

constexpr std::array<const char*, kStaticCount> kStaticIds{
    "builtin.open_palm", "builtin.fist", "builtin.peace", "builtin.thumbs_up", "builtin.point", "builtin.pinch"};

struct Sample {
    Timestamp time;
    float     x = 0.f, y = 0.f;
    float     palmSize = 0.f;
    float     open = 0.f;
};

struct HandState {
    int                      pose = -1;  // the active static gesture, or -1
    float                    confidence = 0.f;
    std::optional<Timestamp> releasing;  // when the active pose fell below kExit
    int                      candidate = -1;
    Timestamp                candidateSince{};
    std::optional<Timestamp> lastSeen;
    std::deque<Sample>       history;
    std::optional<Timestamp> quietUntil;  // no dynamic gesture before this
};

GestureEvent event(const char* id, GesturePhase phase, float confidence, Timestamp t, tracking::Handedness hand) {
    return {GestureId{id}, phase, confidence, t, hand};
}

// Counts reversals of x: each turn needs `amplitude` of travel back from the
// last extreme. The first stroke sets the direction and is not a turn.
int turns(const std::deque<Sample>& h, float amplitude) {
    if (h.empty()) return 0;
    int   count = 0, direction = 0;
    float extreme = h.front().x;
    for (const Sample& s : h) {
        if (direction == 0) {
            if (std::abs(s.x - extreme) >= amplitude) {
                direction = s.x > extreme ? 1 : -1;
                extreme = s.x;
            }
        } else if ((s.x - extreme) * static_cast<float>(direction) > 0.f) {
            extreme = s.x;  // still going the same way
        } else if (std::abs(s.x - extreme) >= amplitude) {
            ++count;
            direction = -direction;
            extreme = s.x;
        }
    }
    return count;
}

}  // namespace

std::vector<GestureDescriptor> builtinGestures() {
    return {
        {{"builtin.open_palm"}, "Open palm", "All five fingers spread and straight, palm or back to the camera.", true},
        {{"builtin.fist"}, "Fist", "All fingers curled into the palm, thumb tucked or across.", true},
        {{"builtin.peace"}, "Peace", "Index and middle fingers up, ring and little fingers curled.", true},
        {{"builtin.thumbs_up"}, "Thumbs up", "Fingers curled, thumb straight and pointing up.", true},
        {{"builtin.point"}, "Point", "Index finger straight, the other fingers curled.", true},
        {{"builtin.pinch"}, "Pinch", "Thumb tip touching the index fingertip.", true},
        {{"builtin.wave"}, "Wave", "An open hand waved side to side (three or more turns).", false},
        {{"builtin.swipe_left"}, "Swipe left", "A hand moved quickly to your left (image right).", false},
        {{"builtin.swipe_right"}, "Swipe right", "A hand moved quickly to your right (image left).", false},
    };
}

struct GestureRecognizer::State {
    std::array<HandState, 2> hands;  // by tracking::Handedness
};

GestureRecognizer::GestureRecognizer() : state_(std::make_unique<State>()) {}
GestureRecognizer::~GestureRecognizer() = default;

void GestureRecognizer::reset() { *state_ = State{}; }

std::vector<GestureEvent> GestureRecognizer::update(const tracking::TrackingResult& result) {
    std::vector<GestureEvent> events;
    const Timestamp t = result.sourceCaptureTime;
    const float aspect = result.sourceSize.height > 0
                             ? static_cast<float>(result.sourceSize.width) / static_cast<float>(result.sourceSize.height)
                             : 16.f / 9.f;

    for (std::size_t side = 0; side < 2; ++side) {
        const auto      handedness = static_cast<tracking::Handedness>(side);
        HandState&      h = state_->hands[side];
        const tracking::Hand* hand = nullptr;
        if (result.subject) {
            const auto& opt = handedness == tracking::Handedness::Left ? result.subject->leftHand
                                                                        : result.subject->rightHand;
            if (opt) hand = &*opt;
        }

        if (hand == nullptr) {
            // Lost: end the pose once the hand has been gone long enough.
            if (h.lastSeen && t - *h.lastSeen >= kHandTimeout) {
                if (h.pose >= 0) events.push_back(event(kStaticIds[h.pose], GesturePhase::End, h.confidence, t, handedness));
                const auto quietUntil = h.quietUntil;
                h = HandState{};
                h.quietUntil = quietUntil;
            }
            continue;
        }
        h.lastSeen = t;
        const HandFeatures f = analyzeHand(*hand, aspect);
        const auto         scores = staticScores(f);

        // ---- static gestures
        if (h.pose >= 0) {
            if (scores[h.pose] >= kExit) {
                h.releasing.reset();
                h.confidence = scores[h.pose];
                events.push_back(event(kStaticIds[h.pose], GesturePhase::Hold, h.confidence, t, handedness));
            } else {
                if (!h.releasing) h.releasing = t;
                if (t - *h.releasing >= kRelease) {
                    events.push_back(event(kStaticIds[h.pose], GesturePhase::End, h.confidence, t, handedness));
                    h.pose = -1;
                    h.releasing.reset();
                    h.candidate = -1;
                }
            }
        }
        if (h.pose < 0) {
            const auto best = static_cast<int>(std::ranges::max_element(scores) - scores.begin());
            if (scores[best] < kEnter) {
                h.candidate = -1;
            } else if (h.candidate != best) {
                h.candidate = best;
                h.candidateSince = t;
            } else if (t - h.candidateSince >= kMinHold) {
                h.pose = best;
                h.confidence = scores[best];
                h.candidate = -1;
                events.push_back(event(kStaticIds[best], GesturePhase::Begin, h.confidence, t, handedness));
            }
        }

        // ---- dynamic gestures
        if (!h.history.empty()) {
            const Sample& prev = h.history.back();
            if (std::hypot(f.palmCenter.x - prev.x, f.palmCenter.y - prev.y) > kJump * f.palmSize) h.history.clear();
        }
        h.history.push_back({t, f.palmCenter.x, f.palmCenter.y, f.palmSize,
                             scores[static_cast<std::size_t>(StaticGesture::OpenPalm)]});
        while (!h.history.empty() && t - h.history.front().time > kHistory) h.history.pop_front();
        if (h.quietUntil && t < *h.quietUntil) continue;

        auto fire = [&](const char* id, Duration cooldown) {
            events.push_back(event(id, GesturePhase::Begin, 1.f, t, handedness));
            events.push_back(event(id, GesturePhase::End, 1.f, t, handedness));
            h.quietUntil = t + cooldown;
            h.history.clear();
        };
        const bool open = std::ranges::all_of(h.history, [](const Sample& s) { return s.open >= kWaveOpen; });
        float meanPalm = 0.f;
        for (const Sample& s : h.history) meanPalm += s.palmSize;
        meanPalm /= static_cast<float>(h.history.size());
        if (open && turns(h.history, kWaveAmplitude * meanPalm) >= kWaveTurns) {
            fire("builtin.wave", kWaveCooldown);
            continue;
        }
        // Swipe: a fast, mostly horizontal, one-way move within the window.
        const auto start = std::ranges::find_if(h.history, [&](const Sample& s) { return t - s.time <= kSwipeWindow; });
        const Sample& from = *start;
        const Sample& to = h.history.back();
        const float   dx = to.x - from.x, dy = to.y - from.y;
        if (std::abs(dx) >= kSwipeDistance && std::abs(dy) <= kSwipeStraightness * std::abs(dx)) {
            std::deque<Sample> window(start, h.history.end());
            if (turns(window, kWaveAmplitude * meanPalm) == 0) {
                // The image is not mirrored: moving to image-left is the subject's right.
                fire(dx < 0 ? "builtin.swipe_right" : "builtin.swipe_left", kSwipeCooldown);
            }
        }
    }
    return events;
}

// ---------------------------------------------------------------- mapper

void GestureMapper::setMappings(std::vector<GestureMapping> mappings) {
    mappings_ = std::move(mappings);
    lastFired_.assign(mappings_.size(), std::nullopt);
}

std::vector<Action> GestureMapper::resolve(const std::vector<GestureEvent>& events) {
    std::vector<Action> actions;
    for (const GestureEvent& e : events) {
        for (std::size_t i = 0; i < mappings_.size(); ++i) {
            const GestureMapping& m = mappings_[i];
            if (m.gesture != e.gesture || m.phase != e.phase || e.confidence < m.minConfidence) continue;
            if (lastFired_[i] && e.time - *lastFired_[i] < m.cooldown) continue;
            lastFired_[i] = e.time;
            actions.push_back(m.action);
        }
    }
    return actions;
}

}  // namespace danji::gesture
