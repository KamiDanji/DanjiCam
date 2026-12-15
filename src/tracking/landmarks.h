// Danji Cam — landmark decoding for set A (private to src/tracking).
//
// Landmark models see a rotated square crop (`roi`) and report points in input
// pixels. These functions map them back to the source frame and fill the public
// tracking types: x, y normalized to the source size, z in units of the source
// width (smaller = closer), confidence in [0,1].
#pragma once

#include "roi.h"

#include <danji/tracking/tracking_types.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <span>

namespace danji::tracking::detail {

[[nodiscard]] inline float sigmoid(float x) noexcept { return 1.f / (1.f + std::exp(-x)); }

inline constexpr Size2D      kFaceLandmarksInput{256, 256};
inline constexpr std::size_t kFaceMeshPoints = 478;  // 468 mesh + 10 iris
inline constexpr Size2D      kPoseLandmarksInput{256, 256};
inline constexpr std::size_t kPoseModelPoints = 39;  // 33 joints + 2 alignment + 4 unused
inline constexpr Size2D      kHandLandmarksInput{224, 224};
inline constexpr std::size_t kBlendshapeInputPoints = 146;
inline constexpr std::size_t kBlendshapeCount = 52;

// face_landmarks output 0 ([1434] = 478 x xyz) -> Face. `presence` in [0,1]
// becomes every landmark's confidence. Also sets yaw, pitch and roll.
void decodeFace(std::span<const float> mesh, float presence, const Roi& roi, Size2D source, Face& out);

// Head orientation from the mesh, in radians (docs/api/tracking.md):
// roll  > 0: the head tilts clockwise in the image;
// yaw   > 0: the nose turns towards image-left;
// pitch > 0: the nose turns down.
void estimateHeadPose(Face& face, Size2D source) noexcept;

// The face_landmarks crop for the next frame, from this frame's mesh.
[[nodiscard]] Roi faceRoiFromLandmarks(const Face& face, Size2D source) noexcept;

// face_blendshapes input: x, y in source pixels of the 146 landmarks it uses.
void blendshapeInput(const Face& face, Size2D source, std::span<float> out);
// face_blendshapes output (52 ARKit-style scores) -> Face::expressions.
void applyBlendshapes(std::span<const float> scores, Face& face) noexcept;
// The model's channel order (for tests and diagnostics).
[[nodiscard]] std::span<const char* const> blendshapeNames() noexcept;

// pose_landmarks output 0 ([195] = 39 x {x, y, z, visibility, presence}) -> BodyPose.
// Visibility and presence are logits; a joint's confidence is its visibility.
// `alignment` receives points 33 and 34 (hip centre, scale point) in source pixels.
// `heatmap` (output 3, [64, 64, 39]) refines x and y as MediaPipe does: the
// confidence-weighted mean over a 7x7 window, where the peak is >= 0.5. Empty: none.
void decodePose(std::span<const float> raw, std::span<const float> heatmap, const Roi& roi, Size2D source,
                BodyPose& out, std::array<Point2, 2>& alignment);
// The pose_landmarks crop for the next frame.
[[nodiscard]] Roi poseRoiFromLandmarks(const std::array<Point2, 2>& alignment) noexcept;

// hand_landmarks output 0 ([63] = 21 x xyz) -> Hand. `presence` in [0,1] is every
// landmark's confidence. `rightScore` is the model's handedness output (MediaPipe's
// "Right" score, which assumes a mirrored selfie image).
void decodeHand(std::span<const float> raw, float presence, float rightScore, bool mirrored, const Roi& roi,
                Size2D source, Hand& out);
// The hand_landmarks crop for the next frame.
[[nodiscard]] Roi handRoiFromLandmarks(const Hand& hand, Size2D source) noexcept;

}  // namespace danji::tracking::detail
