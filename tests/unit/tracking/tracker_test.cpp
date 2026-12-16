// The tracking cascade's scheduling: detectors only while a part is lost, crops
// from the previous frame's landmarks, at most two hands, disabled parts dropped.
#include "tracker.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

namespace danji::tracking::detail {
namespace {

constexpr Size2D kSource{1920, 1080};

std::vector<Stage> stages(const std::vector<Crop>& plan) {
    std::vector<Stage> s;
    for (const Crop& c : plan) s.push_back(c.stage);
    return s;
}

bool has(const std::vector<Crop>& plan, Stage stage) {
    return std::ranges::any_of(plan, [&](const Crop& c) { return c.stage == stage; });
}

// A detection whose box and keypoints make a sensible upright crop.
Detection detection(float cx, float cy, float size) {
    Detection d;
    d.score = 0.9f;
    d.xMin = cx - size / 2, d.yMin = cy - size / 2, d.width = size, d.height = size;
    for (std::size_t i = 0; i < d.keypoints.size(); ++i) {
        d.keypoints[i] = {cx + (i % 2 ? size / 4 : -size / 4), cy + (i < 2 ? -size / 4 : size / 4)};
    }
    return d;
}

Hand handAt(float cx, float cy, float size) {
    Hand h;
    for (std::size_t i = 0; i < h.landmarks.size(); ++i) {
        const float a = static_cast<float>(i) * 0.3f;
        h.landmarks[i] = {(cx + size * 0.4f * std::cos(a)) / kSource.width,
                          (cy + size * 0.4f * std::sin(a)) / kSource.height, 0.f, 1.f};
    }
    return h;
}

TEST(Tracker, StartsWithEveryDetectorAndTheSegmenter) {
    Tracker            t;
    std::vector<Crop>  plan;
    t.plan({}, plan);
    EXPECT_EQ(stages(plan), (std::vector{Stage::FaceDetector, Stage::PoseDetector, Stage::PalmDetector,
                                         Stage::Segmenter}));
    EXPECT_TRUE(std::ranges::none_of(plan, [](const Crop& c) { return c.roi.has_value(); }));  // whole frame
}

TEST(Tracker, ADetectionBecomesALandmarkCropAndIsTrackedFromLandmarks) {
    Tracker           t;
    std::vector<Crop> plan;
    t.plan({}, plan);
    const Detection face = detection(960, 400, 200);
    t.faceDetected(std::span(&face, 1));
    t.plan({}, plan);
    ASSERT_TRUE(has(plan, Stage::FaceLandmarks));
    EXPECT_FALSE(has(plan, Stage::FaceDetector));
    EXPECT_EQ(plan[0].roi->centerX, faceRoiFromDetection(face).centerX);

    // Present: the next crop comes from the mesh, and no detector runs.
    Face mesh;
    mesh.landmarks.resize(478, Landmark{0.5f, 0.37f, 0.f, 1.f});
    mesh.landmarks[33] = {0.47f, 0.35f, 0.f, 1.f};
    mesh.landmarks[263] = {0.53f, 0.35f, 0.f, 1.f};
    mesh.landmarks[10] = {0.5f, 0.30f, 0.f, 1.f};
    mesh.landmarks[152] = {0.5f, 0.45f, 0.f, 1.f};
    t.faceObserved(mesh, 0.9f, kSource);
    t.plan({}, plan);
    EXPECT_TRUE(has(plan, Stage::FaceLandmarks));
    EXPECT_FALSE(has(plan, Stage::FaceDetector));

    // Lost (presence below 0.5): back to the detector.
    t.faceObserved(mesh, 0.2f, kSource);
    t.plan({}, plan);
    EXPECT_TRUE(has(plan, Stage::FaceDetector));
    EXPECT_FALSE(has(plan, Stage::FaceLandmarks));
}

TEST(Tracker, PoseFollowsTheSameCycle) {
    Tracker           t;
    std::vector<Crop> plan;
    t.plan({}, plan);
    const Detection body = detection(960, 540, 400);
    t.poseDetected(std::span(&body, 1));
    t.plan({}, plan);
    EXPECT_TRUE(has(plan, Stage::PoseLandmarks));
    t.poseObserved({Point2{960, 700}, Point2{960, 300}}, 0.9f);
    t.plan({}, plan);
    EXPECT_TRUE(has(plan, Stage::PoseLandmarks));
    t.poseObserved({Point2{960, 700}, Point2{960, 300}}, 0.1f);
    t.plan({}, plan);
    EXPECT_TRUE(has(plan, Stage::PoseDetector));
}

TEST(Tracker, ThePoseCropIsSmoothedButFollowsRealMotion) {
    Tracker           t;
    std::vector<Crop> plan;
    t.plan({}, plan);
    const Detection body = detection(960, 540, 400);
    t.poseDetected(std::span(&body, 1));
    t.plan({}, plan);
    // Alignment points jittering by +-4 px around a still body: the crop moves far less.
    float minX = 1e9f, maxX = -1e9f;
    for (int i = 0; i < 60; ++i) {
        const float j = (i % 2 ? 4.f : -4.f);
        t.poseObserved({Point2{960 + j, 700}, Point2{960 + j, 300}}, 0.9f, 1.f / 30);
        if (i > 10) minX = std::min(minX, t.poseRoi()->centerX), maxX = std::max(maxX, t.poseRoi()->centerX);
    }
    EXPECT_LT(maxX - minX, 2.f);
    // A real move of 200 px is followed within a few frames.
    for (int i = 0; i < 10; ++i) t.poseObserved({Point2{1160, 700}, Point2{1160, 300}}, 0.9f, 1.f / 30);
    EXPECT_NEAR(t.poseRoi()->centerX, 1160.f, 10.f);
}

TEST(Tracker, TracksTwoHandsAndLooksForTheSecondLessOften) {
    Tracker           t({.palmInterval = 3});
    std::vector<Crop> plan;
    t.plan({}, plan);
    const Detection left = detection(500, 600, 120);
    t.palmsDetected(std::span(&left, 1));
    // One hand: its crop every run, the palm detector every third run.
    int palmRuns = 0;
    for (int i = 0; i < 6; ++i) {
        t.plan({}, plan);
        EXPECT_TRUE(has(plan, Stage::HandLandmarks0));
        EXPECT_FALSE(has(plan, Stage::HandLandmarks1));
        palmRuns += has(plan, Stage::PalmDetector);
        t.handObserved(0, handAt(500, 600, 200), 0.9f, kSource);
    }
    EXPECT_EQ(palmRuns, 2);

    // A palm on the tracked hand is the same hand; one elsewhere is the second.
    const std::array palms{detection(500, 600, 120), detection(1400, 600, 120)};
    t.palmsDetected(palms);
    t.plan({}, plan);
    EXPECT_TRUE(has(plan, Stage::HandLandmarks0));
    EXPECT_TRUE(has(plan, Stage::HandLandmarks1));
    EXPECT_FALSE(has(plan, Stage::PalmDetector));  // two hands: no detector
}

TEST(Tracker, TwoCropsOnTheSameHandCollapse) {
    Tracker           t;
    std::vector<Crop> plan;
    t.plan({}, plan);
    const std::array palms{detection(500, 600, 120), detection(1400, 600, 120)};
    t.palmsDetected(palms);
    t.handObserved(0, handAt(800, 600, 200), 0.9f, kSource);
    t.handObserved(1, handAt(805, 600, 200), 0.9f, kSource);
    t.plan({}, plan);
    EXPECT_TRUE(has(plan, Stage::HandLandmarks0));
    EXPECT_FALSE(has(plan, Stage::HandLandmarks1));
}

TEST(Tracker, DisabledPartsAreDroppedAndAFailedStageIsLost) {
    Tracker           t;
    std::vector<Crop> plan;
    t.plan({}, plan);
    const Detection face = detection(960, 400, 200);
    t.faceDetected(std::span(&face, 1));
    t.plan({.faceEnabled = false, .segmentationEnabled = false}, plan);
    EXPECT_EQ(stages(plan), (std::vector{Stage::PoseDetector, Stage::PalmDetector}));
    t.plan({}, plan);
    EXPECT_TRUE(has(plan, Stage::FaceDetector));  // the track was dropped

    t.faceDetected(std::span(&face, 1));
    t.lost(Stage::FaceLandmarks);
    t.plan({}, plan);
    EXPECT_TRUE(has(plan, Stage::FaceDetector));
}

TEST(Tracker, WholeFrameCrops) {
    const Roi det = wholeFrameCrop(Stage::PoseDetector, kSource);
    EXPECT_FLOAT_EQ(det.width, det.height);  // letterboxed square
    EXPECT_FLOAT_EQ(det.width, 1920.f);
    const Roi seg = wholeFrameCrop(Stage::Segmenter, kSource);
    EXPECT_FLOAT_EQ(seg.width, 1920.f);  // stretched
    EXPECT_FLOAT_EQ(seg.height, 1080.f);
    EXPECT_NEAR(roiOverlap(det, det), 1.f, 1e-6f);
    EXPECT_FLOAT_EQ(roiOverlap(Roi{100, 100, 50, 50}, Roi{500, 500, 50, 50}), 0.f);
}

}  // namespace
}  // namespace danji::tracking::detail
