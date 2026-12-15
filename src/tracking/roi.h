// Danji Cam — regions of interest for the tracking models (private to src/tracking).
//
// Everything here works in source pixels (x right, y down). Angles are radians,
// positive = clockwise in the image, as in MediaPipe's NormalizedRect.rotation.
// The rectangle rules mirror MediaPipe's DetectionsToRects, AlignmentPointsRects,
// HandLandmarksToRect and RectTransformation calculators, so set A sees the crops
// it was trained on.
#pragma once

#include <danji/core/types.h>

#include <array>
#include <span>

namespace danji::tracking::detail {

struct Point2 {
    float x = 0.f, y = 0.f;
};

// A rotated rectangle in source pixels: the region a model looks at.
struct Roi {
    float centerX = 0.f, centerY = 0.f;
    float width = 0.f, height = 0.f;
    float rotation = 0.f;  // radians, clockwise in image space (y down)
};

// The whole frame, letterboxed to `aspect` (tensor width / height) without cropping.
[[nodiscard]] Roi fullFrameRoi(Size2D source, float aspect) noexcept;

// Two rows of the affine map from a tensor pixel (x, y, 1) to a source UV.
using UvAffine = std::array<std::array<float, 3>, 2>;
[[nodiscard]] UvAffine roiToUv(const Roi& roi, Size2D tensor, Size2D source) noexcept;
// Maps a point in tensor pixels back to source pixels (decoding landmarks).
[[nodiscard]] Point2 tensorToSource(const Roi& roi, Size2D tensor, float x, float y) noexcept;

// Wraps to [-pi, pi).
[[nodiscard]] float normalizeRadians(float angle) noexcept;

// The rotation that turns the vector start -> end to `targetAngle` (0 = pointing
// right, pi/2 = pointing up), as MediaPipe computes it.
[[nodiscard]] float rotationFromPoints(Point2 start, Point2 end, float targetAngle) noexcept;

// MediaPipe RectTransformation: shift (in units of the rect, along its rotated
// axes), then square on the long side, then scale.
struct RectTransform {
    float scaleX = 1.f, scaleY = 1.f;
    float shiftX = 0.f, shiftY = 0.f;
    bool  squareLong = true;
};
[[nodiscard]] Roi transformRect(Roi roi, const RectTransform& t) noexcept;

// A square of side 2 * |scale - center| around `center` (AlignmentPointsRects).
[[nodiscard]] Roi alignmentRect(Point2 center, Point2 scale, float targetAngle) noexcept;

// The smallest rectangle rotated by `rotation` that holds `points` (HandLandmarksToRect).
[[nodiscard]] Roi rotatedBounds(std::span<const Point2> points, float rotation) noexcept;

// Axis-aligned bounds of `points`, with the given rotation (DetectionsToRects
// on a landmark-derived detection).
[[nodiscard]] Roi axisAlignedBounds(std::span<const Point2> points, float rotation) noexcept;

}  // namespace danji::tracking::detail
