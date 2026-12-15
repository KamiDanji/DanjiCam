// Set-A decoders: SSD anchors and boxes, weighted NMS, MediaPipe's ROI rules,
// landmark projection, head pose, blendshapes and handedness. Synthetic inputs with
// known answers; parity with MediaPipe on real images is tools/models/compare_tracking.py.
#include "detection.h"
#include "landmarks.h"
#include "roi.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <vector>

namespace danji::tracking::detail {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

TEST(AnchorsTest, CountsMatchTheModelOutputs) {
    EXPECT_EQ(ssdAnchors(kFaceDetector).size(), 896u);
    EXPECT_EQ(ssdAnchors(kPoseDetector).size(), 2254u);
    EXPECT_EQ(ssdAnchors(kPalmDetector).size(), 2016u);
}

TEST(AnchorsTest, CentresFollowTheFeatureMaps) {
    const auto a = ssdAnchors(kFaceDetector);
    // Stride 8 on 128: 16x16 cells, 2 anchors each.
    EXPECT_FLOAT_EQ(a[0].x, 0.5f / 16); EXPECT_FLOAT_EQ(a[0].y, 0.5f / 16);
    EXPECT_FLOAT_EQ(a[1].x, 0.5f / 16);
    EXPECT_FLOAT_EQ(a[2].x, 1.5f / 16);
    // Then stride 16 (three layers merged): 8x8 cells, 6 anchors each.
    EXPECT_FLOAT_EQ(a[512].x, 0.5f / 8); EXPECT_FLOAT_EQ(a[512].y, 0.5f / 8);
    EXPECT_FLOAT_EQ(a[517].x, 0.5f / 8);
    EXPECT_FLOAT_EQ(a[518].x, 1.5f / 8);
    EXPECT_FLOAT_EQ(a.back().x, 7.5f / 8); EXPECT_FLOAT_EQ(a.back().y, 7.5f / 8);
}

TEST(DetectionTest, DecodesBoxesAndKeypointsIntoSourcePixels) {
    const auto anchors = ssdAnchors(kFaceDetector);
    std::vector<float> boxes(anchors.size() * kFaceDetector.numCoords, 0.f);
    std::vector<float> logits(anchors.size(), -10.f);
    const std::size_t i = 520;  // an anchor of the 8x8 map
    logits[i] = 3.f;
    float* raw = &boxes[i * kFaceDetector.numCoords];
    raw[0] = 4.f, raw[1] = -8.f;   // centre offset, input pixels
    raw[2] = 32.f, raw[3] = 16.f;  // size, input pixels
    raw[4] = -10.f, raw[5] = 0.f;  // keypoint 0
    raw[6] = 10.f, raw[7] = 0.f;   // keypoint 1
    // A 256x512 (portrait) source letterboxed into the 128x128 input: 4 source px per input px.
    const Size2D source{256, 512};
    const Roi    roi = fullFrameRoi(source, 1.f);
    std::vector<Detection> scratch, out;
    decodeDetections(kFaceDetector, anchors, boxes, logits, roi, scratch, out);
    ASSERT_EQ(out.size(), 1u);
    const Detection& d = out[0];
    EXPECT_NEAR(d.score, 1.f / (1.f + std::exp(-3.f)), 1e-6);
    // Input-space centre (anchor * 128 + offset) -> source: x = (cx - 64) * 4 + 128, y = (cy - 64) * 4 + 256.
    const float cx = anchors[i].x * 128 + 4, cy = anchors[i].y * 128 - 8;
    EXPECT_NEAR(d.xMin + d.width / 2, (cx - 64) * 4 + 128, 1e-3);
    EXPECT_NEAR(d.yMin + d.height / 2, (cy - 64) * 4 + 256, 1e-3);
    EXPECT_NEAR(d.width, 128.f, 1e-3);
    EXPECT_NEAR(d.height, 64.f, 1e-3);
    EXPECT_NEAR(d.keypoints[1].x - d.keypoints[0].x, 80.f, 1e-3);
}

TEST(DetectionTest, ScoreThresholdDropsWeakAnchors) {
    const auto anchors = ssdAnchors(kPalmDetector);
    std::vector<float> boxes(anchors.size() * kPalmDetector.numCoords, 0.f);
    std::vector<float> logits(anchors.size(), -0.01f);  // sigmoid just under 0.5
    std::vector<Detection> scratch, out;
    decodeDetections(kPalmDetector, anchors, boxes, logits, fullFrameRoi({192, 192}, 1.f), scratch, out);
    EXPECT_TRUE(out.empty());
}

Detection box(float x, float y, float w, float h, float score) {
    Detection d;
    d.xMin = x, d.yMin = y, d.width = w, d.height = h, d.score = score;
    d.keypoints[0] = {x, y};
    return d;
}

TEST(DetectionTest, WeightedNmsMergesOverlapsAndKeepsTheTopScore) {
    EXPECT_NEAR(intersectionOverUnion(box(0, 0, 10, 10, 1), box(5, 0, 10, 10, 1)), 50.f / 150.f, 1e-6);
    EXPECT_FLOAT_EQ(intersectionOverUnion(box(0, 0, 10, 10, 1), box(20, 0, 10, 10, 1)), 0.f);

    std::vector<Detection> in{box(0, 0, 10, 10, 0.6f), box(100, 100, 10, 10, 0.7f), box(2, 0, 10, 10, 0.9f)};
    std::vector<Detection> out;
    weightedNms(in, 0.3f, out);
    ASSERT_EQ(out.size(), 2u);
    EXPECT_FLOAT_EQ(out[0].score, 0.9f);  // sorted, top score kept
    EXPECT_NEAR(out[0].xMin, (2 * 0.9f + 0 * 0.6f) / 1.5f, 1e-5);
    EXPECT_NEAR(out[0].keypoints[0].x, out[0].xMin, 1e-5);
    EXPECT_FLOAT_EQ(out[1].score, 0.7f);
    EXPECT_FLOAT_EQ(out[1].xMin, 100.f);
}

TEST(RoiTest, RotationFromPointsMatchesMediaPipe) {
    EXPECT_NEAR(rotationFromPoints({0, 0}, {10, 0}, 0.f), 0.f, 1e-6);           // eyes level
    EXPECT_NEAR(rotationFromPoints({0, 0}, {10, 10}, 0.f), kPi / 4, 1e-6);      // tilted clockwise
    EXPECT_NEAR(rotationFromPoints({0, 10}, {0, 0}, kPi / 2), 0.f, 1e-6);       // pointing up
    EXPECT_NEAR(rotationFromPoints({0, 0}, {10, 0}, kPi / 2), kPi / 2, 1e-6);   // pointing right
    EXPECT_NEAR(normalizeRadians(3 * kPi), -kPi, 1e-5);
}

TEST(RoiTest, TransformShiftsAlongTheRotatedAxesThenSquaresAndScales) {
    const Roi r = transformRect({.centerX = 100, .centerY = 100, .width = 40, .height = 20},
                                {.scaleX = 2, .scaleY = 2, .shiftY = -0.5f});
    EXPECT_FLOAT_EQ(r.centerY, 90.f);  // shifted by half the height, before squaring
    EXPECT_FLOAT_EQ(r.width, 80.f);
    EXPECT_FLOAT_EQ(r.height, 80.f);
    const Roi q = transformRect({.centerX = 100, .centerY = 100, .width = 20, .height = 20, .rotation = kPi / 2},
                                {.shiftY = -0.5f});
    EXPECT_NEAR(q.centerX, 110.f, 1e-4);  // "up" in the ROI is +x in the image
    EXPECT_NEAR(q.centerY, 100.f, 1e-4);
}

TEST(RoiTest, RotatedBoundsRecoverARotatedSquare) {
    const float a = 0.5f;
    std::vector<Point2> pts;
    for (const auto [u, v] : {std::pair{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}}) {
        const float x = 30 * u, y = 10 * v;
        pts.push_back({200 + x * std::cos(a) - y * std::sin(a), 50 + x * std::sin(a) + y * std::cos(a)});
    }
    const Roi r = rotatedBounds(pts, a);
    EXPECT_NEAR(r.centerX, 200.f, 1e-3);
    EXPECT_NEAR(r.centerY, 50.f, 1e-3);
    EXPECT_NEAR(r.width, 60.f, 1e-3);
    EXPECT_NEAR(r.height, 20.f, 1e-3);
}

TEST(RoiTest, ModelRoisFromDetections) {
    Detection face = box(100, 100, 40, 50, 0.9f);
    face.keypoints[0] = {110, 115}, face.keypoints[1] = {130, 115};  // level eyes
    const Roi f = faceRoiFromDetection(face);
    EXPECT_NEAR(f.rotation, 0.f, 1e-6);
    EXPECT_FLOAT_EQ(f.width, 75.f);  // 1.5 x the long side
    EXPECT_FLOAT_EQ(f.centerX, 120.f);

    Detection pose = box(0, 0, 1, 1, 0.9f);
    pose.keypoints[0] = {100, 200}, pose.keypoints[1] = {100, 100};  // hip centre, scale point above
    const Roi p = poseRoiFromDetection(pose);
    EXPECT_NEAR(p.rotation, 0.f, 1e-6);
    EXPECT_FLOAT_EQ(p.width, 250.f);  // 2 x 100 x 1.25
    EXPECT_FLOAT_EQ(p.centerY, 200.f);

    Detection palm = box(75, 150, 50, 50, 0.9f);
    palm.keypoints[0] = {100, 200}, palm.keypoints[2] = {100, 150};  // upright hand
    const Roi h = handRoiFromPalm(palm);
    EXPECT_NEAR(h.rotation, 0.f, 1e-6);
    EXPECT_FLOAT_EQ(h.centerY, 150.f);  // moved half a box towards the fingers
    EXPECT_FLOAT_EQ(h.width, 130.f);    // 2.6 x 50
}

// ---------------------------------------------------------------- landmarks

// A face mesh whose key points are a known head orientation, on a square source.
Face orientedFace(float yaw, float pitch, float roll) {
    // R = Rz(roll) * Ry(yaw) * Rx(pitch), applied to head-space points.
    auto rotate = [&](float x, float y, float z) {
        const float cp = std::cos(pitch), sp = std::sin(pitch);
        float y1 = y * cp - z * sp, z1 = y * sp + z * cp;
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        float x2 = x * cy + z1 * sy, z2 = -x * sy + z1 * cy;
        const float cr = std::cos(roll), sr = std::sin(roll);
        return std::array{x2 * cr - y1 * sr, x2 * sr + y1 * cr, z2};
    };
    Face face;
    face.landmarks.resize(kFaceMeshPoints, Landmark{.x = 0.5f, .y = 0.5f, .confidence = 1});
    auto set = [&](std::size_t i, float x, float y) {
        const auto p = rotate(x, y, 0);
        face.landmarks[i] = {.x = 0.5f + p[0] / 1000, .y = 0.5f + p[1] / 1000, .z = p[2] / 1000, .confidence = 1};
    };
    set(33, -60, 0), set(263, 60, 0), set(10, 0, -90), set(152, 0, 90);
    return face;
}

TEST(LandmarksTest, HeadPoseRecoversKnownAngles) {
    for (const auto [yaw, pitch, roll] : {std::array{0.f, 0.f, 0.f}, {0.3f, 0.f, 0.f}, {0.f, -0.25f, 0.f},
                                          {0.f, 0.f, 0.4f}, {0.2f, 0.15f, -0.3f}}) {
        Face face = orientedFace(yaw, pitch, roll);
        estimateHeadPose(face, {1000, 1000});
        EXPECT_NEAR(face.yaw, yaw, 1e-4);
        EXPECT_NEAR(face.pitch, pitch, 1e-4);
        EXPECT_NEAR(face.roll, roll, 1e-4);
    }
    // Conventions (docs/api/tracking.md): positive roll tilts clockwise in the image,
    // so the subject's left eye (263, image-right) is lower.
    const Face tilted = orientedFace(0, 0, 0.3f);
    EXPECT_GT(tilted.landmarks[263].y, tilted.landmarks[33].y);
    // Positive yaw turns the nose towards image-left: the image-right eye comes closer.
    const Face turned = orientedFace(0.3f, 0, 0);
    EXPECT_LT(turned.landmarks[263].z, turned.landmarks[33].z);
}

TEST(LandmarksTest, FaceProjectsThroughTheRoi) {
    std::vector<float> mesh(kFaceMeshPoints * 3, 0.f);
    mesh[0] = 128, mesh[1] = 128, mesh[2] = 25.6f;  // centre of the 256 input
    mesh[3] = 256, mesh[4] = 0;                     // top-right corner
    const Roi roi{.centerX = 300, .centerY = 200, .width = 100, .height = 100, .rotation = kPi / 2};
    Face face;
    decodeFace(mesh, 0.8f, roi, {1000, 500}, face);
    ASSERT_EQ(face.landmarks.size(), kFaceMeshPoints);
    EXPECT_NEAR(face.landmarks[0].x, 0.3f, 1e-5);
    EXPECT_NEAR(face.landmarks[0].y, 0.4f, 1e-5);
    EXPECT_NEAR(face.landmarks[0].z, 25.6f / 256 * 100 / 1000, 1e-6);  // ROI pixels -> source widths
    EXPECT_FLOAT_EQ(face.landmarks[0].confidence, 0.8f);
    // Rotated 90 degrees clockwise: the input's top-right corner is the ROI's bottom-right.
    EXPECT_NEAR(face.landmarks[1].x, 0.35f, 1e-5);
    EXPECT_NEAR(face.landmarks[1].y, 0.5f, 1e-5);
}

TEST(LandmarksTest, FaceRoiFromLandmarksAlignsTheEyes) {
    const Face face = orientedFace(0, 0, 0.3f);
    const Roi  r = faceRoiFromLandmarks(face, {1000, 1000});
    EXPECT_NEAR(r.rotation, 0.3f, 1e-4);
    EXPECT_NEAR(r.centerX, 500.f, 1.f);
    EXPECT_NEAR(r.width, r.height, 1e-4);
}

TEST(LandmarksTest, BlendshapesMapToExpressions) {
    const auto names = blendshapeNames();
    ASSERT_EQ(names.size(), kBlendshapeCount);
    EXPECT_EQ(std::string_view(names[9]), "eyeBlinkLeft");
    EXPECT_EQ(std::string_view(names[25]), "jawOpen");
    EXPECT_EQ(std::string_view(names[51]), "noseSneerRight");
    std::vector<float> scores(kBlendshapeCount);
    for (std::size_t i = 0; i < scores.size(); ++i) scores[i] = static_cast<float>(i) / 100.f;
    Face face;
    applyBlendshapes(scores, face);
    EXPECT_FLOAT_EQ(*face.expressions[static_cast<std::size_t>(Expression::EyeBlinkLeft)], 0.09f);
    EXPECT_FLOAT_EQ(*face.expressions[static_cast<std::size_t>(Expression::JawOpen)], 0.25f);
    EXPECT_FLOAT_EQ(*face.expressions[static_cast<std::size_t>(Expression::MouthSmileRight)], 0.45f);
    EXPECT_FLOAT_EQ(*face.expressions[static_cast<std::size_t>(Expression::CheekPuff)], 0.06f);
    EXPECT_FALSE(face.expressions[static_cast<std::size_t>(Expression::TongueOut)].has_value());
}

TEST(LandmarksTest, BlendshapeInputPicksTheModelsLandmarksInPixels) {
    Face face;
    face.landmarks.resize(kFaceMeshPoints);
    for (std::size_t i = 0; i < kFaceMeshPoints; ++i) {
        face.landmarks[i] = {.x = static_cast<float>(i) / 1000.f, .y = 0.5f};
    }
    std::vector<float> in(kBlendshapeInputPoints * 2);
    blendshapeInput(face, {1000, 200}, in);
    EXPECT_NEAR(in[0], 0.f, 1e-4);     // landmark 0
    EXPECT_NEAR(in[2], 1.f, 1e-4);     // landmark 1
    EXPECT_NEAR(in[1], 100.f, 1e-4);   // y in pixels
    EXPECT_NEAR(in[2 * 145], 477.f, 1e-3);  // last: iris landmark 477
}

TEST(LandmarksTest, PoseDecodesVisibilityAndRefinesFromTheHeatmap) {
    std::vector<float> raw(kPoseModelPoints * 5, 0.f);
    raw[0] = 64, raw[1] = 192, raw[3] = 2.f;           // joint 0
    raw[33 * 5] = 128, raw[33 * 5 + 1] = 128;          // hip centre
    raw[34 * 5] = 128, raw[34 * 5 + 1] = 64;           // scale point above
    const Roi roi{.centerX = 128, .centerY = 128, .width = 256, .height = 256};
    BodyPose              pose;
    std::array<Point2, 2> align{};
    decodePose(raw, {}, roi, {256, 256}, pose, align);
    EXPECT_NEAR(pose.joints[0].x, 0.25f, 1e-6);
    EXPECT_NEAR(pose.joints[0].y, 0.75f, 1e-6);
    EXPECT_NEAR(pose.joints[0].confidence, 1.f / (1.f + std::exp(-2.f)), 1e-6);
    const Roi next = poseRoiFromLandmarks(align);
    EXPECT_NEAR(next.rotation, 0.f, 1e-6);
    EXPECT_NEAR(next.width, 2 * 64 * 1.25f, 1e-4);

    // A heatmap peak one cell right of joint 0 (cell 16, 48 -> 17, 48) pulls it there.
    std::vector<float> heat(64 * 64 * kPoseModelPoints, -20.f);
    heat[(48 * 64 + 17) * kPoseModelPoints + 0] = 20.f;
    decodePose(raw, heat, roi, {256, 256}, pose, align);
    EXPECT_NEAR(pose.joints[0].x, 17.f / 64.f, 1e-3);
    EXPECT_NEAR(pose.joints[0].y, 48.f / 64.f, 1e-3);
    // A weak heatmap (peak below 0.5) leaves the joint alone.
    std::ranges::fill(heat, -20.f);
    decodePose(raw, heat, roi, {256, 256}, pose, align);
    EXPECT_NEAR(pose.joints[0].x, 0.25f, 1e-6);
}

TEST(LandmarksTest, HandednessFollowsTheMirroring) {
    std::vector<float> raw(kHandLandmarkCount * 3, 112.f);
    const Roi roi{.centerX = 50, .centerY = 50, .width = 100, .height = 100};
    Hand hand;
    decodeHand(raw, 0.9f, 0.95f, /*mirrored*/ true, roi, {100, 100}, hand);
    EXPECT_EQ(hand.handedness, Handedness::Right);
    decodeHand(raw, 0.9f, 0.95f, /*mirrored*/ false, roi, {100, 100}, hand);
    EXPECT_EQ(hand.handedness, Handedness::Left);  // the camera image is not a mirror
    decodeHand(raw, 0.9f, 0.05f, false, roi, {100, 100}, hand);
    EXPECT_EQ(hand.handedness, Handedness::Right);
    EXPECT_FLOAT_EQ(hand.landmarks[5].confidence, 0.9f);
    EXPECT_NEAR(hand.landmarks[5].x, 0.5f, 1e-6);
}

TEST(LandmarksTest, HandRoiFromLandmarksPointsUpTheFingers) {
    Hand hand;
    // Upright hand: wrist at the bottom, finger bases above.
    for (auto& l : hand.landmarks) l = {.x = 0.5f, .y = 0.5f};
    hand.landmarks[0] = {.x = 0.5f, .y = 0.8f};
    for (const int i : {1, 2, 3}) hand.landmarks[static_cast<std::size_t>(i)] = {.x = 0.4f, .y = 0.7f};
    for (const int i : {5, 9, 13, 17}) hand.landmarks[static_cast<std::size_t>(i)] = {.x = 0.5f, .y = 0.6f};
    hand.landmarks[5].x = 0.45f, hand.landmarks[13].x = 0.55f;
    const Roi r = handRoiFromLandmarks(hand, {1000, 1000});
    EXPECT_NEAR(r.rotation, 0.f, 1e-5);
    EXPECT_LT(r.centerY, 700.f);  // shifted towards the fingers
    EXPECT_NEAR(r.width, r.height, 1e-3);
}

}  // namespace
}  // namespace danji::tracking::detail
