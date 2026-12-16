// The output engine's Processed path on WARP (M3.2, ARCHITECTURE §7.4): packages
// from a stand-in compose thread are emitted; missed ticks repeat the last frame
// at most twice, then Clean, latched after 30; Clean selected = no compose ticks.
#include <danji/output/output_engine.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace danji::output {
namespace {

constexpr FrameId kComposed{777'000};

struct OwnedFrame : gpu::CpuNv12Frame {
    std::vector<std::byte> pixels;
};

gpu::CpuNv12FramePtr makeFrame(Size2D size, std::uint64_t id) {
    auto f = std::make_shared<OwnedFrame>();
    f->pixels.assign(static_cast<std::size_t>(size.width) * size.height * 3 / 2, std::byte{128});
    f->id = FrameId{id};
    f->captureTime = Clock::now();
    f->size = size;
    f->pitch = size.width;
    f->y = f->pixels.data();
    f->uv = f->pixels.data() + static_cast<std::size_t>(size.width) * size.height;
    return f;
}

class RecordingSink final : public IVideoSink {
public:
    Result<void> open(const OutputFormat&) override { return {}; }
    void push(const gpu::GpuFrame& frame, const OutputFrameInfo& info) override {
        std::lock_guard lock(mutex);
        frames.push_back({frame.id, info.requested, info.effective});
    }
    void close() noexcept override {}
    bool connected() const noexcept override { return true; }

    struct Entry {
        FrameId      id;
        OutputSource requested, effective;
    };
    std::vector<Entry> take() {
        std::lock_guard lock(mutex);
        return std::exchange(frames, {});
    }
    std::mutex         mutex;
    std::vector<Entry> frames;
};

class ProcessedPathTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto created = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp, .debugLayer = false,
                                               .videoSupport = false});
        ASSERT_TRUE(created.has_value()) << created.error().message;
        device_ = std::move(*created);
        OutputEngineOptions options;
        options.format.size = {320, 180};
        options.format.rate = {60, 1};
        auto engine = OutputEngine::create(*device_, router_, options);
        ASSERT_TRUE(engine.has_value());
        engine_ = std::move(*engine);
        engine_->addSink(sink_);
        engine_->enableProcessed();
        auto composed = std::make_shared<gpu::GpuFrame>();
        composed->id = kComposed;
        composed->size = options.format.size;
        composed_ = std::move(composed);
        ASSERT_TRUE(engine_->start().has_value());
        feeding_ = true;
        feeder_ = std::thread([this] {
            for (std::uint64_t id = 1; feeding_; ++id) {
                engine_->submitCameraFrame(makeFrame({320, 180}, id));
                std::this_thread::sleep_for(16ms);
            }
        });
        compose_ = std::thread([this] {
            while (!quit_) {
                auto tick = engine_->waitComposeTick(50ms);
                if (!tick) continue;
                ++ticks_;
                EXPECT_NE(tick->clean, nullptr);
                if (!composing_) continue;  // a stalled compositor: no package
                ProcessedPackage p;
                p.sequence = tick->sequence;
                p.frame = failing_ ? nullptr : composed_;
                p.source = tick->clean;
                engine_->publishProcessed(std::move(p));
            }
        });
    }
    void TearDown() override {
        quit_ = true;
        feeding_ = false;
        if (feeder_.joinable()) feeder_.join();
        engine_->cancelComposeWaits();
        if (compose_.joinable()) compose_.join();
        engine_->stop();
    }

    std::unique_ptr<gpu::GpuDevice> device_;
    OutputRouter                    router_;
    RecordingSink                   sink_;
    std::unique_ptr<OutputEngine>   engine_;
    gpu::GpuFramePtr                composed_;
    std::thread                     feeder_, compose_;
    std::atomic<bool>               feeding_{false}, quit_{false}, composing_{true}, failing_{false};
    std::atomic<int>                ticks_{0};
};

TEST_F(ProcessedPathTest, ComposedFramesAreEmittedAsProcessed) {
    std::this_thread::sleep_for(600ms);
    const auto frames = sink_.take();
    ASSERT_GT(frames.size(), 20U);
    std::size_t composed = 0;
    for (const auto& f : frames) {
        if (f.id == kComposed) {
            ++composed;
            EXPECT_EQ(f.effective, OutputSource::Processed);
        }
    }
    EXPECT_GT(composed, frames.size() * 3 / 4);
    const auto stats = engine_->stats();
    EXPECT_EQ(stats.processed, ProcessedState::Healthy);
    EXPECT_GT(stats.processedPackages, 20U);
}

TEST_F(ProcessedPathTest, AStalledCompositorRepeatsTwiceThenFallsBackToCleanAndLatches) {
    std::this_thread::sleep_for(300ms);
    composing_ = false;
    sink_.take();
    std::this_thread::sleep_for(800ms);  // > 30 ticks
    const auto frames = sink_.take();
    ASSERT_GT(frames.size(), 35U);
    // After the stall: at most 2 repeated Processed frames (plus one in flight), then Clean only.
    std::size_t processed = 0;
    while (processed < frames.size() && frames[processed].effective == OutputSource::Processed) ++processed;
    EXPECT_LE(processed, 3U);
    for (std::size_t i = processed; i < frames.size(); ++i) {
        EXPECT_EQ(frames[i].effective, OutputSource::Clean);
        EXPECT_NE(frames[i].id, kComposed);
        EXPECT_EQ(frames[i].requested, OutputSource::Processed);
    }
    EXPECT_EQ(engine_->stats().processed, ProcessedState::Latched);
    EXPECT_EQ(router_.source(), OutputSource::Processed);  // fallback never changes the selection

    // The compositor recovers, but the latch holds until the user selects Processed again.
    composing_ = true;
    std::this_thread::sleep_for(200ms);
    EXPECT_EQ(engine_->stats().processed, ProcessedState::Latched);
    router_.setSource(OutputSource::Clean);
    std::this_thread::sleep_for(100ms);
    router_.setSource(OutputSource::Processed);
    std::this_thread::sleep_for(300ms);
    EXPECT_EQ(engine_->stats().processed, ProcessedState::Healthy);
    EXPECT_EQ(sink_.take().back().id, kComposed);
}

TEST_F(ProcessedPathTest, AFailedPackageEmitsClean) {
    std::this_thread::sleep_for(200ms);
    failing_ = true;
    std::this_thread::sleep_for(200ms);
    sink_.take();
    std::this_thread::sleep_for(200ms);
    for (const auto& f : sink_.take()) EXPECT_EQ(f.effective, OutputSource::Clean);
    EXPECT_NE(engine_->stats().processed, ProcessedState::Healthy);
}

TEST_F(ProcessedPathTest, CleanSelectedBypassesTheCompositor) {
    std::this_thread::sleep_for(200ms);
    router_.setSource(OutputSource::Clean);
    std::this_thread::sleep_for(100ms);  // a tick in flight may still be composed
    const int before = ticks_;
    sink_.take();
    std::this_thread::sleep_for(500ms);
    EXPECT_EQ(ticks_, before);  // no compose tick offered while Clean is selected
    const auto frames = sink_.take();
    ASSERT_GT(frames.size(), 20U);
    for (const auto& f : frames) {
        EXPECT_EQ(f.effective, OutputSource::Clean);
        EXPECT_NE(f.id, kComposed);
    }
    router_.setSource(OutputSource::Processed);  // instant and warm: composing resumes
    std::this_thread::sleep_for(200ms);
    EXPECT_GT(ticks_, before);
    EXPECT_EQ(sink_.take().back().id, kComposed);
}

}  // namespace
}  // namespace danji::output
