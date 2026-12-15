// Danji Cam — SSD detector decoding for set A.
#include "detection.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace danji::tracking::detail {

std::vector<Point2> ssdAnchors(const DetectorSpec& spec) {
    std::vector<Point2> anchors;
    std::size_t layer = 0;
    while (layer < spec.numLayers) {
        // Layers with the same stride share one feature map: 2 anchors per layer
        // (aspect ratio 1 plus the interpolated scale), all of size 1.
        std::size_t last = layer;
        std::size_t perLocation = 0;
        while (last < spec.numLayers && spec.strides[last] == spec.strides[layer]) {
            perLocation += 2;
            ++last;
        }
        const std::uint32_t stride = spec.strides[layer];
        const std::uint32_t fw = (spec.input.width + stride - 1) / stride;
        const std::uint32_t fh = (spec.input.height + stride - 1) / stride;
        for (std::uint32_t y = 0; y < fh; ++y) {
            for (std::uint32_t x = 0; x < fw; ++x) {
                const Point2 c{(static_cast<float>(x) + 0.5f) / static_cast<float>(fw),
                               (static_cast<float>(y) + 0.5f) / static_cast<float>(fh)};
                anchors.insert(anchors.end(), perLocation, c);
            }
        }
        layer = last;
    }
    return anchors;
}

float intersectionOverUnion(const Detection& a, const Detection& b) noexcept {
    const float x0 = std::max(a.xMin, b.xMin), y0 = std::max(a.yMin, b.yMin);
    const float x1 = std::min(a.xMin + a.width, b.xMin + b.width);
    const float y1 = std::min(a.yMin + a.height, b.yMin + b.height);
    const float inter = std::max(0.f, x1 - x0) * std::max(0.f, y1 - y0);
    const float uni = a.width * a.height + b.width * b.height - inter;
    return uni > 0.f ? inter / uni : 0.f;
}

void weightedNms(std::vector<Detection>& candidates, float iou, std::vector<Detection>& out) {
    out.clear();
    std::ranges::sort(candidates, std::greater{}, &Detection::score);
    std::size_t remaining = candidates.size();
    while (remaining > 0) {
        const Detection top = candidates.front();
        Detection       merged{};
        float           total = 0.f;
        std::size_t     kept = 0;
        for (std::size_t i = 0; i < remaining; ++i) {
            const Detection& c = candidates[i];
            if (i == 0 || intersectionOverUnion(top, c) > iou) {
                total += c.score;
                merged.xMin += c.xMin * c.score;
                merged.yMin += c.yMin * c.score;
                merged.width += c.width * c.score;
                merged.height += c.height * c.score;
                for (std::size_t k = 0; k < kMaxDetectionKeypoints; ++k) {
                    merged.keypoints[k].x += c.keypoints[k].x * c.score;
                    merged.keypoints[k].y += c.keypoints[k].y * c.score;
                }
            } else {
                candidates[kept++] = c;  // stays for a later round; order is kept
            }
        }
        const float inv = 1.f / total;
        merged.score = top.score;
        merged.xMin *= inv, merged.yMin *= inv, merged.width *= inv, merged.height *= inv;
        for (auto& k : merged.keypoints) k.x *= inv, k.y *= inv;
        out.push_back(merged);
        remaining = kept;
    }
}

void decodeDetections(const DetectorSpec& spec, std::span<const Point2> anchors, std::span<const float> boxes,
                      std::span<const float> logits, const Roi& inputRoi, std::vector<Detection>& scratch,
                      std::vector<Detection>& out) {
    scratch.clear();
    const float sw = static_cast<float>(spec.input.width), sh = static_cast<float>(spec.input.height);
    // Score threshold on the logit: sigmoid(x) >= p  <=>  x >= log(p / (1 - p)).
    const float minLogit = std::log(spec.minScore / (1.f - spec.minScore));
    const std::size_t n = std::min({anchors.size(), logits.size(), boxes.size() / spec.numCoords});
    for (std::size_t i = 0; i < n; ++i) {
        const float logit = std::clamp(logits[i], -100.f, 100.f);
        if (logit < minLogit) continue;
        const float* raw = &boxes[i * spec.numCoords];
        const Point2 a = anchors[i];
        // Tensor-space [0,1] (box values are in input pixels, relative to the anchor).
        const float cx = raw[0] / sw + a.x, cy = raw[1] / sh + a.y;
        const float w = raw[2] / sw, h = raw[3] / sh;
        Detection d;
        d.score = 1.f / (1.f + std::exp(-logit));
        // Tensor -> source pixels. The detector input is an unrotated letterbox, so a box stays a box.
        const Point2 p0 = tensorToSource(inputRoi, spec.input, (cx - w * 0.5f) * sw, (cy - h * 0.5f) * sh);
        const Point2 p1 = tensorToSource(inputRoi, spec.input, (cx + w * 0.5f) * sw, (cy + h * 0.5f) * sh);
        d.xMin = std::min(p0.x, p1.x), d.yMin = std::min(p0.y, p1.y);
        d.width = std::fabs(p1.x - p0.x), d.height = std::fabs(p1.y - p0.y);
        for (std::size_t k = 0; k < spec.numKeypoints; ++k) {
            const float kx = raw[4 + 2 * k] / sw + a.x, ky = raw[5 + 2 * k] / sh + a.y;
            d.keypoints[k] = tensorToSource(inputRoi, spec.input, kx * sw, ky * sh);
        }
        scratch.push_back(d);
    }
    weightedNms(scratch, spec.nmsIou, out);
}

namespace {

Roi boxRoi(const Detection& d, float rotation) noexcept {
    return {.centerX = d.xMin + d.width * 0.5f, .centerY = d.yMin + d.height * 0.5f, .width = d.width,
            .height = d.height, .rotation = rotation};
}

}  // namespace

Roi faceRoiFromDetection(const Detection& d) noexcept {
    // Eye line horizontal; the box grown 1.5x (face_landmarker).
    const float rotation = rotationFromPoints(d.keypoints[0], d.keypoints[1], 0.f);
    return transformRect(boxRoi(d, rotation), {.scaleX = 1.5f, .scaleY = 1.5f});
}

Roi poseRoiFromDetection(const Detection& d) noexcept {
    // Hip centre to the full-body scale point, pointing up; grown 1.25x (pose_landmarker).
    const Roi r = alignmentRect(d.keypoints[0], d.keypoints[1], std::numbers::pi_v<float> * 0.5f);
    return transformRect(r, {.scaleX = 1.25f, .scaleY = 1.25f});
}

Roi handRoiFromPalm(const Detection& d) noexcept {
    // Wrist to middle-finger base, pointing up; grown 2.6x and shifted towards the fingers.
    const float rotation = rotationFromPoints(d.keypoints[0], d.keypoints[2], std::numbers::pi_v<float> * 0.5f);
    return transformRect(boxRoi(d, rotation), {.scaleX = 2.6f, .scaleY = 2.6f, .shiftY = -0.5f});
}

}  // namespace danji::tracking::detail
