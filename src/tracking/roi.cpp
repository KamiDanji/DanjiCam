// Danji Cam — regions of interest for the tracking models.
#include "roi.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace danji::tracking::detail {

Roi fullFrameRoi(Size2D source, float aspect) noexcept {
    const float w = static_cast<float>(source.width), h = static_cast<float>(source.height);
    Roi roi{.centerX = w * 0.5f, .centerY = h * 0.5f, .width = w, .height = h};
    if (w / h > aspect) {
        roi.height = w / aspect;  // pad top and bottom
    } else {
        roi.width = h * aspect;   // pad left and right
    }
    return roi;
}

UvAffine roiToUv(const Roi& roi, Size2D tensor, Size2D source) noexcept {
    const float c = std::cos(roi.rotation), s = std::sin(roi.rotation);
    const float sx = roi.width / static_cast<float>(tensor.width);   // source pixels per tensor pixel
    const float sy = roi.height / static_cast<float>(tensor.height);
    const float iw = 1.f / static_cast<float>(source.width), ih = 1.f / static_cast<float>(source.height);
    // source = R * ((p - tensor/2) * s) + centre, then divided by the source size.
    const float ox = roi.centerX - c * roi.width * 0.5f + s * roi.height * 0.5f;
    const float oy = roi.centerY - s * roi.width * 0.5f - c * roi.height * 0.5f;
    return {{{c * sx * iw, -s * sy * iw, ox * iw}, {s * sx * ih, c * sy * ih, oy * ih}}};
}

Point2 tensorToSource(const Roi& roi, Size2D tensor, float x, float y) noexcept {
    const float c = std::cos(roi.rotation), s = std::sin(roi.rotation);
    const float lx = (x / static_cast<float>(tensor.width) - 0.5f) * roi.width;
    const float ly = (y / static_cast<float>(tensor.height) - 0.5f) * roi.height;
    return {roi.centerX + c * lx - s * ly, roi.centerY + s * lx + c * ly};
}

float normalizeRadians(float angle) noexcept {
    constexpr float twoPi = 2.f * std::numbers::pi_v<float>;
    return angle - twoPi * std::floor((angle + std::numbers::pi_v<float>) / twoPi);
}

float rotationFromPoints(Point2 start, Point2 end, float targetAngle) noexcept {
    return normalizeRadians(targetAngle - std::atan2(-(end.y - start.y), end.x - start.x));
}

Roi transformRect(Roi roi, const RectTransform& t) noexcept {
    if (roi.rotation == 0.f) {
        roi.centerX += roi.width * t.shiftX;
        roi.centerY += roi.height * t.shiftY;
    } else {
        const float c = std::cos(roi.rotation), s = std::sin(roi.rotation);
        roi.centerX += roi.width * t.shiftX * c - roi.height * t.shiftY * s;
        roi.centerY += roi.width * t.shiftX * s + roi.height * t.shiftY * c;
    }
    if (t.squareLong) {
        const float side = std::max(roi.width, roi.height);
        roi.width = roi.height = side;
    }
    roi.width *= t.scaleX;
    roi.height *= t.scaleY;
    return roi;
}

Roi alignmentRect(Point2 center, Point2 scale, float targetAngle) noexcept {
    const float side = 2.f * std::hypot(scale.x - center.x, scale.y - center.y);
    return {.centerX = center.x, .centerY = center.y, .width = side, .height = side,
            .rotation = rotationFromPoints(center, scale, targetAngle)};
}

Roi rotatedBounds(std::span<const Point2> points, float rotation) noexcept {
    if (points.empty()) return {};
    float minX = std::numeric_limits<float>::max(), maxX = std::numeric_limits<float>::lowest();
    float minY = minX, maxY = maxX;
    for (const Point2& p : points) {
        minX = std::min(minX, p.x), maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y), maxY = std::max(maxY, p.y);
    }
    const Point2 axisCenter{(minX + maxX) * 0.5f, (minY + maxY) * 0.5f};
    // Bounds in the frame rotated back by `rotation`.
    const float c = std::cos(-rotation), s = std::sin(-rotation);
    float pMinX = std::numeric_limits<float>::max(), pMaxX = std::numeric_limits<float>::lowest();
    float pMinY = pMinX, pMaxY = pMaxX;
    for (const Point2& p : points) {
        const float dx = p.x - axisCenter.x, dy = p.y - axisCenter.y;
        const float rx = dx * c - dy * s, ry = dx * s + dy * c;
        pMinX = std::min(pMinX, rx), pMaxX = std::max(pMaxX, rx);
        pMinY = std::min(pMinY, ry), pMaxY = std::max(pMaxY, ry);
    }
    const float pcx = (pMinX + pMaxX) * 0.5f, pcy = (pMinY + pMaxY) * 0.5f;
    const float rc = std::cos(rotation), rs = std::sin(rotation);
    return {.centerX = axisCenter.x + pcx * rc - pcy * rs,
            .centerY = axisCenter.y + pcx * rs + pcy * rc,
            .width = pMaxX - pMinX,
            .height = pMaxY - pMinY,
            .rotation = rotation};
}

Roi axisAlignedBounds(std::span<const Point2> points, float rotation) noexcept {
    if (points.empty()) return {};
    float minX = std::numeric_limits<float>::max(), maxX = std::numeric_limits<float>::lowest();
    float minY = minX, maxY = maxX;
    for (const Point2& p : points) {
        minX = std::min(minX, p.x), maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y), maxY = std::max(maxY, p.y);
    }
    return {.centerX = (minX + maxX) * 0.5f, .centerY = (minY + maxY) * 0.5f, .width = maxX - minX,
            .height = maxY - minY, .rotation = rotation};
}

}  // namespace danji::tracking::detail
