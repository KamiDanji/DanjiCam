// OutputEngine and PreviewSink on WARP: clock, camera upload, routing, camera
// timeout, preview slots read through shared handles on a second device.
#include <danji/output/output_engine.h>
#include <danji/output/preview_sink.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace std::chrono_literals;

namespace danji::output {
namespace {

// A uniform NV12 frame that owns its pixels.
struct OwnedFrame : gpu::CpuNv12Frame {
    std::vector<std::byte> pixels;
};

gpu::CpuNv12FramePtr makeFrame(Size2D size, std::uint64_t id, std::uint8_t y, std::uint8_t u, std::uint8_t v) {
    auto f = std::make_shared<OwnedFrame>();
    f->pixels.assign(static_cast<std::size_t>(size.width) * size.height * 3 / 2, std::byte{y});
    for (std::size_t i = static_cast<std::size_t>(size.width) * size.height; i < f->pixels.size(); i += 2) {
        f->pixels[i] = std::byte{u};
        f->pixels[i + 1] = std::byte{v};
    }
    f->id = FrameId{id};
    f->captureTime = Clock::now();
    f->size = size;
    f->pitch = size.width;
    f->y = f->pixels.data();
    f->uv = f->pixels.data() + static_cast<std::size_t>(size.width) * size.height;
    return f;
}

// Records what the output thread pushes.
class RecordingSink final : public IVideoSink {
public:
    Result<void> open(const OutputFormat& f) override {
        format = f;
        opened = true;
        return {};
    }
    void push(const gpu::GpuFrame& frame, const OutputFrameInfo& info) override {
        std::lock_guard lock(mutex);
        infos.push_back(info);
        ids.push_back(frame.id);
        sizes.push_back(frame.size);
        formats.push_back(frame.format);
        textures.insert(frame.texture.Get());
    }
    void close() noexcept override { closed = true; }
    bool connected() const noexcept override { return opened && !closed; }

    std::mutex                    mutex;
    OutputFormat                  format{};
    std::atomic<bool>             opened{false}, closed{false};
    std::vector<OutputFrameInfo>  infos;
    std::vector<FrameId>          ids;
    std::vector<Size2D>           sizes;
    std::vector<gpu::PixelFormat> formats;
    std::set<ID3D11Texture2D*>    textures;
};

class OutputEngineTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto created = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp, .debugLayer = false,
                                               .videoSupport = false});
        ASSERT_TRUE(created.has_value()) << created.error().message;
        device_ = std::move(*created);
    }

    std::unique_ptr<OutputEngine> makeEngine(std::chrono::milliseconds timeout = 1000ms) {
        OutputEngineOptions options;
        options.format.size = {320, 180};
        options.format.rate = {60, 1};
        options.cameraTimeout = timeout;
        auto engine = OutputEngine::create(*device_, router_, options);
        EXPECT_TRUE(engine.has_value()) << engine.error().message;
        return std::move(*engine);
    }

    // Feeds camera frames at ~30 fps until stopped.
    void startCamera(OutputEngine& engine, Size2D size) {
        feeding_ = true;
        feeder_ = std::thread([this, &engine, size] {
            std::uint64_t id = 1;
            while (feeding_) {
                engine.submitCameraFrame(makeFrame(size, id++, 235, 128, 128));
                std::this_thread::sleep_for(33ms);
            }
        });
    }
    void stopCamera() {
        feeding_ = false;
        if (feeder_.joinable()) feeder_.join();
    }
    void TearDown() override { stopCamera(); }

    std::unique_ptr<gpu::GpuDevice> device_;
    OutputRouter                    router_;
    std::atomic<bool>               feeding_{false};
    std::thread                     feeder_;
};

TEST_F(OutputEngineTest, RejectsOddSizes) {
    OutputEngineOptions options;
    options.format.size = {321, 180};
    EXPECT_FALSE(OutputEngine::create(*device_, router_, options).has_value());
}

TEST_F(OutputEngineTest, EmitsAtTheOutputRateWithCameraFramesInTheWorkingFormat) {
    auto engine = makeEngine();
    RecordingSink sink;
    engine->addSink(sink);
    ASSERT_TRUE(engine->start().has_value());
    EXPECT_TRUE(sink.opened);
    startCamera(*engine, {640, 360});
    std::this_thread::sleep_for(1500ms);
    const OutputStats stats = engine->stats();
    engine->stop();
    stopCamera();
    EXPECT_TRUE(sink.closed);

    std::lock_guard lock(sink.mutex);
    ASSERT_GT(sink.infos.size(), 60U);
    EXPECT_NEAR(stats.outputFps, 60.f, 6.f);
    EXPECT_GT(stats.cameraFrames, 20U);
    EXPECT_TRUE(stats.cameraAvailable);
    for (std::size_t i = 1; i < sink.infos.size(); ++i) {
        EXPECT_EQ(sink.infos[i].sequence, sink.infos[i - 1].sequence + 1);
        EXPECT_GE(sink.infos[i].outputTime, sink.infos[i - 1].outputTime);
        EXPECT_GE(sink.ids[i], sink.ids[i - 1]);  // repeated or newer camera frames, never older
    }
    EXPECT_EQ(sink.sizes.back(), (Size2D{320, 180}));
    EXPECT_EQ(sink.formats.back(), gpu::PixelFormat::RGBA16F);
    EXPECT_GT(sink.ids.back(), FrameId{0});
    EXPECT_LE(sink.textures.size(), 5U);  // pooled: textures are reused, not created per frame
}

