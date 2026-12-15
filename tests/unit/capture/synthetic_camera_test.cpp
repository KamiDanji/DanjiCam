// SyntheticCameraSource: the ICameraSource contract without hardware.
#include <danji/capture/camera_source.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

namespace danji::capture {
namespace {

using namespace std::chrono_literals;

const std::vector<CameraMode> kModes = {{{640, 360}, {60, 1}, CameraEncoding::NV12},
                                        {{320, 180}, {30, 1}, CameraEncoding::NV12}};

struct Collector {
    std::mutex                  mutex;
    std::vector<CameraFramePtr> frames;
    std::vector<CameraStatus>   statuses;
    std::atomic<int>            calls{0};
    FrameCallback onFrame() {
        return [this](CameraFramePtr f) {
            ++calls;
            std::lock_guard lock(mutex);
            if (frames.size() < 4) frames.push_back(std::move(f));  // hold only a few, like the pipeline
        };
    }
    StatusCallback onStatus() {
        return [this](CameraStatus s, const Error*) {
            std::lock_guard lock(mutex);
            statuses.push_back(s);
        };
    }
};

TEST(SyntheticCameraTest, DeliversFramesInTheRequestedMode) {
    auto camera = makeSyntheticCamera(kModes);
    Collector c;
    ASSERT_TRUE(camera->start(kModes[0], c.onFrame(), c.onStatus()).has_value());
    std::this_thread::sleep_for(300ms);
    EXPECT_EQ(camera->status(), CameraStatus::Running);
    EXPECT_EQ(camera->currentMode(), kModes[0]);
    camera->stop();

    std::lock_guard lock(c.mutex);
    ASSERT_GE(c.frames.size(), 2U);
    const auto& f = *c.frames[0];
    EXPECT_EQ(f.size, (Size2D{640, 360}));
    EXPECT_EQ(f.pitch, 640U);
    EXPECT_EQ(f.uv, f.y + 640 * 360);
    EXPECT_LT(f.id, c.frames[1]->id);
    EXPECT_LT(f.captureTime, c.frames[1]->captureTime);
    ASSERT_GE(c.statuses.size(), 2U);
    EXPECT_EQ(c.statuses[0], CameraStatus::Starting);
    EXPECT_EQ(c.statuses[1], CameraStatus::Running);
}

TEST(SyntheticCameraTest, NoCallbacksAfterStop) {
    auto camera = makeSyntheticCamera(kModes);
    Collector c;
    ASSERT_TRUE(camera->start(kModes[0], c.onFrame(), c.onStatus()).has_value());
    std::this_thread::sleep_for(100ms);
    camera->stop();
    const int calls = c.calls.load();
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(c.calls.load(), calls);
    EXPECT_EQ(camera->status(), CameraStatus::Stopped);
    camera->stop();  // idempotent
}

TEST(SyntheticCameraTest, SwitchModeKeepsTheCallbacks) {
    auto camera = makeSyntheticCamera(kModes);
    Collector c;
    ASSERT_TRUE(camera->start(kModes[0], c.onFrame(), c.onStatus()).has_value());
    std::this_thread::sleep_for(100ms);
    ASSERT_TRUE(camera->switchMode(kModes[1]).has_value());
    const int before = c.calls.load();
    std::this_thread::sleep_for(200ms);
    EXPECT_GT(c.calls.load(), before);
    EXPECT_EQ(camera->currentMode(), kModes[1]);
    camera->stop();
}

TEST(SyntheticCameraTest, RejectsUnknownModesAndDoubleStart) {
    auto camera = makeSyntheticCamera(kModes);
    Collector c;
    EXPECT_FALSE(camera->start({{1, 1}, {1, 1}, CameraEncoding::NV12}, c.onFrame(), c.onStatus()).has_value());
    ASSERT_TRUE(camera->start(kModes[1], c.onFrame(), c.onStatus()).has_value());
    EXPECT_FALSE(camera->start(kModes[1], c.onFrame(), c.onStatus()).has_value());
    camera->stop();
}

TEST(SyntheticCameraTest, ReportsTheDeliveredFrameRate) {
    auto camera = makeSyntheticCamera(kModes);
    Collector c;
    ASSERT_TRUE(camera->start(kModes[0], c.onFrame(), c.onStatus()).has_value());
    std::this_thread::sleep_for(1500ms);
    EXPECT_NEAR(camera->deliveredFrameRate(), 60.f, 6.f);
    camera->stop();
    EXPECT_EQ(camera->deliveredFrameRate(), 0.f);
}

}  // namespace
}  // namespace danji::capture
