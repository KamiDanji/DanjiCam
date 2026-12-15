// Pure capture logic: mode collapsing and selection, exposure, USB IDs, clocks, rate meter.
#include "capture_logic.h"

#include <gtest/gtest.h>

#include <windows.h>

#include <mfidl.h>

#include <chrono>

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

}  // namespace
}  // namespace danji::capture::detail
