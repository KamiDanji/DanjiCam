// Danji Cam — SSD detector decoding for set A (private to src/tracking).
//
// The face, pose and palm detectors are BlazeFace-style single-shot detectors:
// raw boxes relative to fixed anchors, one logit per anchor, then weighted
// non-maximum suppression. Constants match MediaPipe's graphs for these models.
#pragma once

#include "preprocess.h"
#include "roi.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace danji::tracking::detail {

inline constexpr std::size_t kMaxDetectionKeypoints = 7;

struct DetectorSpec {
    Size2D                       input;
    std::array<std::uint8_t, 5>  strides{};
    std::uint8_t                 numLayers = 0;
    std::uint8_t                 numKeypoints = 0;
    std::uint8_t                 numCoords = 0;   // 4 box values + 2 per keypoint
    Normalization                norm;
    float                        minScore = 0.5f;
    float                        nmsIou = 0.3f;
};

// face_detection_short_range: 896 anchors. Keypoints: right eye, left eye, nose
// tip, mouth centre, right ear tragion, left ear tragion (the subject's sides).
inline constexpr DetectorSpec kFaceDetector{{128, 128}, {8, 16, 16, 16}, 4, 6, 16, kMinusOneToOne, 0.5f, 0.3f};
// pose_detection: 2254 anchors. Keypoints: hip centre, full-body scale point,
// shoulder centre, upper-body scale point.
inline constexpr DetectorSpec kPoseDetector{{224, 224}, {8, 16, 32, 32, 32}, 5, 4, 12, kMinusOneToOne, 0.5f, 0.3f};
// palm_detection_full: 2016 anchors. Keypoint 0 is the wrist centre, 2 the middle-finger base.
inline constexpr DetectorSpec kPalmDetector{{192, 192}, {8, 16, 16, 16}, 4, 7, 18, kZeroToOne, 0.5f, 0.3f};

// Anchor centres in [0,1] tensor space; anchors have a fixed size of 1.
[[nodiscard]] std::vector<Point2> ssdAnchors(const DetectorSpec& spec);

// A detection in source pixels.
struct Detection {
    float  score = 0.f;
    float  xMin = 0.f, yMin = 0.f, width = 0.f, height = 0.f;
    std::array<Point2, kMaxDetectionKeypoints> keypoints{};
};

// Decodes `boxes` ([anchors, numCoords]) and `logits` ([anchors]) of a detector
// fed with `inputRoi`, keeps scores >= minScore and applies weighted NMS. The
// result is sorted by score. `scratch` and `out` are reused between calls.
void decodeDetections(const DetectorSpec& spec, std::span<const Point2> anchors, std::span<const float> boxes,
                      std::span<const float> logits, const Roi& inputRoi, std::vector<Detection>& scratch,
                      std::vector<Detection>& out);

// Weighted NMS (MediaPipe WEIGHTED): each kept detection is the score-weighted
// mean of the candidates that overlap it by more than `iou`; it keeps the top score.
void weightedNms(std::vector<Detection>& candidates, float iou, std::vector<Detection>& out);

[[nodiscard]] float intersectionOverUnion(const Detection& a, const Detection& b) noexcept;

// Model ROIs from a detection (source pixels).
[[nodiscard]] Roi faceRoiFromDetection(const Detection& d) noexcept;  // for face_landmarks
[[nodiscard]] Roi poseRoiFromDetection(const Detection& d) noexcept;  // for pose_landmarks
[[nodiscard]] Roi handRoiFromPalm(const Detection& d) noexcept;       // for hand_landmarks

}  // namespace danji::tracking::detail
