// Danji Cam — landmark smoothing (private to src/tracking).
//
// One-Euro filter (Casiez et al. 2012) in MediaPipe's form: the speed term is
// measured relative to the object's size, so a near and a far hand smooth alike.
// Slow motion is filtered hard (no jitter), fast motion lightly (low lag).
#pragma once

#include <danji/tracking/tracking_types.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>
#include <vector>

namespace danji::tracking::detail {

struct OneEuroParams {
    float minCutoff = 0.05f;     // Hz: smoothing at rest
    float beta = 80.f;           // how fast the cutoff rises with speed
    float derivativeCutoff = 1.f;  // Hz: smoothing of the speed estimate
};

class OneEuroFilter {
public:
    // `dt` in seconds (> 0); `valueScale` = 1 / object size, in the value's units.
    [[nodiscard]] float apply(float value, float dt, float valueScale, const OneEuroParams& p) noexcept {
        if (!initialized_) {
            initialized_ = true;
            raw_ = filtered_ = value;
            speed_ = 0.f;
            return value;
        }
        const float frequency = 1.f / dt;
        const float dvalue = (value - raw_) * valueScale * frequency;
        speed_ += alpha(p.derivativeCutoff, dt) * (dvalue - speed_);
        const float cutoff = p.minCutoff + p.beta * std::fabs(speed_);
        filtered_ += alpha(cutoff, dt) * (value - filtered_);
        raw_ = value;
        return filtered_;
    }
    void reset() noexcept { initialized_ = false; }

private:
    static float alpha(float cutoff, float dt) noexcept {
        const float tau = 1.f / (2.f * std::numbers::pi_v<float> * cutoff);
        return 1.f / (1.f + tau / dt);
    }
    bool  initialized_ = false;
    float raw_ = 0.f, filtered_ = 0.f, speed_ = 0.f;
};

// Smooths x, y, z of a landmark set. Reset it when the part is lost.
class LandmarkSmoother {
public:
    explicit LandmarkSmoother(OneEuroParams params = {}) noexcept : params_(params) {}

    // `dt` in seconds since the previous call. The object size is the mean of the
    // landmarks' bounding-box width and height (normalized units).
    void apply(std::span<Landmark> landmarks, float dt) {
        if (landmarks.empty()) return;
        if (filters_.size() != landmarks.size() * 3) {
            filters_.assign(landmarks.size() * 3, {});
        }
        if (dt <= 0.f) return;  // same timestamp: nothing to filter against
        float minX = landmarks[0].x, maxX = minX, minY = landmarks[0].y, maxY = minY;
        for (const Landmark& l : landmarks) {
            minX = std::min(minX, l.x), maxX = std::max(maxX, l.x);
            minY = std::min(minY, l.y), maxY = std::max(maxY, l.y);
        }
        const float size = 0.5f * ((maxX - minX) + (maxY - minY));
        const float valueScale = size > 1e-6f ? 1.f / size : 1.f;
        for (std::size_t i = 0; i < landmarks.size(); ++i) {
            landmarks[i].x = filters_[3 * i].apply(landmarks[i].x, dt, valueScale, params_);
            landmarks[i].y = filters_[3 * i + 1].apply(landmarks[i].y, dt, valueScale, params_);
            landmarks[i].z = filters_[3 * i + 2].apply(landmarks[i].z, dt, valueScale, params_);
        }
    }
    void reset() noexcept {
        for (auto& f : filters_) f.reset();
    }

private:
    OneEuroParams              params_;
    std::vector<OneEuroFilter> filters_;
};

}  // namespace danji::tracking::detail
