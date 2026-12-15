// One-Euro landmark smoothing: still points stay put, jitter shrinks, fast motion keeps up.
#include "smoothing.h"

#include <gtest/gtest.h>

#include <cmath>
#include <random>
#include <vector>

namespace danji::tracking::detail {
namespace {

constexpr float kDt = 1.f / 30.f;

TEST(OneEuroTest, FirstValuePassesAndAConstantStaysConstant) {
    OneEuroFilter f;
    EXPECT_FLOAT_EQ(f.apply(0.3f, kDt, 10.f, {}), 0.3f);
    for (int i = 0; i < 30; ++i) EXPECT_FLOAT_EQ(f.apply(0.3f, kDt, 10.f, {}), 0.3f);
    f.reset();
    EXPECT_FLOAT_EQ(f.apply(0.9f, kDt, 10.f, {}), 0.9f);
}

// Landmark jitter of 0.2% of the object's size (object 0.1 of the frame wide).
double jitterRatio(float beta) {
    std::mt19937                    rng(7);
    std::normal_distribution<float> noise(0.f, 0.0002f);
    OneEuroFilter                   f;
    double                          rawVar = 0, outVar = 0;
    (void)f.apply(0.5f, kDt, 10.f, {.beta = beta});  // start at rest: measure jitter, not the start-up
    for (int i = 0; i < 300; ++i) {
        const float x = 0.5f + noise(rng);
        const float y = f.apply(x, kDt, 10.f, {.beta = beta});
        if (i >= 30) {
            rawVar += (x - 0.5) * (x - 0.5);
            outVar += (y - 0.5) * (y - 0.5);
        }
    }
    return outVar / rawVar;
}

TEST(OneEuroTest, JitterIsReduced) {
    EXPECT_LT(jitterRatio(80.f), 0.5);   // MediaPipe's tuning
    EXPECT_LT(jitterRatio(0.f), 0.05);   // plain low-pass at the minimum cutoff
}

TEST(OneEuroTest, HigherBetaLagsLessOnFastMotion) {
    auto lagAfterSweep = [](float beta) {
        OneEuroFilter f;
        float         y = 0;
        for (int i = 0; i <= 15; ++i) y = f.apply(0.02f * static_cast<float>(i), kDt, 10.f, {.beta = beta});
        return 0.3f - y;
    };
    EXPECT_LT(lagAfterSweep(80.f), lagAfterSweep(0.f) * 0.5f);
    EXPECT_GT(lagAfterSweep(0.f), 0.f);
}

TEST(LandmarkSmootherTest, SmoothsEveryCoordinateAndResets) {
    LandmarkSmoother          s;
    std::vector<Landmark>     pts(3, Landmark{.x = 0.4f, .y = 0.4f, .z = 0.f, .confidence = 1});
    pts[1] = {.x = 0.6f, .y = 0.6f, .z = 0.1f, .confidence = 1};
    s.apply(pts, kDt);
    std::vector<Landmark> moved = pts;
    for (auto& p : moved) p.x += 0.001f, p.y -= 0.001f, p.z += 0.001f;  // small jitter
    s.apply(moved, kDt);
    EXPECT_LT(moved[0].x, 0.4f + 0.001f);
    EXPECT_GT(moved[0].x, 0.4f);
    EXPECT_GT(moved[2].y, 0.4f - 0.001f);
    EXPECT_FLOAT_EQ(moved[0].confidence, 1.f);
    s.reset();
    std::vector<Landmark> fresh(3, Landmark{.x = 0.9f, .y = 0.9f});
    s.apply(fresh, kDt);
    EXPECT_FLOAT_EQ(fresh[0].x, 0.9f);  // no memory after reset
}

}  // namespace
}  // namespace danji::tracking::detail
