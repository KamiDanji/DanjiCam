// M2 exit criteria with tracking on, on the hardware GPU: the output thread (which
// also feeds tracking and publishes its results) still makes no heap allocations
// and creates no textures per frame, keeps its 60 Hz clock with no late ticks, and
// tracking runs at about 30 Hz with capture-to-result p95 <= 50 ms. Since M4.3 the
// virtual camera sink streams 1080p60 NV12 to a simulated source meanwhile. Runs on
// TensorRT-RTX and DirectML. A person is needed: MediaPipe's portrait test image
// (not committed; tools/models/README.md, Parity), sent as 1080p NV12 camera frames.
#include <danji/output/output_engine.h>
#include <danji/output/virtual_camera_sink.h>
#include <danji/tracking/tracking_engine.h>

#include "transport_reader.h"

#include <gtest/gtest.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <new>
#include <thread>
#include <vector>

namespace {
thread_local std::uint64_t tAllocations = 0;
}  // namespace

// Counting replacements for this test executable only.
void* operator new(std::size_t size) {
    ++tAllocations;
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc{};
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using Microsoft::WRL::ComPtr;
using namespace std::chrono_literals;

namespace danji::tracking {
namespace {

constexpr Size2D kSize{1920, 1080};

// The image centred on a 1920x1080 grey canvas, as BT.709 limited-range NV12.
std::vector<std::byte> loadNv12(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) return {};
    ComPtr<IWICImagingFactory>    wic;
    ComPtr<IWICBitmapDecoder>     decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapScaler>      scaler;
    ComPtr<IWICFormatConverter>   conv;
    UINT w = 0, h = 0;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
        FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad,
                                              &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h))) {
        return {};
    }
    const UINT sh = kSize.height, sw = std::min<UINT>(kSize.width, w * sh / h) & ~1u;
    if (FAILED(wic->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(frame.Get(), sw, sh, WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(scaler.Get(), GUID_WICPixelFormat24bppRGB, WICBitmapDitherTypeNone, nullptr, 0,
                                WICBitmapPaletteTypeCustom))) {
        return {};
    }
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(sw) * sh * 3);
    conv->CopyPixels(nullptr, sw * 3, static_cast<UINT>(rgb.size()), rgb.data());
    std::vector<std::byte> nv12(static_cast<std::size_t>(kSize.width) * kSize.height * 3 / 2, std::byte{128});
    std::fill_n(nv12.begin(), static_cast<std::size_t>(kSize.width) * kSize.height, std::byte{126});
    const UINT x0 = (kSize.width - sw) / 2;
    auto px = [&](UINT x, UINT y, int c) { return static_cast<float>(rgb[(static_cast<std::size_t>(y) * sw + x) * 3 + c]); };
    for (UINT y = 0; y < sh; ++y) {
        for (UINT x = 0; x < sw; ++x) {
            const float Y = 0.2126f * px(x, y, 0) + 0.7152f * px(x, y, 1) + 0.0722f * px(x, y, 2);
            nv12[static_cast<std::size_t>(y) * kSize.width + x0 + x] = static_cast<std::byte>(16.f + Y * 219.f / 255.f + 0.5f);
        }
    }
    std::byte* uv = nv12.data() + static_cast<std::size_t>(kSize.width) * kSize.height;
    for (UINT y = 0; y + 1 < sh; y += 2) {
        for (UINT x = 0; x + 1 < sw; x += 2) {
            const float r = px(x, y, 0), g = px(x, y, 1), b = px(x, y, 2);
            const float Y = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            const float U = (b - Y) / 1.8556f, V = (r - Y) / 1.5748f;
            const std::size_t o = static_cast<std::size_t>(y / 2) * kSize.width + x0 + x;
            uv[o] = static_cast<std::byte>(std::clamp(128.f + U * 224.f / 255.f + 0.5f, 16.f, 240.f));
            uv[o + 1] = static_cast<std::byte>(std::clamp(128.f + V * 224.f / 255.f + 0.5f, 16.f, 240.f));
        }
    }
    return nv12;
}

struct OwnedFrame : gpu::CpuNv12Frame {
    std::vector<std::byte> pixels;
};

class CountingSink final : public output::IVideoSink {
public:
    Result<void> open(const output::OutputFormat&) override { return {}; }
    void push(const gpu::GpuFrame&, const output::OutputFrameInfo&) override {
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

    std::vector<std::uint64_t> samples = std::vector<std::uint64_t>(240);  // 4 s at 60 Hz
    std::atomic<std::size_t>   count{0};
    std::atomic<bool>          recording{false};
};

class TrackingSteadyState : public ::testing::TestWithParam<bool> {};

TEST_P(TrackingSteadyState, OutputStaysCleanWhileTracking) {
    const bool tensorRt = GetParam();
    ASSERT_TRUE(SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
    const auto image = loadNv12(std::filesystem::path(DANJI_PARITY_IMAGES) / "portrait.jpg");
    if (image.empty()) GTEST_SKIP() << "portrait.jpg not found in " << DANJI_PARITY_IMAGES;
    auto device = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::HighPerformance});
    if (!device || (*device)->adapter().software) GTEST_SKIP() << "no hardware GPU";

