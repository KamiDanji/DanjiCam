// Gestures (M2.5): hand features, static gestures with hold times and hysteresis,
// wave and swipes, and the mapper. Hands come from a small 3D hand model (palm
// facing the camera, fingers up, each joint bent by a given angle), projected
// into a 1920x1080 frame like the tracker's output.
#include "hand_pose.h"

#include <danji/gesture/gesture.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace danji::gesture {
namespace {

using namespace detail;
using namespace std::chrono_literals;
using tracking::Hand;
using tracking::Handedness;

constexpr float kPi = 3.14159265f;

struct P {
    float x, y, z;
};

// Thumb shapes, in palm units (wrist at the origin, y up is negative).
enum class Thumb { Out, Tucked, ToIndexTip };

struct HandSpec {
    std::array<float, 4> bend{};  // per joint, index..pinky, radians (0 straight, ~1.5 fist)
    Thumb thumb = Thumb::Out;
    float cx = 0.5f, cy = 0.5f;   // wrist, normalized
    float size = 0.08f;           // palm (wrist to middle MCP) in frame widths
    float roll = 0.f;             // radians, clockwise in the image
};

Hand makeHand(const HandSpec& s, Size2D frame = {1920, 1080}) {
    std::array<P, 21> p{};
    p[0] = {0, 0, 0};
    const std::array<P, 4> mcp{P{-0.3f, -0.95f, 0}, P{-0.05f, -1.f, 0}, P{0.2f, -0.95f, 0}, P{0.42f, -0.85f, 0}};
    const std::array<float, 3> seg{0.45f, 0.28f, 0.22f};
    for (std::size_t f = 0; f < 4; ++f) {
        const float k = f == 3 ? 0.8f : 1.f;
        P q = mcp[f];
        p[5 + 4 * f] = q;
        for (std::size_t j = 0; j < 3; ++j) {
            const float a = s.bend[f] * static_cast<float>(j + 1);  // bends towards the camera (palm side)
            q = {q.x, q.y - std::cos(a) * seg[j] * k, q.z - std::sin(a) * seg[j] * k};
            p[6 + 4 * f + j] = q;
        }
    }
    const P cmc{-0.35f, -0.2f, 0};
    P tip{};
    switch (s.thumb) {
        case Thumb::Out: tip = {-1.05f, -0.65f, 0}; break;
        case Thumb::Tucked: tip = {-0.15f, -0.7f, -0.3f}; break;
        case Thumb::ToIndexTip: tip = {p[8].x - 0.03f, p[8].y + 0.03f, p[8].z}; break;
    }
    p[1] = cmc;
    p[2] = {cmc.x + 0.35f * (tip.x - cmc.x), cmc.y + 0.35f * (tip.y - cmc.y), cmc.z + 0.35f * (tip.z - cmc.z)};
    p[3] = {cmc.x + 0.7f * (tip.x - cmc.x), cmc.y + 0.7f * (tip.y - cmc.y), cmc.z + 0.7f * (tip.z - cmc.z)};
    p[4] = tip;

    const float aspect = static_cast<float>(frame.width) / static_cast<float>(frame.height);
    const float c = std::cos(s.roll), sn = std::sin(s.roll);
    Hand h;
    h.handedness = Handedness::Right;
    for (std::size_t i = 0; i < p.size(); ++i) {
        const float x = p[i].x * c - p[i].y * sn, y = p[i].x * sn + p[i].y * c;
        h.landmarks[i] = {s.cx + x * s.size, s.cy + y * s.size * aspect, p[i].z * s.size, 0.95f};
    }
    return h;
}

const HandSpec kOpen{{0.f, 0.f, 0.f, 0.f}, Thumb::Out};
const HandSpec kFist{{1.5f, 1.5f, 1.5f, 1.5f}, Thumb::Tucked};
const HandSpec kPeace{{0.f, 0.f, 1.5f, 1.5f}, Thumb::Tucked};
// A fist turned on its side, the thumb sticking out upwards.
const HandSpec kThumbsUp{{1.5f, 1.5f, 1.5f, 1.5f}, Thumb::Out, 0.5f, 0.5f, 0.08f, 1.0f};
const HandSpec kPoint{{0.f, 1.5f, 1.5f, 1.5f}, Thumb::Tucked};
const HandSpec kPinch{{0.7f, 0.f, 0.f, 0.f}, Thumb::ToIndexTip};

StaticGesture best(const HandSpec& s, Size2D frame = {1920, 1080}) {
    const auto scores = staticScores(analyzeHand(makeHand(s, frame), static_cast<float>(frame.width) / frame.height));
    return static_cast<StaticGesture>(std::ranges::max_element(scores) - scores.begin());
}

float score(const HandSpec& s, StaticGesture g) {
    return staticScores(analyzeHand(makeHand(s), 16.f / 9.f))[static_cast<std::size_t>(g)];
}

TEST(HandPose, EachPoseScoresItsGestureClearly) {
    const std::array<std::pair<HandSpec, StaticGesture>, 6> cases{{{kOpen, StaticGesture::OpenPalm},
                                                                   {kFist, StaticGesture::Fist},
                                                                   {kPeace, StaticGesture::Peace},
                                                                   {kThumbsUp, StaticGesture::ThumbsUp},
                                                                   {kPoint, StaticGesture::Point},
                                                                   {kPinch, StaticGesture::Pinch}}};
    for (const auto& [spec, gesture] : cases) {
        const auto s = staticScores(analyzeHand(makeHand(spec), 16.f / 9.f));
        const auto g = static_cast<std::size_t>(gesture);
        EXPECT_GT(s[g], 0.8f) << "gesture " << g;
        for (std::size_t other = 0; other < kStaticCount; ++other) {
            if (other != g) EXPECT_LT(s[other], 0.35f) << "gesture " << g << " also scores " << other;
        }
    }
}

TEST(HandPose, IndependentOfRollSizeAndAspect) {
    EXPECT_EQ(best({kOpen.bend, Thumb::Out, 0.5f, 0.5f, 0.08f, kPi}), StaticGesture::OpenPalm);  // upside down
    EXPECT_EQ(best({kFist.bend, Thumb::Tucked, 0.3f, 0.6f, 0.04f, 0.6f}), StaticGesture::Fist);
    EXPECT_EQ(best(kPeace, {1440, 1080}), StaticGesture::Peace);  // 4:3
    EXPECT_EQ(best(kPoint, {1080, 1920}), StaticGesture::Point);  // portrait
    // Thumbs up needs the thumb up: upside down it is not.
    EXPECT_LT(score({kThumbsUp.bend, Thumb::Out, 0.5f, 0.5f, 0.08f, 1.f + kPi}, StaticGesture::ThumbsUp), 0.35f);
    // A fist with the thumb out sideways is a fist.
    EXPECT_EQ(best({kFist.bend, Thumb::Out}), StaticGesture::Fist);
}

TEST(HandPose, HalfBentFingersAreNeitherExtendedNorCurled) {
    const auto f = analyzeHand(makeHand({{0.5f, 0.5f, 0.5f, 0.5f}, Thumb::Out}), 16.f / 9.f);
    for (std::size_t i = 1; i < 5; ++i) {
        EXPECT_LT(f.curled[i], 0.35f);
        EXPECT_LT(f.extended[i], 0.85f);
    }
}

// ---- recognizer

tracking::TrackingResult frame(Timestamp t, std::optional<Hand> right, std::optional<Hand> left = std::nullopt) {
    tracking::TrackingResult r;
    r.sourceCaptureTime = t;
    r.sourceSize = {1920, 1080};
    if (right || left) {
        r.subject.emplace();
        if (right) {
            right->handedness = Handedness::Right;
            r.subject->rightHand = right;
        }
        if (left) {
            left->handedness = Handedness::Left;
            r.subject->leftHand = left;
        }
    }
    return r;
}

struct Recorded {
    std::vector<GestureEvent> events;
    std::vector<GestureEvent> of(GesturePhase phase) const {
        std::vector<GestureEvent> out;
        for (const auto& e : events) {
            if (e.phase == phase) out.push_back(e);
        }
        return out;
    }
};

// Feeds `hand` (or nothing) at 30 Hz from `start` for `duration`.
template <class MakeHand>
void feed(GestureRecognizer& rec, Recorded& out, Timestamp& t, Duration duration, MakeHand make) {
    const Timestamp end = t + duration;
    for (; t < end; t += 33ms) {
        const std::optional<Hand> hand = make(t);
        auto ev = rec.update(frame(t, hand));
        out.events.insert(out.events.end(), ev.begin(), ev.end());
    }
}

auto still(const HandSpec& s) {
    return [s](Timestamp) { return std::optional<Hand>(makeHand(s)); };
}

TEST(GestureRecognizer, AStaticGestureBeginsAfterTheHoldTimeAndHoldsWhileKept) {
    GestureRecognizer rec;
    Recorded          r;
    Timestamp         t{};
    feed(rec, r, t, 132ms, still(kFist));  // 5 frames: 0..132 ms, under the 150 ms hold
    EXPECT_TRUE(r.events.empty());
    feed(rec, r, t, 100ms, still(kFist));
    auto begins = r.of(GesturePhase::Begin);
    ASSERT_EQ(begins.size(), 1u);
    EXPECT_EQ(begins[0].gesture.value, "builtin.fist");
    EXPECT_EQ(begins[0].hand, Handedness::Right);
    EXPECT_GT(begins[0].confidence, 0.8f);

    feed(rec, r, t, 1s, still(kFist));
    EXPECT_EQ(r.of(GesturePhase::Begin).size(), 1u);
    EXPECT_GE(r.of(GesturePhase::Hold).size(), 28u);
    EXPECT_TRUE(r.of(GesturePhase::End).empty());
}

TEST(GestureRecognizer, ChangingPoseEndsTheFirstAndBeginsTheSecond) {
    GestureRecognizer rec;
    Recorded          r;
    Timestamp         t{};
    feed(rec, r, t, 500ms, still(kFist));
    feed(rec, r, t, 600ms, still(kOpen));
    std::vector<std::string> sequence;
    for (const auto& e : r.events) {
        if (e.phase != GesturePhase::Hold) sequence.push_back(e.gesture.value + (e.phase == GesturePhase::Begin ? "+" : "-"));
    }
    EXPECT_EQ(sequence, (std::vector<std::string>{"builtin.fist+", "builtin.fist-", "builtin.open_palm+"}));
}

TEST(GestureRecognizer, HysteresisKeepsAPoseThroughAWeakerFrame) {
    GestureRecognizer rec;
    Recorded          r;
    Timestamp         t{};
    feed(rec, r, t, 400ms, still(kOpen));
    ASSERT_EQ(r.of(GesturePhase::Begin).size(), 1u);
    // A few frames with the fingers slightly bent: below the begin threshold, above the end one.
    const HandSpec weaker{{0.5f, 0.5f, 0.5f, 0.5f}, Thumb::Out};
    const float    s = score(weaker, StaticGesture::OpenPalm);
    ASSERT_GT(s, 0.35f);
    ASSERT_LT(s, 0.6f);
    feed(rec, r, t, 300ms, still(weaker));
    feed(rec, r, t, 300ms, still(kOpen));
    EXPECT_EQ(r.of(GesturePhase::Begin).size(), 1u);
    EXPECT_TRUE(r.of(GesturePhase::End).empty());
}

TEST(GestureRecognizer, ABriefGlitchDoesNotEndAndALostHandDoes) {
    GestureRecognizer rec;
    Recorded          r;
    Timestamp         t{};
    feed(rec, r, t, 400ms, still(kPeace));
    feed(rec, r, t, 66ms, still(kOpen));   // two wrong frames: shorter than the release time
    feed(rec, r, t, 300ms, still(kPeace));
    feed(rec, r, t, 200ms, [](Timestamp) { return std::optional<Hand>(); });  // dropout shorter than 300 ms
    feed(rec, r, t, 300ms, still(kPeace));
    EXPECT_EQ(r.of(GesturePhase::Begin).size(), 1u);
    EXPECT_TRUE(r.of(GesturePhase::End).empty());

    feed(rec, r, t, 400ms, [](Timestamp) { return std::optional<Hand>(); });
    const auto ends = r.of(GesturePhase::End);
    ASSERT_EQ(ends.size(), 1u);
    EXPECT_EQ(ends[0].gesture.value, "builtin.peace");
}

TEST(GestureRecognizer, BothHandsAreRecognizedSeparately) {
    GestureRecognizer rec;
    std::vector<GestureEvent> all;
    for (Timestamp t{}; t < Timestamp{} + 400ms; t += 33ms) {
        auto ev = rec.update(frame(t, makeHand(kThumbsUp), makeHand({kPoint.bend, Thumb::Tucked, 0.3f})));
        all.insert(all.end(), ev.begin(), ev.end());
    }
    std::set<std::pair<std::string, Handedness>> begun;
    for (const auto& e : all) {
        if (e.phase == GesturePhase::Begin) begun.insert({e.gesture.value, *e.hand});
    }
    EXPECT_EQ(begun, (std::set<std::pair<std::string, Handedness>>{{"builtin.thumbs_up", Handedness::Right},
                                                                   {"builtin.point", Handedness::Left}}));
}

auto moving(const HandSpec& s, Timestamp start, std::function<float(float seconds)> x) {
    return [=](Timestamp t) {
        HandSpec m = s;
        m.cx = x(std::chrono::duration<float>(t - start).count());
        return std::optional<Hand>(makeHand(m));
    };
}

std::vector<std::string> instant(const Recorded& r) {
    std::vector<std::string> ids;
    for (const auto& e : r.of(GesturePhase::Begin)) {
        if (e.gesture.value.starts_with("builtin.swipe") || e.gesture.value == "builtin.wave") ids.push_back(e.gesture.value);
    }
    return ids;
}

TEST(GestureRecognizer, SwipesAreNamedFromTheSubjectsSide) {
    {
        GestureRecognizer rec;
        Recorded          r;
        Timestamp         t{};
        feed(rec, r, t, 300ms, still({kOpen.bend, Thumb::Out, 0.75f}));
        const Timestamp start = t;
        // Image-left is the subject's right (the camera image is not mirrored).
        feed(rec, r, t, 600ms, moving(kOpen, start, [](float s) { return 0.75f - std::min(s, 0.4f) * 1.0f; }));
        EXPECT_EQ(instant(r), std::vector<std::string>{"builtin.swipe_right"});
    }
    {
        GestureRecognizer rec;
        Recorded          r;
        Timestamp         t{};
        const Timestamp   start = t;
        feed(rec, r, t, 600ms, moving(kFist, start, [](float s) { return 0.3f + std::min(s, 0.4f) * 1.0f; }));
        EXPECT_EQ(instant(r), std::vector<std::string>{"builtin.swipe_left"});  // any hand shape
    }
}

TEST(GestureRecognizer, SlowOrVerticalMovesAreNotSwipes) {
    GestureRecognizer rec;
    Recorded          r;
    Timestamp         t{};
    const Timestamp   start = t;
    feed(rec, r, t, 3s, moving(kOpen, start, [](float s) { return 0.2f + s * 0.15f; }));  // 0.15 widths per second
    EXPECT_TRUE(instant(r).empty());
}

TEST(GestureRecognizer, AWaveIsOneEventNotSwipes) {
    GestureRecognizer rec;
    Recorded          r;
    Timestamp         t{};
    const Timestamp   start = t;
    // Open palm, +-0.05 widths (about 1.2 palm sizes) at 2.5 Hz for 1.6 s.
    feed(rec, r, t, 1600ms, moving(kOpen, start, [](float s) { return 0.5f + 0.05f * std::sin(2.f * kPi * 2.5f * s); }));
    EXPECT_EQ(instant(r), std::vector<std::string>{"builtin.wave"});
    for (const auto& e : r.events) {
        if (e.gesture.value == "builtin.wave") EXPECT_EQ(e.hand, Handedness::Right);
    }
    // The same motion with a fist is no wave.
    GestureRecognizer rec2;
    Recorded          r2;
    Timestamp         t2{};
    feed(rec2, r2, t2, 1600ms, moving(kFist, t2, [](float s) { return 0.5f + 0.05f * std::sin(2.f * kPi * 2.5f * s); }));
    EXPECT_TRUE(instant(r2).empty());
}

TEST(GestureRecognizer, AJumpBetweenTwoHandsIsNotMotion) {
    // The same side alternating between two hands far apart (a tracking identity
    // switch) must not read as swipes or a wave.
    GestureRecognizer rec;
    Recorded          r;
    Timestamp         t{};
    feed(rec, r, t, 1500ms, [&](Timestamp now) {
        const bool a = (std::chrono::duration_cast<std::chrono::milliseconds>(now - Timestamp{}).count() / 33) % 2;
        return std::optional<Hand>(makeHand({kOpen.bend, Thumb::Out, a ? 0.25f : 0.75f}));
    });
    EXPECT_TRUE(instant(r).empty());
}

TEST(GestureRecognizer, CatalogMatchesTheEmittedIds) {
    const auto catalog = builtinGestures();
    std::set<std::string> ids;
    for (const auto& d : catalog) {
        EXPECT_TRUE(d.id.value.starts_with("builtin."));
        EXPECT_FALSE(d.displayName.empty());
        ids.insert(d.id.value);
    }
    EXPECT_EQ(ids.size(), catalog.size());
    for (const char* id : {"builtin.open_palm", "builtin.fist", "builtin.peace", "builtin.thumbs_up", "builtin.point",
                           "builtin.pinch", "builtin.wave", "builtin.swipe_left", "builtin.swipe_right"}) {
        EXPECT_TRUE(ids.contains(id)) << id;
    }
}

// ---- mapper

GestureEvent ev(const char* id, GesturePhase phase, float confidence, Duration at) {
    return {GestureId{id}, phase, confidence, Timestamp{} + at, Handedness::Right};
}

TEST(GestureMapper, MatchesGesturePhaseAndConfidenceWithCooldown) {
    GestureMapper m;
    m.setMappings({
        {GestureId{"builtin.fist"}, GesturePhase::Begin, 0.7f, 500ms, ToggleLayer{"aura"}},
        {GestureId{"builtin.open_palm"}, GesturePhase::Begin, 0.7f, 500ms, Reappear{}},
        {GestureId{"builtin.fist"}, GesturePhase::End, 0.f, 0ms, SetLayerParam{"aura", "intensity", 0.f}},
    });
    EXPECT_TRUE(m.resolve({ev("builtin.fist", GesturePhase::Begin, 0.5f, 0ms)}).empty());  // under minConfidence
    auto a = m.resolve({ev("builtin.fist", GesturePhase::Begin, 0.9f, 10ms)});
    ASSERT_EQ(a.size(), 1u);
    EXPECT_EQ(std::get<ToggleLayer>(a[0]).layerId, "aura");
    EXPECT_TRUE(m.resolve({ev("builtin.fist", GesturePhase::Begin, 0.9f, 300ms)}).empty());  // cooldown
    EXPECT_EQ(m.resolve({ev("builtin.fist", GesturePhase::Begin, 0.9f, 520ms)}).size(), 1u);
    EXPECT_TRUE(m.resolve({ev("builtin.fist", GesturePhase::Hold, 0.9f, 2s)}).empty());  // no Hold mapping
    a = m.resolve({ev("builtin.fist", GesturePhase::End, 0.9f, 2s), ev("builtin.open_palm", GesturePhase::Begin, 0.8f, 2s)});
    ASSERT_EQ(a.size(), 2u);
    EXPECT_TRUE(std::holds_alternative<SetLayerParam>(a[0]));
    EXPECT_TRUE(std::holds_alternative<Reappear>(a[1]));

    m.setMappings({});  // replacing the mappings resets cooldowns and drops old ones
    EXPECT_TRUE(m.resolve({ev("builtin.fist", GesturePhase::Begin, 0.9f, 2s)}).empty());
}

}  // namespace
}  // namespace danji::gesture
