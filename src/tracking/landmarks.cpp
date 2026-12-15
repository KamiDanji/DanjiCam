// Danji Cam — landmark decoding for set A.
#include "landmarks.h"

#include <algorithm>
#include <numbers>

namespace danji::tracking::detail {

namespace {

constexpr float kHalfPi = std::numbers::pi_v<float> * 0.5f;

// Input pixels of a landmark model -> a normalized source landmark. z is scaled
// like x, then divided by `zNormalize` (MediaPipe's normalize_z for the model).
Landmark project(const Roi& roi, Size2D tensor, Size2D source, float x, float y, float z, float zNormalize,
                 float confidence) noexcept {
    const Point2 p = tensorToSource(roi, tensor, x, y);
    const float  zPx = z / static_cast<float>(tensor.width) * roi.width / zNormalize;
    return {.x = p.x / static_cast<float>(source.width),
            .y = p.y / static_cast<float>(source.height),
            .z = zPx / static_cast<float>(source.width),
            .confidence = confidence};
}

Point2 toPixels(const Landmark& l, Size2D source) noexcept {
    return {l.x * static_cast<float>(source.width), l.y * static_cast<float>(source.height)};
}

struct Vec3 {
    float x, y, z;
};
Vec3 sub(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 scale(Vec3 a, float s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
Vec3 cross(Vec3 a, Vec3 b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 normalize(Vec3 a) noexcept {
    const float n = std::sqrt(dot(a, a));
    return n > 0.f ? scale(a, 1.f / n) : a;
}

// The 146 face landmarks face_blendshapes reads (MediaPipe face_blendshapes_graph).
constexpr std::array<std::uint16_t, kBlendshapeInputPoints> kBlendshapeLandmarks = {
    0,   1,   4,   5,   6,   7,   8,   10,  13,  14,  17,  21,  33,  37,  39,  40,  46,  52,  53,  54,  55,
    58,  61,  63,  65,  66,  67,  70,  78,  80,  81,  82,  84,  87,  88,  91,  93,  95,  103, 105, 107, 109,
    127, 132, 133, 136, 144, 145, 146, 148, 149, 150, 152, 153, 154, 155, 157, 158, 159, 160, 161, 162, 163,
    168, 172, 173, 176, 178, 181, 185, 191, 195, 197, 234, 246, 249, 251, 263, 267, 269, 270, 276, 282, 283,
    284, 285, 288, 291, 293, 295, 296, 297, 300, 308, 310, 311, 312, 314, 317, 318, 321, 323, 324, 332, 334,
    336, 338, 356, 361, 362, 365, 373, 374, 375, 377, 378, 379, 380, 381, 382, 384, 385, 386, 387, 388, 389,
    390, 397, 398, 400, 402, 405, 409, 415, 454, 466, 468, 469, 470, 471, 472, 473, 474, 475, 476, 477};

constexpr std::array<const char*, kBlendshapeCount> kBlendshapeNames = {
    "_neutral",         "browDownLeft",     "browDownRight",    "browInnerUp",       "browOuterUpLeft",
    "browOuterUpRight", "cheekPuff",        "cheekSquintLeft",  "cheekSquintRight",  "eyeBlinkLeft",
    "eyeBlinkRight",    "eyeLookDownLeft",  "eyeLookDownRight", "eyeLookInLeft",     "eyeLookInRight",
    "eyeLookOutLeft",   "eyeLookOutRight",  "eyeLookUpLeft",    "eyeLookUpRight",    "eyeSquintLeft",
    "eyeSquintRight",   "eyeWideLeft",      "eyeWideRight",     "jawForward",        "jawLeft",
    "jawOpen",          "jawRight",         "mouthClose",       "mouthDimpleLeft",   "mouthDimpleRight",
    "mouthFrownLeft",   "mouthFrownRight",  "mouthFunnel",      "mouthLeft",         "mouthLowerDownLeft",
    "mouthLowerDownRight", "mouthPressLeft", "mouthPressRight", "mouthPucker",       "mouthRight",
    "mouthRollLower",   "mouthRollUpper",   "mouthShrugLower",  "mouthShrugUpper",   "mouthSmileLeft",
    "mouthSmileRight",  "mouthStretchLeft", "mouthStretchRight", "mouthUpperUpLeft", "mouthUpperUpRight",
    "noseSneerLeft",    "noseSneerRight"};

// Expression channel -> blendshape index. TongueOut has no channel in this model.
constexpr std::array<int, static_cast<std::size_t>(Expression::Count)> kExpressionSource = {
    9,  10,  // EyeBlinkLeft, EyeBlinkRight
    21, 22,  // EyeWideLeft, EyeWideRight
    19, 20,  // EyeSquintLeft, EyeSquintRight
    1,  2,   // BrowDownLeft, BrowDownRight
    3,       // BrowInnerUp
    4,  5,   // BrowOuterUpLeft, BrowOuterUpRight
    25,      // JawOpen
    44, 45,  // MouthSmileLeft, MouthSmileRight
    30, 31,  // MouthFrownLeft, MouthFrownRight
    38,      // MouthPucker
    32,      // MouthFunnel
    6,       // CheekPuff
    -1,      // TongueOut
};

// The hand landmarks HandLandmarksToRect uses: wrist, thumb base, and the two
// lowest joints of each finger.
constexpr std::array<std::uint8_t, 12> kHandRoiLandmarks = {0, 1, 2, 3, 5, 6, 9, 10, 13, 14, 17, 18};

}  // namespace

// ---------------------------------------------------------------- face

void decodeFace(std::span<const float> mesh, float presence, const Roi& roi, Size2D source, Face& out) {
    const std::size_t n = std::min(mesh.size() / 3, kFaceMeshPoints);
    out.landmarks.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        out.landmarks[i] = project(roi, kFaceLandmarksInput, source, mesh[3 * i], mesh[3 * i + 1],
                                   mesh[3 * i + 2], 1.f, presence);
    }
    estimateHeadPose(out, source);
}

void estimateHeadPose(Face& face, Size2D source) noexcept {
    if (face.landmarks.size() < 468) return;
    const float w = static_cast<float>(source.width), h = static_cast<float>(source.height);
    auto at = [&](std::size_t i) {
        const Landmark& l = face.landmarks[i];
        return Vec3{l.x * w, l.y * h, l.z * w};
    };
    // Head axes in camera space (x right, y down, z away from the camera):
    // X from the subject's right eye corner (33) to the left one (263), Y from
    // the forehead (10) down to the chin (152), made orthogonal to X.
    const Vec3 x = normalize(sub(at(263), at(33)));
    Vec3       y = sub(at(152), at(10));
    y = normalize(sub(y, scale(x, dot(y, x))));
    const Vec3 z = cross(x, y);
    // R = [x y z] = Rz(roll) * Ry(yaw) * Rx(pitch).
    face.roll = std::atan2(x.y, x.x);
    face.yaw = -std::asin(std::clamp(x.z, -1.f, 1.f));
    face.pitch = std::atan2(y.z, z.z);
}

Roi faceRoiFromLandmarks(const Face& face, Size2D source) noexcept {
    if (face.landmarks.size() < 468) return {};
    std::array<Point2, kFaceMeshPoints> points{};
    const std::size_t n = std::min(face.landmarks.size(), points.size());
    for (std::size_t i = 0; i < n; ++i) points[i] = toPixels(face.landmarks[i], source);
    const float rotation = rotationFromPoints(points[33], points[263], 0.f);
    const Roi   box = axisAlignedBounds(std::span(points.data(), n), rotation);
    return transformRect(box, {.scaleX = 1.5f, .scaleY = 1.5f});
}

void blendshapeInput(const Face& face, Size2D source, std::span<float> out) {
    for (std::size_t i = 0; i < kBlendshapeLandmarks.size() && 2 * i + 1 < out.size(); ++i) {
        const std::size_t idx = kBlendshapeLandmarks[i];
        const Point2      p = idx < face.landmarks.size() ? toPixels(face.landmarks[idx], source) : Point2{};
        out[2 * i] = p.x;
        out[2 * i + 1] = p.y;
    }
}

void applyBlendshapes(std::span<const float> scores, Face& face) noexcept {
    for (std::size_t e = 0; e < kExpressionSource.size(); ++e) {
        const int src = kExpressionSource[e];
        if (src >= 0 && static_cast<std::size_t>(src) < scores.size()) {
            face.expressions[e] = std::clamp(scores[static_cast<std::size_t>(src)], 0.f, 1.f);
        } else {
            face.expressions[e].reset();
        }
    }
}

std::span<const char* const> blendshapeNames() noexcept { return kBlendshapeNames; }

// ---------------------------------------------------------------- pose

namespace {

// MediaPipe RefineLandmarksFromHeatmap (kernel 7, min confidence 0.5) on one point
// in input pixels.
Point2 refineFromHeatmap(std::span<const float> heatmap, std::size_t channel, Point2 p) noexcept {
    constexpr int kSize = 64, kOffset = 3;
    constexpr float kMinConfidence = 0.5f;
    const float tw = static_cast<float>(kPoseLandmarksInput.width), th = static_cast<float>(kPoseLandmarksInput.height);
    const int   col = static_cast<int>(p.x / tw * kSize), row = static_cast<int>(p.y / th * kSize);
    if (col < 0 || col >= kSize || row < 0 || row >= kSize) return p;
    float sum = 0.f, peak = 0.f, wCol = 0.f, wRow = 0.f;
    for (int r = std::max(0, row - kOffset); r < std::min(kSize, row + kOffset + 1); ++r) {
        for (int c = std::max(0, col - kOffset); c < std::min(kSize, col + kOffset + 1); ++c) {
            const float conf = sigmoid(heatmap[(static_cast<std::size_t>(r) * kSize + static_cast<std::size_t>(c)) *
                                                   kPoseModelPoints + channel]);
            sum += conf;
            peak = std::max(peak, conf);
            wCol += static_cast<float>(c) * conf;
            wRow += static_cast<float>(r) * conf;
        }
    }
    if (peak < kMinConfidence || sum <= 0.f) return p;
    return {wCol / sum / kSize * tw, wRow / sum / kSize * th};
}

}  // namespace

void decodePose(std::span<const float> raw, std::span<const float> heatmap, const Roi& roi, Size2D source,
                BodyPose& out, std::array<Point2, 2>& alignment) {
    constexpr std::size_t stride = 5;
    if (raw.size() < kPoseModelPoints * stride) return;
    const bool refine = heatmap.size() >= 64u * 64u * kPoseModelPoints;
    auto point = [&](std::size_t i) {
        const Point2 p{raw[i * stride], raw[i * stride + 1]};
        return refine ? refineFromHeatmap(heatmap, i, p) : p;
    };
    for (std::size_t i = 0; i < out.joints.size(); ++i) {
        const float* v = &raw[i * stride];
        const Point2 p = point(i);
        out.joints[i] = project(roi, kPoseLandmarksInput, source, p.x, p.y, v[2], 1.f, sigmoid(v[3]));
    }
    for (std::size_t i = 0; i < 2; ++i) {
        const Point2 p = point(33 + i);
        alignment[i] = tensorToSource(roi, kPoseLandmarksInput, p.x, p.y);
    }
}

Roi poseRoiFromLandmarks(const std::array<Point2, 2>& alignment) noexcept {
    const Roi r = alignmentRect(alignment[0], alignment[1], kHalfPi);
    return transformRect(r, {.scaleX = 1.25f, .scaleY = 1.25f});
}

// ---------------------------------------------------------------- hands

void decodeHand(std::span<const float> raw, float presence, float rightScore, bool mirrored, const Roi& roi,
                Size2D source, Hand& out) {
    if (raw.size() < kHandLandmarkCount * 3) return;
    for (std::size_t i = 0; i < kHandLandmarkCount; ++i) {
        out.landmarks[i] = project(roi, kHandLandmarksInput, source, raw[3 * i], raw[3 * i + 1], raw[3 * i + 2],
                                   0.4f, presence);
    }
    // The model labels hands as they appear in a mirrored (selfie) image. On an
    // unmirrored camera image its "Right" is the subject's left hand.
    const bool labelRight = rightScore > 0.5f;
    out.handedness = (labelRight == mirrored) ? Handedness::Right : Handedness::Left;
}

Roi handRoiFromLandmarks(const Hand& hand, Size2D source) noexcept {
    std::array<Point2, kHandRoiLandmarks.size()> points{};
    for (std::size_t i = 0; i < points.size(); ++i) points[i] = toPixels(hand.landmarks[kHandRoiLandmarks[i]], source);
    // Wrist to the mean of the index/ring bases averaged with the middle base, pointing up.
    const Point2 wrist = points[0];
    Point2       mid{(points[4].x + points[8].x) * 0.5f, (points[4].y + points[8].y) * 0.5f};
    mid = {(mid.x + points[6].x) * 0.5f, (mid.y + points[6].y) * 0.5f};
    const float rotation = rotationFromPoints(wrist, mid, kHalfPi);
    const Roi   box = rotatedBounds(points, rotation);
    return transformRect(box, {.scaleX = 2.f, .scaleY = 2.f, .shiftY = -0.1f});
}

}  // namespace danji::tracking::detail