    output::OutputRouter router;
    auto engine = output::OutputEngine::create(**device, router, {.format = {.size = kSize, .rate = {60, 1}}});
    ASSERT_TRUE(engine.has_value()) << engine.error().message;
    output::OutputEngine* out = engine->get();
    auto tracking = createTrackingEngine(**device, {.allowTensorRt = tensorRt, .onRunFinished = [out] { out->wake(); }});
    ASSERT_TRUE(tracking.has_value()) << tracking.error().message;
    ITrackingEngine&     t = **tracking;
    CountingSink sink;
    (*engine)->addSink(sink);
    // The virtual camera, read by a thread that does what danjicam_vcam.dll does.
    const std::wstring suffix = L".steady." + std::to_wstring(::GetCurrentProcessId());
    auto vcamSink = output::VirtualCameraSink::create(**device, {.nameSuffix = suffix});
    ASSERT_TRUE(vcamSink.has_value()) << vcamSink.error().message;
    (*engine)->addSink(**vcamSink);
    vcam::TransportReader reader;
    DWORD                 session = 0;
    ::ProcessIdToSessionId(::GetCurrentProcessId(), &session);
    ASSERT_TRUE(reader.connect(session, suffix));
    const vcam::FrameFormat vcamFormat{vcam::transport::PixelFormat::NV12, 1920, 1080, 60, 1};
    reader.announce(vcamFormat, true, vcam::transport::nowUs());
    std::atomic<bool>     consuming{true};
    std::atomic<int>      consumed{0};
    std::thread           consumer([&] {
        std::vector<std::byte> buffer(1920 * 1080 * 3 / 2);
        std::uint64_t          last = 0;
        while (consuming) {
            if (!reader.waitForFrame(last, 40)) {
                reader.countRepeated();  // keeps the consumer heartbeat fresh
                continue;
            }
            vcam::TransportReader::Frame f;
            if (reader.readLatest(vcamFormat, {buffer.data(), 1920, buffer.data(), buffer.size()},
                                  vcam::transport::nowUs(), &f) == vcam::TransportReader::ReadResult::Ok) {
                last = f.seq;
                reader.countDelivered(vcam::transport::nowUs() - f.publishUs);
                ++consumed;
            }
        }
    });
    (*engine)->setFrameTap([&t](const gpu::GpuFramePtr& clean) { t.submit(clean); });
    ASSERT_TRUE((*engine)->start().has_value());

    std::atomic<bool> feeding{true};
    std::thread feeder([&] {  // a 60 fps camera
        std::uint64_t id = 1;
        while (feeding) {
            auto f = std::make_shared<OwnedFrame>();
            f->pixels = image;
            f->id = FrameId{id++};
            f->captureTime = Clock::now();
            f->size = kSize;
            f->pitch = kSize.width;
            f->y = f->pixels.data();
            f->uv = f->pixels.data() + static_cast<std::size_t>(kSize.width) * kSize.height;
            (*engine)->submitCameraFrame(std::move(f));
            std::this_thread::sleep_for(16ms);
        }
    });
    auto stop = [&] {
        feeding = false;
        feeder.join();
        consuming = false;
        consumer.join();
        (*engine)->stop();
        tracking->reset();  // before the output engine: a finishing run wakes it
    };

    const auto loadDeadline = std::chrono::steady_clock::now() + 180s;
    while (t.status().state == TrackingState::Loading && std::chrono::steady_clock::now() < loadDeadline) {
        std::this_thread::sleep_for(50ms);
    }
    if (t.status().state != TrackingState::Running) {
        stop();
        GTEST_SKIP() << (tensorRt ? "TensorRT-RTX" : "DirectML") << " unavailable: " << t.status().lastError;
    }
    // Warm up: a face tracked and the matte pool filled.
    const auto warm = std::chrono::steady_clock::now() + 10s;
    while (std::chrono::steady_clock::now() < warm) {
        const auto r = t.latest();
        if (r && r->subject && r->subject->face && r->segmentation) break;
        std::this_thread::sleep_for(20ms);
    }
    std::this_thread::sleep_for(1500ms);

    const auto before = (*engine)->stats();
    const int  consumedBefore = consumed.load();
    sink.recording = true;
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (sink.count.load() < sink.samples.size() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(20ms);
    }
    sink.recording = false;
    const auto after = (*engine)->stats();
    const int  consumedFrames = consumed.load() - consumedBefore;
    const auto vcamStatus = (*vcamSink)->status();
    const auto s = t.status();
    const auto r = t.latest();
    stop();

    std::printf("%s: tracking %.1f Hz, latency p95 %.1f ms, inference %.2f ms; output %.1f fps, %llu late ticks; "
                "virtual camera %d frames in %zu ticks, transport latency mean %.0f us, %llu readbacks busy\n",
                s.provider.c_str(), s.rateHz, s.latencyP95Ms, s.inferenceMs, after.outputFps,
                static_cast<unsigned long long>(after.lateTicks - before.lateTicks), consumedFrames,
                sink.samples.size(), vcamStatus.counters.latencyMeanUs,
                static_cast<unsigned long long>(vcamStatus.readbackBusy));
    ASSERT_EQ(sink.count.load(), sink.samples.size());
    EXPECT_EQ(sink.samples.back() - sink.samples.front(), 0U)
        << "heap allocations on the output thread over " << sink.samples.size() - 1 << " frames";
    EXPECT_EQ(after.texturesCreated, before.texturesCreated);
    EXPECT_EQ(after.lateTicks, before.lateTicks);
    EXPECT_GT(after.outputFps, 59.f);
    EXPECT_GT(s.rateHz, 27.f);
    EXPECT_LE(s.latencyP95Ms, 50.f);
    EXPECT_TRUE(vcamStatus.streaming);
    EXPECT_GE(consumedFrames, static_cast<int>(sink.samples.size()) * 9 / 10);  // ~one per output frame
    ASSERT_TRUE(r && r->subject && r->subject->face);
    EXPECT_FALSE(r->degraded);
    ::CoUninitialize();
}

INSTANTIATE_TEST_SUITE_P(Providers, TrackingSteadyState, ::testing::Values(true, false),
                         [](const auto& info) { return info.param ? "TensorRtRtx" : "DirectML"; });

}  // namespace
}  // namespace danji::tracking
