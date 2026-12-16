#include "hand_pose.h"

#include <algorithm>
#include <cmath>

namespace danji::gesture::detail {
namespace {

Vec3 operator-(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length(Vec3 a) noexcept { return std::sqrt(dot(a, a)); }
float distance(Vec3 a, Vec3 b) noexcept { return length(a - b); }

// Cosine of the angle between two segments; 1 = in line.
float straightness(Vec3 a, Vec3 b) noexcept {
    const float la = length(a), lb = length(b);
    return la > 1e-6f && lb > 1e-6f ? dot(a, b) / (la * lb) : 0.f;
}

float smoothstep(float edge0, float edge1, float x) noexcept {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

}  // namespace

HandFeatures analyzeHand(const tracking::Hand& hand, float aspect) noexcept {
    std::array<Vec3, tracking::kHandLandmarkCount> p{};
    const float yScale = aspect > 0.f ? 1.f / aspect : 1.f;
    for (std::size_t i = 0; i < p.size(); ++i) {
        const auto& l = hand.landmarks[i];
        p[i] = {l.x, l.y * yScale, l.z};
    }
    HandFeatures f;
    const Vec3 wrist = p[0];
    f.palmSize = std::max(distance(wrist, p[9]), 1e-4f);
    f.palmCenter = {(p[0].x + p[5].x + p[9].x + p[13].x + p[17].x) / 5.f,
                    (p[0].y + p[5].y + p[9].y + p[13].y + p[17].y) / 5.f,
                    (p[0].z + p[5].z + p[9].z + p[13].z + p[17].z) / 5.f};

    for (std::size_t finger = 1; finger < 5; ++finger) {
        const std::size_t mcp = 1 + 4 * finger, pip = mcp + 1, tip = mcp + 3;
        const float s = straightness(p[pip] - p[mcp], p[tip] - p[pip]);
        // > 1: the tip is farther from the wrist than the middle joint.
        const float reach = distance(p[tip], wrist) / std::max(distance(p[pip], wrist), 1e-6f);
        f.extended[finger] = smoothstep(0.55f, 0.85f, s) * smoothstep(1.05f, 1.25f, reach);
        f.curled[finger] = std::max(1.f - smoothstep(-0.1f, 0.45f, s), 1.f - smoothstep(0.85f, 1.05f, reach));
    }
    // The thumb: straight, and its tip away from the index knuckle.
    const float thumbStraight = straightness(p[3] - p[2], p[4] - p[3]);
    const float thumbAway = distance(p[4], p[5]) / f.palmSize;
    f.extended[0] = smoothstep(0.4f, 0.75f, thumbStraight) * smoothstep(0.45f, 0.7f, thumbAway);
    f.curled[0] = 1.f - smoothstep(0.35f, 0.6f, thumbAway);
    const Vec3  thumbDir = p[4] - p[2];
    const float thumbLen = length(thumbDir);
    f.thumbUp = thumbLen > 1e-6f ? smoothstep(0.5f, 0.85f, -thumbDir.y / thumbLen) : 0.f;
    f.pinch = 1.f - smoothstep(0.2f, 0.35f, distance(p[4], p[8]) / f.palmSize);
    return f;
}

std::array<float, kStaticCount> staticScores(const HandFeatures& f) noexcept {
    const auto& e = f.extended;
    const auto& c = f.curled;
    const float fourCurled = std::min({c[1], c[2], c[3], c[4]});
    const float thumbUp = std::min(e[0], f.thumbUp);
    std::array<float, kStaticCount> s{};
    s[static_cast<std::size_t>(StaticGesture::OpenPalm)] = std::min({e[0], e[1], e[2], e[3], e[4]});
    s[static_cast<std::size_t>(StaticGesture::Fist)] = std::min(fourCurled, 1.f - thumbUp);
    s[static_cast<std::size_t>(StaticGesture::Peace)] = std::min({e[1], e[2], c[3], c[4]});
    s[static_cast<std::size_t>(StaticGesture::ThumbsUp)] = std::min(fourCurled, thumbUp);
    s[static_cast<std::size_t>(StaticGesture::Point)] = std::min({e[1], c[2], c[3], c[4]});
    s[static_cast<std::size_t>(StaticGesture::Pinch)] = std::min(f.pinch, 1.f - c[1]);
    return s;
}

}  // namespace danji::gesture::detail
