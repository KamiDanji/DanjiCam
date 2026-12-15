// Tracking preprocessing maths: ROI -> source UV and back, tensor texture layout.
#include "preprocess.h"

#include <gtest/gtest.h>

#include <numbers>

namespace danji::tracking::detail {
namespace {

std::array<float, 2> apply(const UvAffine& m, float x, float y) {
    return {m[0][0] * x + m[0][1] * y + m[0][2], m[1][0] * x + m[1][1] * y + m[1][2]};
}

TEST(PreprocessMathTest, FullFrameRoiLetterboxesWithoutCropping) {
    const Roi wide = fullFrameRoi({1920, 1080}, 1.f);  // square model on a 16:9 frame
    EXPECT_FLOAT_EQ(wide.centerX, 960.f);
    EXPECT_FLOAT_EQ(wide.centerY, 540.f);
    EXPECT_FLOAT_EQ(wide.width, 1920.f);
    EXPECT_FLOAT_EQ(wide.height, 1920.f);  // bars top and bottom
    const Roi tall = fullFrameRoi({1080, 1920}, 1.f);
    EXPECT_FLOAT_EQ(tall.width, 1920.f);
    EXPECT_FLOAT_EQ(tall.height, 1920.f);
    const Roi same = fullFrameRoi({256, 256}, 1.f);
    EXPECT_FLOAT_EQ(same.width, 256.f);
    EXPECT_FLOAT_EQ(same.height, 256.f);
}

TEST(PreprocessMathTest, UnrotatedRoiMapsCornersToTheCrop) {
    const Size2D source{1000, 500}, tensor{100, 50};
    const Roi roi{.centerX = 600, .centerY = 250, .width = 200, .height = 100};
    const UvAffine m = roiToUv(roi, tensor, source);
    const auto tl = apply(m, 0, 0);
    EXPECT_NEAR(tl[0], 500.f / 1000, 1e-6);
    EXPECT_NEAR(tl[1], 200.f / 500, 1e-6);
    const auto br = apply(m, 100, 50);
    EXPECT_NEAR(br[0], 700.f / 1000, 1e-6);
    EXPECT_NEAR(br[1], 300.f / 500, 1e-6);
}

TEST(PreprocessMathTest, RotationTurnsAboutTheCentre) {
    const Size2D source{400, 400}, tensor{10, 10};
    const Roi roi{.centerX = 200, .centerY = 200, .width = 100, .height = 100,
                  .rotation = std::numbers::pi_v<float> / 2};  // 90 deg clockwise (y down)
    const UvAffine m = roiToUv(roi, tensor, source);
    const auto centre = apply(m, 5, 5);
    EXPECT_NEAR(centre[0], 0.5f, 1e-6);
    EXPECT_NEAR(centre[1], 0.5f, 1e-6);
    // The tensor's right edge midpoint lies below the centre in the source.
    const auto right = apply(m, 10, 5);
    EXPECT_NEAR(right[0] * 400, 200.f, 1e-3);
    EXPECT_NEAR(right[1] * 400, 250.f, 1e-3);
}

TEST(PreprocessMathTest, TensorToSourceInvertsTheSampling) {
    const Size2D source{1920, 1080}, tensor{224, 224};
    const Roi roi{.centerX = 800, .centerY = 400, .width = 300, .height = 300, .rotation = 0.4f};
    const UvAffine m = roiToUv(roi, tensor, source);
    for (const auto& [x, y] : {std::pair{0.f, 0.f}, {224.f, 0.f}, {37.f, 150.f}, {112.f, 112.f}}) {
        const auto uv = apply(m, x, y);
        const auto px = tensorToSource(roi, tensor, x, y);
        EXPECT_NEAR(uv[0] * 1920, px[0], 1e-2);
        EXPECT_NEAR(uv[1] * 1080, px[1], 1e-2);
    }
}

TEST(PreprocessMathTest, TensorTextureRowsHold64FloatsEach) {
    EXPECT_EQ(tensorTextureRows(224 * 224 * 3), 224u * 224 * 3 / 64);
    EXPECT_EQ(tensorTextureRows(128 * 128 * 3), 768u);
    EXPECT_EQ(tensorTextureRows(1), 1u);
    EXPECT_EQ(tensorTextureRows(65), 2u);
    EXPECT_EQ(kTensorRowFloats * sizeof(float), 256u);  // D3D12 copy pitch alignment
}

}  // namespace
}  // namespace danji::tracking::detail
