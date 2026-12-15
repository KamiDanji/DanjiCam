// M1 exit criterion: in steady state the output thread creates no textures and
// makes no heap allocations per output frame. operator new is counted per
// thread; a sink reads the output thread's count at every push.
#include <danji/output/output_engine.h>

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <new>
#include <thread>
#include <vector>

namespace {
thread_local std::uint64_t tAllocations = 0;
}  // namespace

// Counting replacements for this test executable only (engine code links in
// statically, so its allocations are counted; driver DLLs use their own heaps).
void* operator new(std::size_t size) {
    ++tAllocations;
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc{};
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using namespace std::chrono_literals;

namespace danji::output {
namespace {

// Owns its pixels; created on the feeding thread, so not counted for the output thread.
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

// Records the output thread's allocation count at each push; allocates nothing itself.
class CountingSink final : public IVideoSink {
public:
    Result<void> open(const OutputFormat&) override { return {}; }
    void push(const gpu::GpuFrame&, const OutputFrameInfo&) override {
        if (recording.load()) {
            const auto n = count.load();
            if (n < samples.size()) {
                samples[n] = tAllocations;
                count.store(n + 1);
            }
        }
    }
    void close() noexcept override {}
    bool connected() const noexcept override { return true; }

    std::vector<std::uint64_t> samples = std::vector<std::uint64_t>(120);
    std::atomic<std::size_t>   count{0};
    std::atomic<bool>          recording{false};
};

TEST(OutputSteadyState, NoTexturesAndNoHeapAllocationsPerFrame) {
    {  // the counting operator new is the one in use
        const auto before = tAllocations;
        auto probe = std::make_unique<int>(1);
        ASSERT_GT(tAllocations, before);
    }
    auto device = gpu::GpuDevice::create(
        {.adapter = gpu::AdapterPreference::Warp, .debugLayer = false, .videoSupport = false});
    ASSERT_TRUE(device.has_value()) << device.error().message;
    OutputRouter router;
    OutputEngineOptions options;
    options.format.size = {320, 180};
    options.format.rate = {60, 1};
    auto engine = OutputEngine::create(**device, router, options);
    ASSERT_TRUE(engine.has_value()) << engine.error().message;
    CountingSink sink;
    (*engine)->addSink(sink);
    ASSERT_TRUE((*engine)->start().has_value());

    std::atomic<bool> feeding{true};
    std::thread feeder([&] {
        std::uint64_t id = 1;
        while (feeding) {
            (*engine)->submitCameraFrame(makeFrame({320, 180}, id++));
            std::this_thread::sleep_for(16ms);
        }
    });

    std::this_thread::sleep_for(700ms);  // warm up: pool filled, upload texture made
    const auto texturesBefore = (*engine)->stats().texturesCreated;
    const auto uploadsBefore = (*engine)->stats().cameraFrames;
    sink.recording = true;
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (sink.count.load() < sink.samples.size() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(20ms);
    }
    sink.recording = false;
    const auto stats = (*engine)->stats();
    feeding = false;
    feeder.join();
    (*engine)->stop();

    ASSERT_EQ(sink.count.load(), sink.samples.size());
    EXPECT_GT(stats.cameraFrames, uploadsBefore + 30);  // camera frames were uploaded meanwhile
    EXPECT_GT(texturesBefore, 0U);
    EXPECT_EQ(stats.texturesCreated, texturesBefore);
    EXPECT_EQ(sink.samples.back() - sink.samples.front(), 0U)
        << "heap allocations on the output thread over " << sink.samples.size() - 1 << " frames";
}

}  // namespace
}  // namespace danji::output
