// The real EngineController on WARP with the synthetic camera: camera to preview,
// modes, controls, output source, status callbacks and the M1 "not available" calls.
#include <danji/app/engine.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

using namespace std::chrono_literals;

namespace danji::app {
namespace {

bool waitFor(const std::function<bool()>& condition, std::chrono::milliseconds timeout = 5s) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (condition()) return true;
        std::this_thread::sleep_for(10ms);
    }
    return condition();
}

class EngineTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto device = gpu::GpuDevice::create(
            {.adapter = gpu::AdapterPreference::Warp, .debugLayer = false, .videoSupport = false});
        ASSERT_TRUE(device.has_value()) << device.error().message;
        EngineOptions options;
        options.output          = {.size = {1280, 720}, .rate = {30, 1}};
        options.previewSize     = {320, 180};
        options.syntheticCamera = true;
        options.realCameras     = false;  // never touch a camera that is plugged in
        options.virtualCamera   = false;  // nor the real "Danji Cam" virtual camera
        options.statusInterval  = 50ms;
        auto engine = createEngine(std::move(*device), options);
        ASSERT_TRUE(engine.has_value()) << engine.error().message;
        engine_ = std::move(*engine);
    }

    std::unique_ptr<EngineController> engine_;
};

TEST_F(EngineTest, OpensTheSyntheticCameraAndReachesThePreview) {
    const auto cams = engine_->cameras();
    ASSERT_EQ(cams.size(), 1U);
    EXPECT_EQ(cams[0].friendlyName, L"Danji Synthetic Camera");

    ASSERT_TRUE(waitFor([&] { return engine_->status().camera == capture::CameraStatus::Running; }));
    // Default mode: the output size at (at least) the output rate.
    const auto m = engine_->status().cameraMode;
    ASSERT_TRUE(m.has_value());
    EXPECT_EQ(m->size.width, 1280U);
    EXPECT_EQ(m->rate.fps(), 60.0);

    ASSERT_TRUE(waitFor([&] { return engine_->latestPreviewFrame().has_value(); }));
    const auto surface = engine_->previewSurface();
    ASSERT_TRUE(surface.has_value());
    EXPECT_EQ(surface->size.width, 320U);
    EXPECT_EQ(surface->format, gpu::PixelFormat::RGBA8_sRGB);
    for (HANDLE h : surface->textures) EXPECT_NE(h, nullptr);
    EXPECT_NE(surface->fence, nullptr);
    EXPECT_EQ(engine_->latestPreviewFrame()->generation, surface->generation);

    ASSERT_TRUE(waitFor([&] { return engine_->status().outputFps > 20.f; }, 4s));
    EXPECT_TRUE(waitFor([&] { return engine_->status().captureFps > 10.f; }, 4s));
}

TEST_F(EngineTest, SwitchesModesAndRejectsUnknownOnes) {
    ASSERT_TRUE(waitFor([&] { return engine_->status().camera == capture::CameraStatus::Running; }));
    const auto modes = engine_->cameraModes();
    ASSERT_EQ(modes.size(), 3U);
    const auto target = modes[1];  // 1920x1080@60; it opened in 1280x720@60
    ASSERT_TRUE(engine_->setCameraMode(target).has_value());
    EXPECT_TRUE(waitFor([&] {
        const auto m = engine_->status().cameraMode;
        return m && m->size.width == target.size.width && m->rate == target.rate;
    }));
    const auto bad = engine_->setCameraMode({.size = {123, 45}, .rate = {7, 1}});
    ASSERT_FALSE(bad.has_value());
    EXPECT_EQ(bad.error().code, ErrorCode::InvalidArgument);
}

TEST_F(EngineTest, CameraControlsGoToTheCamera) {
    ASSERT_TRUE(waitFor([&] { return engine_->status().camera == capture::CameraStatus::Running; }));
    const auto range = engine_->cameraControlRange(capture::CameraControl::Brightness);
    ASSERT_TRUE(range.has_value());
    ASSERT_TRUE(engine_->setCameraControl(capture::CameraControl::Brightness, range->max).has_value());
    EXPECT_EQ(engine_->cameraControl(capture::CameraControl::Brightness).value_or(-1), range->max);
    EXPECT_FALSE(engine_->cameraControlRange(capture::CameraControl::Zoom).has_value());
}

TEST_F(EngineTest, SelectCameraRejectsUnknownDevices) {
    const auto r = engine_->selectCamera(L"\\\\?\\usb#nothing");
    ASSERT_FALSE(r.has_value());
    EXPECT_EQ(r.error().code, ErrorCode::NotFound);
    EXPECT_TRUE(engine_->selectCamera(engine_->cameras().front().symbolicLink).has_value());
    EXPECT_TRUE(waitFor([&] { return engine_->status().camera == capture::CameraStatus::Running; }));
}

