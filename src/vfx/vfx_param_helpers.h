// Danji Cam — Internal parameter, color, and tracking-anchor helpers for VFX effects.
#pragma once

#include <danji/vfx/effect.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace danji::vfx::detail {

[[nodiscard]] inline float getFloatParam(const ParamMap* params, std::string_view key,
                                         float fallback) noexcept {
    if (params == nullptr) return fallback;
    const auto it = params->find(key);
    if (it == params->end()) return fallback;
    if (const auto* f = std::get_if<float>(&it->second)) return *f;
    if (const auto* i = std::get_if<std::int32_t>(&it->second)) return static_cast<float>(*i);
    return fallback;
}

[[nodiscard]] inline std::uint32_t getIntParam(const ParamMap* params, std::string_view key,
                                               std::uint32_t fallback) noexcept {
    if (params == nullptr) return fallback;
    const auto it = params->find(key);
    if (it == params->end()) return fallback;
    if (const auto* i = std::get_if<std::int32_t>(&it->second)) {
        return static_cast<std::uint32_t>(std::max(0, *i));
    }
    if (const auto* f = std::get_if<float>(&it->second)) {
        return static_cast<std::uint32_t>(std::max(0.f, *f));
    }
    return fallback;
}

[[nodiscard]] inline bool getBoolParam(const ParamMap* params, std::string_view key,
                                       bool fallback) noexcept {
    if (params == nullptr) return fallback;
    const auto it = params->find(key);
    if (it == params->end()) return fallback;
    if (const auto* b = std::get_if<bool>(&it->second)) return *b;
    return fallback;
}

[[nodiscard]] inline std::string_view getStringParam(const ParamMap* params, std::string_view key,
                                                     std::string_view fallback) noexcept {
    if (params == nullptr) return fallback;
    const auto it = params->find(key);
    if (it == params->end()) return fallback;
    if (const auto* s = std::get_if<std::string>(&it->second)) return *s;
    return fallback;
}

[[nodiscard]] inline std::array<float, 4> getColorParam(const ParamMap* params,
                                                        std::string_view key,
                                                        std::array<float, 4> fallback) noexcept {
    if (params == nullptr) return fallback;
    const auto it = params->find(key);
    if (it == params->end()) return fallback;
    if (const auto* c = std::get_if<std::array<float, 4>>(&it->second)) return *c;
    return fallback;
}

[[nodiscard]] inline float srgbToLinear(float c) noexcept {
    const float clamped = std::clamp(c, 0.f, 1.f);
    return clamped <= 0.04045f ? (clamped / 12.92f)
                               : std::pow((clamped + 0.055f) / 1.055f, 2.4f);
}

[[nodiscard]] inline std::array<float, 2> resolveAnchorPosition(
    const Anchor& anchor, const tracking::TrackingResult* tracking,
    std::array<float, 2> defaultPos = {0.5f, 0.5f}) noexcept {
    if (tracking == nullptr || !tracking->subject.has_value()) {
        return defaultPos;
    }
    const auto& subject = *tracking->subject;
    auto validLandmark = [](const tracking::Landmark& lm) noexcept {
        return lm.confidence > 0.2f;
    };

    switch (anchor.kind) {
        case AnchorKind::Face:
            if (subject.face && !subject.face->landmarks.empty()) {
                const auto& lm = subject.face->landmarks.front();
                if (validLandmark(lm)) {
                    return {std::clamp(lm.x, 0.f, 1.f), std::clamp(lm.y, 0.f, 1.f)};
                }
            }
            if (subject.body) {
                const auto& nose = subject.body->joints[static_cast<std::size_t>(
                    tracking::BodyJoint::Nose)];
                if (validLandmark(nose)) {
                    return {std::clamp(nose.x, 0.f, 1.f), std::clamp(nose.y, 0.f, 1.f)};
                }
            }
            return defaultPos;

        case AnchorKind::LeftHand:
            if (subject.leftHand) {
                const std::size_t idx =
                    std::min<std::size_t>(anchor.index, tracking::kHandLandmarkCount - 1);
                const auto& lm = subject.leftHand->landmarks[idx];
                if (validLandmark(lm)) {
                    return {std::clamp(lm.x, 0.f, 1.f), std::clamp(lm.y, 0.f, 1.f)};
                }
            }
            return defaultPos;

        case AnchorKind::RightHand:
            if (subject.rightHand) {
                const std::size_t idx =
                    std::min<std::size_t>(anchor.index, tracking::kHandLandmarkCount - 1);
                const auto& lm = subject.rightHand->landmarks[idx];
                if (validLandmark(lm)) {
                    return {std::clamp(lm.x, 0.f, 1.f), std::clamp(lm.y, 0.f, 1.f)};
                }
            }
            return defaultPos;

        case AnchorKind::BodyJoint:
            if (subject.body) {
                const std::size_t idx = std::min<std::size_t>(
                    anchor.index, static_cast<std::size_t>(tracking::BodyJoint::Count) - 1);
                const auto& lm = subject.body->joints[idx];
                if (validLandmark(lm)) {
                    return {std::clamp(lm.x, 0.f, 1.f), std::clamp(lm.y, 0.f, 1.f)};
                }
            }
            return defaultPos;

        case AnchorKind::Screen:
        case AnchorKind::Silhouette:
        default:
            return defaultPos;
    }
}

[[nodiscard]] inline std::uint32_t particleCap(QualityTier quality, std::uint32_t low,
                                               std::uint32_t medium,
                                               std::uint32_t high) noexcept {
    switch (quality) {
        case QualityTier::Low: return low;
        case QualityTier::Medium: return medium;
        case QualityTier::High:
        default: return high;
    }
}

}  // namespace danji::vfx::detail
