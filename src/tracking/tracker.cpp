#include "tracker.h"

#include "landmarks.h"

#include <algorithm>
#include <cmath>

namespace danji::tracking::detail {

Roi wholeFrameCrop(Stage stage, Size2D source) noexcept {
    if (stage == Stage::Segmenter) {
        // Stretched, as MediaPipe's ImageSegmenter does: matte UV = frame UV.
        return {.centerX = source.width * 0.5f, .centerY = source.height * 0.5f,
                .width = static_cast<float>(source.width), .height = static_cast<float>(source.height)};
    }
    return fullFrameRoi(source, 1.f);  // every detector input is square
}

namespace {

struct Bounds {
    float x0, y0, x1, y1;
};

Bounds bounds(const Roi& r) noexcept {
    const float c = std::abs(std::cos(r.rotation)), s = std::abs(std::sin(r.rotation));
    const float hw = 0.5f * (r.width * c + r.height * s);
    const float hh = 0.5f * (r.width * s + r.height * c);
    return {r.centerX - hw, r.centerY - hh, r.centerX + hw, r.centerY + hh};
}

}  // namespace

float roiOverlap(const Roi& a, const Roi& b) noexcept {
    const Bounds p = bounds(a), q = bounds(b);
    const float  iw = std::max(0.f, std::min(p.x1, q.x1) - std::max(p.x0, q.x0));
    const float  ih = std::max(0.f, std::min(p.y1, q.y1) - std::max(p.y0, q.y0));
    const float  inter = iw * ih;
    const float  uni = (p.x1 - p.x0) * (p.y1 - p.y0) + (q.x1 - q.x0) * (q.y1 - q.y0) - inter;
    return uni > 0.f ? inter / uni : 0.f;
}

void Tracker::plan(const TrackingConfig& config, std::vector<Crop>& out) {
    out.clear();
    ++runs_;
    if (!config.faceEnabled) face_.reset();
    if (!config.bodyEnabled) pose_.reset();
    if (!config.handsEnabled) hands_ = {};

    // Two hand crops that converged on the same hand: keep the first.
    if (hands_[0] && hands_[1] && roiOverlap(*hands_[0], *hands_[1]) > options_.sameHandOverlap) hands_[1].reset();

    if (config.faceEnabled) {
        out.push_back(face_ ? Crop{Stage::FaceLandmarks, face_} : Crop{Stage::FaceDetector, std::nullopt});
    }
    if (config.bodyEnabled) {
        out.push_back(pose_ ? Crop{Stage::PoseLandmarks, pose_} : Crop{Stage::PoseDetector, std::nullopt});
    }
    if (config.handsEnabled) {
        std::size_t tracked = 0;
        for (std::size_t i = 0; i < kMaxHands; ++i) {
            if (!hands_[i]) continue;
            ++tracked;
            out.push_back({i == 0 ? Stage::HandLandmarks0 : Stage::HandLandmarks1, hands_[i]});
        }
        const bool look = tracked == 0 || (tracked < kMaxHands && runs_ % std::max(1u, options_.palmInterval) == 0);
        if (look) out.push_back({Stage::PalmDetector, std::nullopt});
    }
    if (config.segmentationEnabled) out.push_back({Stage::Segmenter, std::nullopt});
}

void Tracker::faceDetected(std::span<const Detection> detections) noexcept {
    if (!detections.empty()) face_ = faceRoiFromDetection(detections.front());
}

void Tracker::faceObserved(const Face& face, float presence, Size2D source) noexcept {
    if (presence < options_.facePresence) {
        face_.reset();
    } else {
        face_ = faceRoiFromLandmarks(face, source);
    }
}

void Tracker::poseDetected(std::span<const Detection> detections) noexcept {
    if (!detections.empty()) pose_ = poseRoiFromDetection(detections.front());
}

void Tracker::poseObserved(const std::array<Point2, 2>& alignment, float presence, float dt) noexcept {
    if (presence < options_.posePresence) {
        pose_.reset();
        for (auto& f : poseAux_) f.reset();
        return;
    }
    // MediaPipe's pose_landmark_filtering: auxiliary landmarks, scaled by the crop.
    constexpr OneEuroParams kAux{.minCutoff = 0.01f, .beta = 10.f, .derivativeCutoff = 1.f};
    std::array<Point2, 2> smoothed = alignment;
    if (dt > 0.f && pose_) {
        const float scale = 1.f / std::max(pose_->width, 1.f);
        for (std::size_t i = 0; i < 2; ++i) {
            smoothed[i].x = poseAux_[2 * i].apply(alignment[i].x, dt, scale, kAux);
            smoothed[i].y = poseAux_[2 * i + 1].apply(alignment[i].y, dt, scale, kAux);
        }
    } else {
        for (std::size_t i = 0; i < 2; ++i) {
            poseAux_[2 * i].reset(), poseAux_[2 * i + 1].reset();
            (void)poseAux_[2 * i].apply(alignment[i].x, 1.f, 1.f, kAux);  // starts the filters here
            (void)poseAux_[2 * i + 1].apply(alignment[i].y, 1.f, 1.f, kAux);
        }
    }
    pose_ = poseRoiFromLandmarks(smoothed);
}

void Tracker::palmsDetected(std::span<const Detection> detections) noexcept {
    for (const Detection& d : detections) {
        const auto free = std::ranges::find_if(hands_, [](const auto& h) { return !h.has_value(); });
        if (free == hands_.end()) return;
        const Roi  roi = handRoiFromPalm(d);
        const bool known = std::ranges::any_of(hands_, [&](const auto& h) {
            return h && roiOverlap(*h, roi) > options_.sameHandOverlap;
        });
        if (!known) *free = roi;
    }
}

void Tracker::handObserved(std::size_t slot, const Hand& hand, float presence, Size2D source) noexcept {
    if (slot >= kMaxHands) return;
    if (presence < options_.handPresence) {
        hands_[slot].reset();
    } else {
        hands_[slot] = handRoiFromLandmarks(hand, source);
    }
}

void Tracker::lost(Stage stage) noexcept {
    switch (stage) {
        case Stage::FaceLandmarks: face_.reset(); break;
        case Stage::PoseLandmarks:
            pose_.reset();
            for (auto& f : poseAux_) f.reset();
            break;
        case Stage::HandLandmarks0: hands_[0].reset(); break;
        case Stage::HandLandmarks1: hands_[1].reset(); break;
        default: break;  // detectors and the segmenter hold no track
    }
}

void Tracker::reset() noexcept {
    face_.reset();
    pose_.reset();
    for (auto& f : poseAux_) f.reset();
    hands_ = {};
}

}  // namespace danji::tracking::detail
