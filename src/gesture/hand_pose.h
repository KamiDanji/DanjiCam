// Danji Cam — hand features for the rule-based recognizer (M2.5). Pure CPU.
//
// Points are taken in 3D in units of the source width: x, y * height / width and
// z (hand z already uses the width's scale, docs/api/tracking.md), so the rules do
// not depend on the frame's aspect. 21-point layout: 0 wrist; thumb 1-4; index
// 5-8; middle 9-12; ring 13-16; pinky 17-20 (each finger: MCP, PIP, DIP, tip;
// the thumb: CMC, MCP, IP, tip).
#pragma once

#include <danji/tracking/tracking_types.h>

#include <array>
#include <cstddef>

namespace danji::gesture::detail {

struct Vec3 {
    float x = 0.f, y = 0.f, z = 0.f;
};

enum class Finger : std::uint8_t { Thumb, Index, Middle, Ring, Pinky };

struct HandFeatures {
    std::array<float, 5> extended{};  // per finger, in [0,1]: straight and reaching away from the wrist
    std::array<float, 5> curled{};    // per finger, in [0,1]: bent back towards the palm
    float thumbUp = 0.f;              // [0,1]: the thumb points up in the image
    float pinch = 0.f;                // [0,1]: thumb and index tips touch
    Vec3  palmCenter;                 // mean of the wrist and the four MCPs
    float palmSize = 0.f;             // wrist to middle MCP
};

[[nodiscard]] HandFeatures analyzeHand(const tracking::Hand& hand, float aspect) noexcept;

enum class StaticGesture : std::uint8_t { OpenPalm, Fist, Peace, ThumbsUp, Point, Pinch, Count };
inline constexpr std::size_t kStaticCount = static_cast<std::size_t>(StaticGesture::Count);

// How well each static gesture fits, in [0,1]: the weakest of its requirements.
[[nodiscard]] std::array<float, kStaticCount> staticScores(const HandFeatures& f) noexcept;

}  // namespace danji::gesture::detail
