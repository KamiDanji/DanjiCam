// Danji Cam — the tracking cascade's state (M2.4): which crops to run on the next
// frame, from what the last frame found. Pure CPU and deterministic; the engine
// runs the models and feeds the decoded results back.
//
// Like MediaPipe's landmarkers in video mode, a part found once is tracked from
// its own landmarks (the next crop comes from this frame's points) and its
// detector runs again only when it is lost. A detection becomes a landmark crop
// on the next frame (one frame to acquire a part).
#pragma once

#include "detection.h"
#include "roi.h"
#include "smoothing.h"

#include <danji/tracking/tracking_engine.h>
#include <danji/tracking/tracking_types.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace danji::tracking::detail {

// One model input per stage; the hand landmark model has one instance per hand.
enum class Stage : std::uint8_t {
    FaceDetector, FaceLandmarks, PoseDetector, PoseLandmarks, PalmDetector, HandLandmarks0, HandLandmarks1,
    Segmenter, Count
};
inline constexpr std::size_t kStageCount = static_cast<std::size_t>(Stage::Count);
inline constexpr std::size_t kMaxHands   = 2;

// A model input to prepare. Without `roi` the stage's whole-frame crop is used
// (letterboxed for detectors, stretched for the segmenter), sized when the frame is known.
struct Crop {
    Stage              stage = Stage::FaceDetector;
    std::optional<Roi> roi;
};

// The crop of a stage over a whole frame of `source` size.
[[nodiscard]] Roi wholeFrameCrop(Stage stage, Size2D source) noexcept;

// Intersection over union of the axis-aligned bounds of two (rotated) ROIs.
[[nodiscard]] float roiOverlap(const Roi& a, const Roi& b) noexcept;

struct TrackerOptions {
    float         facePresence = 0.5f;  // below: the face is lost (sigmoid of face_landmarks output 1)
    float         posePresence = 0.5f;  // pose_landmarks output 1
    float         handPresence = 0.5f;  // hand_landmarks output 1
    std::uint32_t palmInterval = 3;     // with one hand tracked, look for the other every N runs
    float         sameHandOverlap = 0.5f;  // a palm or hand crop overlapping a tracked hand this much is that hand
};

class Tracker {
public:
    explicit Tracker(TrackerOptions options = {}) noexcept : options_(options) {}

    // The crops for the next run. Parts that `config` disables are dropped.
    void plan(const TrackingConfig& config, std::vector<Crop>& out);

    // Results of the last plan's crops, in any order. Only stages that ran are reported.
    void faceDetected(std::span<const Detection> detections) noexcept;
    void faceObserved(const Face& face, float presence, Size2D source) noexcept;
    void poseDetected(std::span<const Detection> detections) noexcept;
    // `dt`: seconds since the previous pose observation (0 if unknown). The
    // alignment points are smoothed before they place the next crop, as MediaPipe
    // does (One-Euro, min cutoff 0.01, beta 10), so the crop does not jitter.
    void poseObserved(const std::array<Point2, 2>& alignment, float presence, float dt = 0.f) noexcept;
    void palmsDetected(std::span<const Detection> detections) noexcept;
    void handObserved(std::size_t slot, const Hand& hand, float presence, Size2D source) noexcept;
    // A stage failed to run: its part is lost.
    void lost(Stage stage) noexcept;

    // Drops every track (frame size change, errors).
    void reset() noexcept;

    [[nodiscard]] const std::optional<Roi>& faceRoi() const noexcept { return face_; }
    [[nodiscard]] const std::optional<Roi>& poseRoi() const noexcept { return pose_; }
    [[nodiscard]] const std::optional<Roi>& handRoi(std::size_t slot) const noexcept { return hands_[slot]; }
    [[nodiscard]] std::uint64_t runs() const noexcept { return runs_; }

private:
    TrackerOptions                              options_;
    std::optional<Roi>                          face_, pose_;
    std::array<std::optional<Roi>, kMaxHands>   hands_;
    std::array<OneEuroFilter, 4>                poseAux_;  // alignment points x, y
    std::uint64_t                               runs_ = 0;
};

}  // namespace danji::tracking::detail
