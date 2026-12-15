// Pure capture logic: mode collapsing and selection, exposure, USB IDs, clocks, rate meter.
#include "capture_logic.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <mfidl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

namespace danji::capture::detail {
namespace {

using enum CameraEncoding;

TEST(CaptureLogicTest, CollapsesTypesIntoDistinctModesWithBestEncoding) {
    const NativeType types[] = {
        {{1920, 1080}, {30, 1}, MJPEG}, {{1920, 1080}, {30, 1}, NV12}, {{1920, 1080}, {30, 1}, YUY2},
        {{3840, 2160}, {30, 1}, MJPEG}, {{1920, 1080}, {60, 1}, MJPEG}, {{640, 480}, {30, 1}, Other},
        {{0, 0}, {30, 1}, NV12},
    };
    const auto modes = collapseModes(types);
    ASSERT_EQ(modes.size(), 3U);
    EXPECT_EQ(modes[0], (CameraMode{{3840, 2160}, {30, 1}, MJPEG}));  // largest first
    EXPECT_EQ(modes[1], (CameraMode{{1920, 1080}, {60, 1}, MJPEG}));  // then faster
    EXPECT_EQ(modes[2], (CameraMode{{1920, 1080}, {30, 1}, NV12}));   // NV12 wins over YUY2 and MJPEG
}

TEST(CaptureLogicTest, TreatsNtscStyleRatesAsTheSameMode) {
    const NativeType types[] = {{{1280, 720}, {30000, 1001}, MJPEG}, {{1280, 720}, {30, 1}, NV12}};
    EXPECT_EQ(collapseModes(types).size(), 1U);  // 29.97 and 30 are within 0.5%
}

TEST(CaptureLogicTest, PicksTheBestNativeTypeForAMode) {
    const NativeType types[] = {
        {{3840, 2160}, {30, 1}, MJPEG}, {{3840, 2160}, {30, 1}, NV12}, {{3840, 2160}, {24, 1}, NV12}};
    EXPECT_EQ(pickNativeType(types, {{3840, 2160}, {30, 1}, MJPEG}), 1U);  // requested encoding is ignored
    EXPECT_EQ(pickNativeType(types, {{3840, 2160}, {24, 1}, Other}), 2U);
    EXPECT_FALSE(pickNativeType(types, {{1920, 1080}, {30, 1}, NV12}).has_value());
}

TEST(CaptureLogicTest, FrameRateExposureFitsOnePeriod) {
    EXPECT_EQ(frameRateExposure({60, 1}), -6);  // 15.6 ms <= 16.7 ms
    EXPECT_EQ(frameRateExposure({30, 1}), -5);  // 31.3 ms <= 33.3 ms
    EXPECT_EQ(frameRateExposure({90, 1}), -7);  // 7.8 ms <= 11.1 ms
    EXPECT_EQ(frameRateExposure({0, 1}), 0);
}

TEST(CaptureLogicTest, ParsesUsbIdsFromSymbolicLinks) {
    const auto brio = parseUsbIds(L"\\\\?\\USB#VID_046D&PID_085E&MI_00#7&2a1b&0&0000#{e5323777-f976-4f5b-9b55-b94699c46e44}\\global");
    EXPECT_EQ(brio.vendor, 0x046D);
    EXPECT_EQ(brio.product, 0x085E);
    const auto virtualCam = parseUsbIds(L"\\\\?\\SWD#VCAMDEVAPI#{abc}");
    EXPECT_EQ(virtualCam.vendor, 0);
    EXPECT_EQ(virtualCam.product, 0);
}

TEST(CaptureLogicTest, MediaFoundationTimeIsTheEngineClock) {
    // fromMfTime assumes MF system time and steady_clock share the QPC epoch.
    const auto before = Clock::now();
    const auto mf = fromMfTime(::MFGetSystemTime());
    const auto after = Clock::now();
    EXPECT_GE(mf, before - std::chrono::microseconds{1});
    EXPECT_LE(mf, after + std::chrono::microseconds{1});
}

TEST(CaptureLogicTest, FrameRateMeterMeasuresTheLastSecond) {
    FrameRateMeter meter;
    EXPECT_EQ(meter.fps(), 0.f);
    Timestamp t{};
    for (int i = 0; i < 120; ++i) {  // 2 s at 60 fps
        t += std::chrono::microseconds{16'667};
        meter.record(t);
    }
    EXPECT_NEAR(meter.fps(), 60.f, 1.f);
    for (int i = 0; i < 60; ++i) {  // then 2 s at 30 fps
        t += std::chrono::microseconds{33'333};
        meter.record(t);
    }
    EXPECT_NEAR(meter.fps(), 30.f, 1.f);
    meter.reset();
    EXPECT_EQ(meter.fps(), 0.f);
}

TEST(MeanLuma, AveragesASparseGrid) {
    const Size2D size{64, 36};
    std::vector<std::byte> y(64 * 36, std::byte{40});
    EXPECT_FLOAT_EQ(meanLuma(y.data(), 64, size), 40.f);
    // Pitch wider than the image: padding is never read.
    std::vector<std::byte> padded(80 * 36, std::byte{255});
    for (std::size_t r = 0; r < 36; ++r) std::fill_n(padded.begin() + r * 80, 64, std::byte{100});
    EXPECT_FLOAT_EQ(meanLuma(padded.data(), 80, size), 100.f);
}

constexpr ExposureLimits kLimits{.exposureMin = -11, .exposureMax = -6, .gainMin = 0, .gainMax = 255};

TEST(AutoExposure, DarkRaisesGainAtTheFrameRateCap) {
    const auto next = autoExposureStep({.exposure = -6, .gain = 0}, kLimits, 5.f);
    ASSERT_TRUE(next.has_value());
    EXPECT_EQ(next->exposure, -6);  // never past the cap
    EXPECT_GT(next->gain, 0);
}

TEST(AutoExposure, DarkLengthensExposureUpToTheCapFirst) {
    const auto next = autoExposureStep({.exposure = -8, .gain = 0}, kLimits, 30.f);
    ASSERT_TRUE(next.has_value());
    EXPECT_EQ(next->exposure, -7);
    EXPECT_EQ(next->gain, 0);
}

TEST(AutoExposure, BrightLowersGainThenExposure) {
    auto next = autoExposureStep({.exposure = -6, .gain = 100}, kLimits, 250.f);
    ASSERT_TRUE(next.has_value());
    EXPECT_LT(next->gain, 100);
    EXPECT_EQ(next->exposure, -6);
    next = autoExposureStep({.exposure = -6, .gain = 0}, kLimits, 250.f);
    ASSERT_TRUE(next.has_value());
    EXPECT_EQ(next->exposure, -7);
}

TEST(AutoExposure, HoldsInsideTheDeadBandAndAtTheLimits) {
    EXPECT_FALSE(autoExposureStep({.exposure = -6, .gain = 50}, kLimits, kTargetLuma).has_value());
    EXPECT_FALSE(autoExposureStep({.exposure = -6, .gain = 255}, kLimits, 5.f).has_value());
    EXPECT_FALSE(autoExposureStep({.exposure = -11, .gain = 0}, kLimits, 250.f).has_value());
}

TEST(AutoExposure, ConvergesOnASimulatedScene) {
    // Luma proportional to exposure time x (1 + gain / 32), clipped.
    const auto luma = [](ExposureSetting s) {
        return std::min(255.0, 3.0 * std::exp2(static_cast<double>(s.exposure + 6)) * (1.0 + s.gain / 32.0) * 4.0);
    };
    ExposureSetting s{.exposure = -6, .gain = 0};
    int steps = 0;
    while (auto next = autoExposureStep(s, kLimits, static_cast<float>(luma(s)))) {
        s = *next;
        ASSERT_LT(++steps, 40);
    }
    EXPECT_NEAR(luma(s), kTargetLuma, kTargetLuma * 0.2);
    EXPECT_EQ(s.exposure, -6);
}

}  // namespace
}  // namespace danji::capture::detail