TEST_F(EngineTest, OutputSourceReachesStatusAndPreviewFrames) {
    ASSERT_TRUE(waitFor([&] { return engine_->latestPreviewFrame().has_value(); }));
    engine_->setOutputSource(output::OutputSource::Clean);
    EXPECT_EQ(engine_->status().requestedSource, output::OutputSource::Clean);
    EXPECT_TRUE(waitFor([&] {
        const auto f = engine_->latestPreviewFrame();
        return f && f->info.requested == output::OutputSource::Clean &&
               f->info.effective == output::OutputSource::Clean;
    }));
    EXPECT_TRUE(waitFor([&] { return engine_->status().effectiveSource == output::OutputSource::Clean; }));
    engine_->setOutputSource(output::OutputSource::Processed);
    EXPECT_TRUE(waitFor([&] { return engine_->status().effectiveSource == output::OutputSource::Processed; }));
}

TEST_F(EngineTest, StatusCallbacksStopWhenTheSubscriptionIsReset) {
    std::atomic<int> calls{0};
    auto sub = engine_->onStatusChanged([&](const EngineStatus&) { ++calls; });
    ASSERT_TRUE(waitFor([&] { return calls.load() >= 3; }));
    sub.reset();
    const int after = calls.load();
    std::this_thread::sleep_for(200ms);
    EXPECT_EQ(calls.load(), after);
}

TEST_F(EngineTest, LayerStackIsKeptAndPublished) {
    std::atomic<int> calls{0};
    auto sub = engine_->onLayerStackChanged([&](const vfx::LayerStack&) { ++calls; });
    vfx::LayerStack stack;
    engine_->setLayerStack(stack);
    EXPECT_TRUE(waitFor([&] { return calls.load() == 1; }));
    EXPECT_FALSE(engine_->availableEffects().empty());
}

TEST_F(EngineTest, M1ReportsWhatIsNotAvailableYet) {
    const auto hotkey = engine_->setEmergencyHotkey({.modifiers = 0x0003, .virtualKey = '9'});
    ASSERT_FALSE(hotkey.has_value());
    EXPECT_EQ(hotkey.error().code, ErrorCode::Unsupported);
    const auto status = engine_->status();
    EXPECT_EQ(status.emergencyHotkeyDisplay, "Ctrl+Alt+0");
    EXPECT_FALSE(status.emergencyHotkeyRegistered);
    EXPECT_EQ(status.outputFault, OutputFault::None);
}

// FR-12 / §7.5: the user disappears into the plate, and the state is kept while
// the emergency toggle shows the clean camera (the compositor is not called).
TEST_F(EngineTest, DisappearanceSurvivesEmergencyToggles) {
    ASSERT_TRUE(waitFor([&] { return engine_->status().effectiveSource == output::OutputSource::Processed; }));
    engine_->requestDisappear();  // no plate yet: ignored
    ASSERT_TRUE(engine_->captureBackgroundPlate().has_value());
    ASSERT_TRUE(waitFor([&] { return engine_->status().hasBackgroundPlate; }));
    EXPECT_EQ(engine_->status().presence, compositor::PresenceState::Visible);
    engine_->requestDisappear();
    ASSERT_TRUE(waitFor([&] { return engine_->status().presence == compositor::PresenceState::Disappeared; }));
    for (int i = 0; i < 3; ++i) {
        engine_->setOutputSource(output::OutputSource::Clean);
        ASSERT_TRUE(waitFor([&] { return engine_->status().effectiveSource == output::OutputSource::Clean; }));
        EXPECT_EQ(engine_->status().presence, compositor::PresenceState::Disappeared);
        engine_->setOutputSource(output::OutputSource::Processed);
        ASSERT_TRUE(waitFor([&] { return engine_->status().effectiveSource == output::OutputSource::Processed; }));
        EXPECT_EQ(engine_->status().presence, compositor::PresenceState::Disappeared);
    }
    engine_->requestReappear();
    EXPECT_TRUE(waitFor([&] { return engine_->status().presence == compositor::PresenceState::Visible; }));
}

TEST_F(EngineTest, TrackingIsOffOnASoftwareAdapter) {
    EXPECT_TRUE(waitFor([&] { return engine_->status().outputFps > 0.f; }));
    EXPECT_EQ(engine_->status().tracking.state, tracking::TrackingState::Off);
    EXPECT_EQ(engine_->latestTracking(), nullptr);
    EXPECT_EQ(engine_->availableGestures().size(), 9u);
    auto sub = engine_->onGestureEvent([](const gesture::GestureEvent&) {});
    EXPECT_TRUE(sub);  // the engine accepts subscriptions even without tracking
}

TEST_F(EngineTest, PreviewCanBePaused) {
    ASSERT_TRUE(waitFor([&] { return engine_->latestPreviewFrame().has_value(); }));
    engine_->setPreviewEnabled(false);
    std::this_thread::sleep_for(100ms);
    const auto paused = engine_->latestPreviewFrame()->fenceValue;
    std::this_thread::sleep_for(200ms);
    EXPECT_EQ(engine_->latestPreviewFrame()->fenceValue, paused);
    engine_->setPreviewEnabled(true);
    EXPECT_TRUE(waitFor([&] { return engine_->latestPreviewFrame()->fenceValue > paused; }));
}

}  // namespace
}  // namespace danji::app
