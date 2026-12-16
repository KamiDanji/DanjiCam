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

struct ResolvedAnchor {
    std::array<float, 2> pos{0.5f, 0.5f};
    float                scale    = 1.f;
    float                rollRad  = 0.f;
    bool                 tracked  = false;
    bool                 degraded = false;
};

[[nodiscard]] inline float getExpressionValue(const tracking::TrackingResult* tracking,
                                              tracking::Expression expr) noexcept {
    if (tracking == nullptr || !tracking->subject.has_value() ||
        !tracking->subject->face.has_value()) {
        return 0.f;
    }
    const auto idx = static_cast<std::size_t>(expr);
    if (idx >= tracking->subject->face->expressions.size()) {
        return 0.f;
    }
    const auto& opt = tracking->subject->face->expressions[idx];
    return (opt.has_value() && std::isfinite(*opt)) ? std::clamp(*opt, 0.f, 1.f) : 0.f;
}

[[nodiscard]] inline ResolvedAnchor resolveAnchor(
    const Anchor& anchor, const tracking::TrackingResult* tracking,
    std::array<float, 2> defaultPos = {0.5f, 0.5f}) noexcept {
    ResolvedAnchor out{.pos = defaultPos, .scale = 1.f, .rollRad = 0.f, .tracked = false, .degraded = false};
    if (tracking == nullptr) {
        return out;
    }
    out.degraded = tracking->degraded;
    if (!tracking->subject.has_value()) {
        return out;
    }
    const auto& subject = *tracking->subject;
    // M2.5 TrackingResult::sourceSize gives frame aspect so mixed (x, y) distances stay isotropic.
    const float yAspect =
        (tracking->sourceSize.width > 0 && tracking->sourceSize.height > 0)
            ? (static_cast<float>(tracking->sourceSize.height) /
               static_cast<float>(tracking->sourceSize.width))
            : (9.f / 16.f);
    auto validLandmark = [](const tracking::Landmark& lm) noexcept {
        return lm.confidence > 0.2f && std::isfinite(lm.x) && std::isfinite(lm.y);
    };

    switch (anchor.kind) {
        case AnchorKind::Face:
            if (subject.face && !subject.face->landmarks.empty()) {
                const auto& lms = subject.face->landmarks;
                float       sumX = 0.f, sumY = 0.f;
                float       minX = 1.f, maxX = 0.f;
                std::size_t validCount = 0;

                // MediaPipe 468/478-point Face Mesh: use nose bridge (index 1) if valid,
                // while estimating face width from the landmark bounds.
                for (const auto& lm : lms) {
                    if (!validLandmark(lm)) continue;
                    const float cx = std::clamp(lm.x, 0.f, 1.f);
                    const float cy = std::clamp(lm.y, 0.f, 1.f);
                    sumX += cx;
                    sumY += cy;
                    minX = std::min(minX, cx);
                    maxX = std::max(maxX, cx);
                    ++validCount;
                }
                if (validCount > 0) {
                    if (lms.size() >= 468 && validLandmark(lms[1])) {
                        out.pos = {std::clamp(lms[1].x, 0.f, 1.f), std::clamp(lms[1].y, 0.f, 1.f)};
                    } else {
                        out.pos = {sumX / static_cast<float>(validCount),
                                   sumY / static_cast<float>(validCount)};
                    }
                    // M2.3 convention (docs/api/tracking.md): 33 and 263 are outer eye corners.
                    if (lms.size() >= 468 && validLandmark(lms[33]) && validLandmark(lms[263])) {
                        const float eyeDist = std::hypot(
                            lms[263].x - lms[33].x, (lms[263].y - lms[33].y) * yAspect);
                        if (eyeDist > 0.015f) {
                            out.scale = std::clamp(eyeDist / 0.14f, 0.45f, 2.2f);
                        }
                    } else {
                        const float faceWidth = maxX - minX;
                        if (validCount >= 4 && faceWidth > 0.02f) {
                            out.scale = std::clamp(faceWidth / 0.24f, 0.45f, 2.2f);
                        }
                    }
                    out.rollRad = std::isfinite(subject.face->roll) ? subject.face->roll : 0.f;
                    out.tracked = true;
                    return out;
                }
            }
            if (subject.body) {
                const auto& nose = subject.body->joints[static_cast<std::size_t>(
                    tracking::BodyJoint::Nose)];
                if (validLandmark(nose)) {
                    out.pos     = {std::clamp(nose.x, 0.f, 1.f), std::clamp(nose.y, 0.f, 1.f)};
                    out.tracked = true;
                    return out;
                }
            }
            return out;

        case AnchorKind::LeftHand:
        case AnchorKind::RightHand: {
            const auto& handOpt = (anchor.kind == AnchorKind::LeftHand) ? subject.leftHand
                                                                        : subject.rightHand;
            if (handOpt) {
                const std::size_t idx =
                    std::min<std::size_t>(anchor.index, tracking::kHandLandmarkCount - 1);
                const tracking::Landmark* chosen = nullptr;
                if (validLandmark(handOpt->landmarks[idx])) {
                    chosen = &handOpt->landmarks[idx];
                } else if (validLandmark(handOpt->landmarks[9])) {
                    chosen = &handOpt->landmarks[9];  // palm center fallback
                } else if (validLandmark(handOpt->landmarks[0])) {
                    chosen = &handOpt->landmarks[0];  // wrist fallback
                }
                if (chosen != nullptr) {
                    out.pos = {std::clamp(chosen->x, 0.f, 1.f), std::clamp(chosen->y, 0.f, 1.f)};
                    if (validLandmark(handOpt->landmarks[0]) && validLandmark(handOpt->landmarks[9])) {
                        const float dx = handOpt->landmarks[9].x - handOpt->landmarks[0].x;
                        const float dy = (handOpt->landmarks[9].y - handOpt->landmarks[0].y) * yAspect;
                        const float palmLen = std::hypot(dx, dy);
                        if (palmLen > 0.01f) {
                            out.scale = std::clamp(palmLen / 0.12f, 0.5f, 2.0f);
                        }
                    }
                    out.tracked = true;
                    return out;
                }
            }
            return out;
        }

        case AnchorKind::BodyJoint:
            if (subject.body) {
                const std::size_t idx = std::min<std::size_t>(
                    anchor.index, static_cast<std::size_t>(tracking::BodyJoint::Count) - 1);
                const auto& lm = subject.body->joints[idx];
                if (validLandmark(lm)) {
                    out.pos     = {std::clamp(lm.x, 0.f, 1.f), std::clamp(lm.y, 0.f, 1.f)};
                    out.tracked = true;
                    return out;
                }
            }
            return out;

        case AnchorKind::Silhouette:
            if (subject.body) {
                const auto& ls = subject.body->joints[static_cast<std::size_t>(
                    tracking::BodyJoint::LeftShoulder)];
                const auto& rs = subject.body->joints[static_cast<std::size_t>(
                    tracking::BodyJoint::RightShoulder)];
                if (validLandmark(ls) && validLandmark(rs)) {
                    out.pos = {std::clamp(0.5f * (ls.x + rs.x), 0.f, 1.f),
                               std::clamp(0.5f * (ls.y + rs.y), 0.f, 1.f)};
                    out.tracked = true;
                    return out;
                }
            }
            return out;

        case AnchorKind::Screen:
        default:
            return out;
    }
}

[[nodiscard]] inline std::array<float, 2> resolveAnchorPosition(
    const Anchor& anchor, const tracking::TrackingResult* tracking,
    std::array<float, 2> defaultPos = {0.5f, 0.5f}) noexcept {
    return resolveAnchor(anchor, tracking, defaultPos).pos;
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
