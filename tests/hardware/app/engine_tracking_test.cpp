// The real engine on the hardware GPU with tracking on: results reach the
// Studio API (M2.6). The synthetic camera is used, so no real camera is opened;
// it shows no person, so results carry no subject but do carry the matte.
#include <danji/app/engine.h>
#include <danji/gpu/gpu_device.h>

#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <thread>

using namespace std::chrono_literals;

namespace danji::app {
namespace {

bool waitFor(const std::function<bool()>& condition, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (condition()) return true;
        std::this_thread::sleep_for(20ms);
    }
    return condition();
}

TEST(EngineTracking, ResultsReachTheStudioApi) {
    auto device = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::HighPerformance});
    if (!device || (*device)->adapter().software) GTEST_SKIP() << "no hardware GPU";
    EngineOptions options;
    options.syntheticCamera = true;
    options.realCameras = false;
    options.virtualCamera = false;
    options.statusInterval = 50ms;
    auto engine = createEngine(std::move(*device), options);
    ASSERT_TRUE(engine.has_value()) << engine.error().message;
    EngineController& e = **engine;
    auto gestures = e.onGestureEvent([](const gesture::GestureEvent&) {});

    // Off until the first status update, then Loading (models), then Running.
    ASSERT_TRUE(waitFor([&] {
        const auto state = e.status().tracking.state;
        return state == tracking::TrackingState::Running || state == tracking::TrackingState::Unavailable;
    }, 180s));
    const auto status = e.status().tracking;
    if (status.state == tracking::TrackingState::Unavailable) GTEST_SKIP() << status.lastError;
    ASSERT_EQ(status.state, tracking::TrackingState::Running);
    EXPECT_FALSE(status.provider.empty());

    ASSERT_TRUE(waitFor([&] { return e.latestTracking() != nullptr; }, 10s));
    const auto first = e.latestTracking();
    EXPECT_EQ(first->sourceSize, options.output.size);  // tracking reads the Clean frame
    EXPECT_NE(first->segmentation, nullptr);
    // New results keep coming, and the status reports their rate and latency.
    EXPECT_TRUE(waitFor([&] { return e.latestTracking() != first; }, 2s));
    EXPECT_TRUE(waitFor([&] { return e.status().tracking.rateHz > 15.f; }, 5s));
    const auto running = e.status().tracking;
    std::printf("tracking on %s: %.1f Hz, %.1f ms latency, %.2f ms inference\n", running.provider.c_str(),
                running.rateHz, running.latencyMs, running.inferenceMs);
    EXPECT_GT(running.latencyMs, 0.f);
    EXPECT_LT(running.latencyMs, 100.f);
    EXPECT_GT(e.status().outputFps, 55.f);  // tracking never slows the output
}

}  // namespace
}  // namespace danji::app