TEST_F(OutputEngineTest, RouterSelectionReachesEveryFrame) {
    auto engine = makeEngine();
    RecordingSink sink;
    engine->addSink(sink);
    ASSERT_TRUE(engine->start().has_value());
    startCamera(*engine, {320, 180});
    std::this_thread::sleep_for(200ms);
    router_.setSource(OutputSource::Clean);
    std::this_thread::sleep_for(200ms);
    engine->stop();

    std::lock_guard lock(sink.mutex);
    ASSERT_FALSE(sink.infos.empty());
    EXPECT_EQ(sink.infos.front().requested, OutputSource::Processed);
    EXPECT_EQ(sink.infos.back().requested, OutputSource::Clean);
    EXPECT_EQ(sink.infos.back().effective, OutputSource::Clean);
}

TEST_F(OutputEngineTest, ShowsTheUnavailableFrameAfterTheCameraTimeout) {
    // Margins are wide: other GPU tests run in parallel on the same CPU (WARP).
    auto engine = makeEngine(600ms);
    RecordingSink sink;
    engine->addSink(sink);
    ASSERT_TRUE(engine->start().has_value());
    std::this_thread::sleep_for(100ms);
    EXPECT_FALSE(engine->stats().cameraAvailable);  // no camera yet
    startCamera(*engine, {320, 180});
    std::this_thread::sleep_for(300ms);
    EXPECT_TRUE(engine->stats().cameraAvailable);
    stopCamera();
    std::this_thread::sleep_for(100ms);
    EXPECT_TRUE(engine->stats().cameraAvailable);   // repeats the last frame within the timeout
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (engine->stats().cameraAvailable && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(20ms);
    }
    EXPECT_FALSE(engine->stats().cameraAvailable);
    engine->stop();
    std::lock_guard lock(sink.mutex);
    EXPECT_EQ(sink.ids.back(), FrameId{0});  // the unavailable frame has no camera frame id
}

TEST_F(OutputEngineTest, PreviewSlotsRotateAndAreReadableFromAnotherDevice) {
    auto engine = makeEngine();
    auto preview = PreviewSink::create(*device_, {320, 180});
    ASSERT_TRUE(preview.has_value()) << preview.error().message;
    engine->addSink(**preview);
    ASSERT_TRUE(engine->start().has_value());
    startCamera(*engine, {640, 360});  // white

    std::set<std::uint32_t> slots;
    std::uint64_t lastFence = 0;
    for (int i = 0; i < 40; ++i) {
        std::this_thread::sleep_for(10ms);
        if (auto latest = (*preview)->latest()) {
            slots.insert(latest->slot);
            EXPECT_GE(latest->fenceValue, lastFence);
            lastFence = latest->fenceValue;
        }
    }
    EXPECT_EQ(slots.size(), kPreviewSlotCount);

    // Consume like the UI: open the handles on another device, GPU-wait, copy, read.
    auto ui = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp, .debugLayer = false, .videoSupport = false});
    ASSERT_TRUE(ui.has_value());
    const PreviewSurfaceHandles surface = (*preview)->surface();
    EXPECT_EQ(surface.size, (Size2D{320, 180}));
    ComPtr<ID3D11Fence> fence;
    ASSERT_HRESULT_SUCCEEDED((*ui)->device().OpenSharedFence(surface.fence, IID_PPV_ARGS(&fence)));
    const auto latest = (*preview)->latest();
    ASSERT_TRUE(latest.has_value());
    ComPtr<ID3D11Texture2D> slot;
    ASSERT_HRESULT_SUCCEEDED((*ui)->device().OpenSharedResource1(surface.textures[latest->slot], IID_PPV_ARGS(&slot)));
    auto& ctx = (*ui)->immediateContext();
    ASSERT_HRESULT_SUCCEEDED(ctx.Wait(fence.Get(), latest->fenceValue));
    D3D11_TEXTURE2D_DESC desc{};
    slot->GetDesc(&desc);
    EXPECT_EQ(desc.Format, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    ASSERT_HRESULT_SUCCEEDED((*ui)->device().CreateTexture2D(&desc, nullptr, &staging));
    ctx.CopyResource(staging.Get(), slot.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    ASSERT_HRESULT_SUCCEEDED(ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m));
    const auto* px = static_cast<const std::uint8_t*>(m.pData) + 90 * m.RowPitch + 160 * 4;
    EXPECT_GE(px[0], 250);  // white camera, sRGB-encoded
    EXPECT_GE(px[1], 250);
    EXPECT_GE(px[2], 250);
    ctx.Unmap(staging.Get(), 0);

    (*preview)->setEnabled(false);
    std::this_thread::sleep_for(50ms);
    const auto paused = (*preview)->latest()->fenceValue;
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ((*preview)->latest()->fenceValue, paused);  // no GPU work while paused
    engine->stop();
}

}  // namespace
}  // namespace danji::output
