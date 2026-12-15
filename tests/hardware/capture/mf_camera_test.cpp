// MfCameraSource against a real camera. Label "hardware": skipped when no camera is connected.
#include <danji/capture/camera_source.h>

#include <gtest/gtest.h>

#include <windows.h>

#include <objbase.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

namespace danji::capture {
namespace {

using namespace std::chrono_literals;

class MfCameraTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
        auto cameras = enumerateCameras();
        ASSERT_TRUE(cameras.has_value()) << cameras.error().message;
        if (cameras->empty()) GTEST_SKIP() << "no camera connected";
        info_ = cameras->front();
        for (const auto& c : *cameras) {
            if (c.isLogitech()) info_ = c;  // prefer the Brio
        }
    }
    void TearDown() override { ::CoUninitialize(); }
    CameraDeviceInfo info_;
};

TEST_F(MfCameraTest, NeverListsOurOwnVirtualCamera) {
    auto cameras = enumerateCameras();
    ASSERT_TRUE(cameras.has_value());
    for (const auto& c : *cameras) EXPECT_FALSE(c.friendlyName.starts_with(L"Danji Cam"));
}

TEST_F(MfCameraTest, StreamsNv12FramesWithEngineClockTimestamps) {
    auto opened = openCamera(info_);
    ASSERT_TRUE(opened.has_value()) << opened.error().message;
    auto& camera = **opened;
    const auto modes = camera.supportedModes();
    ASSERT_FALSE(modes.empty());

    // 1080p30 is offered by almost every camera and is light on light-limited exposure.
    CameraMode mode = modes.back();
    for (const auto& m : modes) {
        if (m.size == Size2D{1920, 1080} && std::abs(m.rate.fps() - 30.0) < 0.1) mode = m;
    }

    std::mutex mutex;
    std::vector<CameraFramePtr> held;
    std::vector<double> latencyMs;
    std::atomic<int> frames{0};
    auto onFrame = [&](CameraFramePtr f) {
        const auto arrival = Clock::now();
        std::lock_guard lock(mutex);
        latencyMs.push_back(std::chrono::duration<double, std::milli>(arrival - f->captureTime).count());
        if (held.size() < 2) held.push_back(std::move(f));
        ++frames;
    };
    ASSERT_TRUE(camera.start(mode, onFrame, [](CameraStatus, const Error*) {}).has_value());
    const auto deadline = Clock::now() + 5s;
    while (frames.load() < 30 && Clock::now() < deadline && camera.status() != CameraStatus::Busy) {
        std::this_thread::sleep_for(10ms);
    }
    if (camera.status() == CameraStatus::Busy) {
        camera.stop();
        GTEST_SKIP() << "camera would not start streaming (busy in another app, or stuck: replug it)";
    }
    EXPECT_EQ(camera.status(), CameraStatus::Running);
    camera.stop();
    const int afterStop = frames.load();
    std::this_thread::sleep_for(200ms);
    EXPECT_EQ(frames.load(), afterStop) << "callback ran after stop()";

    std::lock_guard lock(mutex);
    ASSERT_GE(frames.load(), 30) << "fewer than 30 frames in 5 s";
    const auto& f = *held[0];
    EXPECT_EQ(f.size, mode.size);
    EXPECT_GE(f.pitch, mode.size.width);
    EXPECT_EQ(f.uv, f.y + static_cast<std::size_t>(f.pitch) * f.size.height);
    EXPECT_LT(held[0]->id, held[1]->id);
    // Capture time is in the engine clock: before arrival, and not absurdly old.
    for (double ms : latencyMs) {
        EXPECT_GE(ms, 0.0);
        EXPECT_LT(ms, 250.0);
    }
}

TEST_F(MfCameraTest, ControlsReadAndPreferFrameRateRestoresExposure) {
    auto opened = openCamera(info_);
    ASSERT_TRUE(opened.has_value()) << opened.error().message;
    auto& camera = **opened;
    const auto range = camera.controlRange(CameraControl::Exposure);
    if (!range) GTEST_SKIP() << "camera has no exposure control";
    const auto autoBefore = camera.control(CameraControl::ExposureAuto);
    const auto valueBefore = camera.control(CameraControl::Exposure);
    ASSERT_TRUE(autoBefore.has_value() && valueBefore.has_value());

    const auto modes = camera.supportedModes();
    ASSERT_TRUE(camera.start(modes.front(), [](CameraFramePtr) {}, [](CameraStatus, const Error*) {}).has_value());
    std::this_thread::sleep_for(500ms);
    if (camera.status() == CameraStatus::Busy) {
        camera.stop();
        GTEST_SKIP() << "camera would not start streaming (busy in another app, or stuck: replug it)";
    }
    ASSERT_TRUE(camera.setControl(CameraControl::PreferFrameRate, 1).has_value());
    EXPECT_EQ(*camera.control(CameraControl::PreferFrameRate), 1);
    EXPECT_EQ(*camera.control(CameraControl::ExposureAuto), 0);
    ASSERT_TRUE(camera.setControl(CameraControl::PreferFrameRate, 0).has_value());
    camera.stop();
    EXPECT_EQ(*camera.control(CameraControl::ExposureAuto), *autoBefore);
    if (*autoBefore == 0) EXPECT_EQ(*camera.control(CameraControl::Exposure), *valueBefore);
}

}  // namespace
}  // namespace danji::capture
