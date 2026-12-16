// The tracking engine end to end on the real GPU: a still image submitted as a
// stream of Clean frames, as the output thread does. Needs MediaPipe's portrait
// test image (tools/models/README.md, Parity); skips without it.
#include <danji/gesture/gesture.h>
#include <danji/gpu/gpu_device.h>
#include <danji/tracking/tracking_engine.h>

#include <DirectXPackedVector.h>
#include <gtest/gtest.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace std::chrono_literals;

namespace danji::tracking {
namespace {

// The image as a linear RGBA16F frame, like the Clean frame. Null if it is missing.
std::shared_ptr<gpu::GpuFrame> loadFrame(ID3D11Device& device, const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) return nullptr;
    ComPtr<IWICImagingFactory>    wic;
    ComPtr<IWICBitmapDecoder>     decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter>   conv;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
        FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad,
                                              &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(wic->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                WICBitmapPaletteTypeCustom))) {
        return nullptr;
    }
    UINT w = 0, h = 0;
    conv->GetSize(&w, &h);
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * h * 4);
    conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(rgba.size()), rgba.data());
    std::vector<std::uint16_t> half(rgba.size());
    for (std::size_t i = 0; i < rgba.size(); ++i) {
        const float c = static_cast<float>(rgba[i]) / 255.f;
        const float lin = (i % 4 == 3) ? c : (c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f));
        half[i] = DirectX::PackedVector::XMConvertFloatToHalf(lin);
    }
    D3D11_TEXTURE2D_DESC d{w, h, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, {1, 0}, D3D11_USAGE_IMMUTABLE,
                           D3D11_BIND_SHADER_RESOURCE, 0, 0};
    const D3D11_SUBRESOURCE_DATA init{half.data(), w * 8, 0};
    auto f = std::make_shared<gpu::GpuFrame>();
    if (FAILED(device.CreateTexture2D(&d, &init, &f->texture)) ||
        FAILED(device.CreateShaderResourceView(f->texture.Get(), nullptr, &f->srv))) {
        return nullptr;
    }
    f->size = {w, h};
    return f;
}

// Fraction of matte pixels above 0.5 (test-only readback).
float personFraction(gpu::GpuDevice& device, const gpu::GpuFrame& matte) {
    D3D11_TEXTURE2D_DESC d{};
    matte.texture->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ, d.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device.device().CreateTexture2D(&d, nullptr, &staging))) return -1.f;
    auto& ctx = device.immediateContext();
    ctx.CopyResource(staging.Get(), matte.texture.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return -1.f;
    std::size_t person = 0;
    for (UINT y = 0; y < d.Height; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(m.pData) + y * m.RowPitch;
        for (UINT x = 0; x < d.Width; ++x) person += row[x] > 127;
    }
    ctx.Unmap(staging.Get(), 0);
    return static_cast<float>(person) / static_cast<float>(d.Width * d.Height);
}

class TrackingEngineTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
        auto created = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::HighPerformance});
        if (!created) GTEST_SKIP() << "no hardware GPU: " << created.error().message;
        device_ = std::move(*created);
        image_ = loadFrame(device_->device(), std::filesystem::path(DANJI_PARITY_IMAGES) / "portrait.jpg");
        if (!image_) GTEST_SKIP() << "portrait.jpg not found in " << DANJI_PARITY_IMAGES;
    }
    void TearDown() override { ::CoUninitialize(); }

    // Submits the image as new frames at 60 Hz, like the output thread, until
    // `done` or the timeout.
    template <class Done>
    bool feed(ITrackingEngine& engine, std::chrono::milliseconds timeout, Done done) {
        const auto end = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < end) {
            auto f = std::make_shared<gpu::GpuFrame>(*image_);
            f->id = FrameId{++frameId_};
            f->captureTime = Clock::now();
            engine.submit(std::move(f));
            device_->immediateContext().Flush();
            if (done()) return true;
            std::this_thread::sleep_for(16ms);
        }
        return false;
    }

    std::unique_ptr<gpu::GpuDevice> device_;
    std::shared_ptr<gpu::GpuFrame>  image_;
    std::uint64_t                   frameId_ = 0;
};

TEST_F(TrackingEngineTest, TracksThePortraitAndPublishesAMatte) {
    auto engine = createTrackingEngine(*device_);
    ASSERT_TRUE(engine.has_value()) << engine.error().message;
    ITrackingEngine& e = **engine;
    EXPECT_EQ(e.latest(), nullptr);

    // Loading: the TensorRT engine build can take ~20 s on a cold cache.
    ASSERT_TRUE(feed(e, 180s, [&] { return e.status().state != TrackingState::Loading; }));
    const TrackingStatus loaded = e.status();
    if (loaded.state == TrackingState::Unavailable) GTEST_SKIP() << "tracking unavailable: " << loaded.lastError;
    std::printf("tracking on %s\n", loaded.provider.c_str());

    // Acquisition: detectors on the first run, landmark crops from the second.
    ASSERT_TRUE(feed(e, 5s, [&] {
        const auto r = e.latest();
        return r && r->subject && r->subject->face && r->subject->body;
    })) << "no face and body within 5 s";

    // Steady state for two seconds: every result has the face, the body and a matte.
    int  results = 0, withFace = 0;
    auto last = e.latest();
    feed(e, 2s, [&] {
        const auto r = e.latest();
        if (r != last) {
            last = r;
            ++results;
            withFace += r->subject && r->subject->face;
        }
        return false;
    });
    EXPECT_GT(results, 40);  // ~30 Hz for 2 s
    EXPECT_EQ(withFace, results);

    const auto r = e.latest();
    ASSERT_TRUE(r && r->subject && r->subject->face);
    const Face& face = *r->subject->face;
    ASSERT_EQ(face.landmarks.size(), 478u);
    // Nose tip (1) near the image's centre line, in the upper half (portrait.jpg).
    EXPECT_NEAR(face.landmarks[1].x, 0.5f, 0.1f);
    EXPECT_LT(face.landmarks[1].y, 0.5f);
    EXPECT_TRUE(face.expressions[static_cast<std::size_t>(Expression::MouthSmileLeft)].has_value());
    EXPECT_GT(r->subject->body->joints[static_cast<std::size_t>(BodyJoint::Nose)].confidence, 0.5f);
    EXPECT_FALSE(r->degraded);
    EXPECT_GE(r->completedTime, r->sourceCaptureTime);

    ASSERT_NE(r->segmentation, nullptr);
    EXPECT_EQ(r->segmentation->size, (Size2D{256, 256}));
    EXPECT_EQ(r->segmentation->format, gpu::PixelFormat::R8);
    EXPECT_NEAR(personFraction(*device_, *r->segmentation), 0.51f, 0.05f);  // M2.3b parity: 50.9%

    const TrackingStatus s = e.status();
    std::printf("rate %.1f Hz, latency %.1f ms, inference %.2f ms\n", s.rateHz, s.latencyMs, s.inferenceMs);
    EXPECT_EQ(s.state, TrackingState::Running);
    EXPECT_GT(s.rateHz, 20.f);
    EXPECT_LT(s.inferenceMs, 30.f);
    EXPECT_TRUE(s.lastError.empty()) << s.lastError;
}

TEST_F(TrackingEngineTest, DisabledPartsAreAbsent) {
    TrackingEngineOptions options;
    options.config.faceEnabled = false;
    options.config.segmentationEnabled = false;
    auto engine = createTrackingEngine(*device_, options);
    ASSERT_TRUE(engine.has_value());
    ITrackingEngine& e = **engine;
    ASSERT_TRUE(feed(e, 180s, [&] { return e.status().state != TrackingState::Loading; }));
    if (e.status().state == TrackingState::Unavailable) GTEST_SKIP() << e.status().lastError;
    ASSERT_TRUE(feed(e, 5s, [&] {
        const auto r = e.latest();
        return r && r->subject && r->subject->body;
    }));
    const auto r = e.latest();
    EXPECT_FALSE(r->subject->face.has_value());
    EXPECT_EQ(r->segmentation, nullptr);

    // configure() turns the face back on.
    e.configure({});
    EXPECT_TRUE(feed(e, 5s, [&] {
        const auto x = e.latest();
        return x && x->subject && x->subject->face && x->segmentation;
    }));
}

// The gesture rules on real landmarks: MediaPipe's hand test images, tracked by
// the engine and fed to the recognizer for a second.
TEST_F(TrackingEngineTest, RecognizesGesturesOnRealHands) {
    auto engine = createTrackingEngine(*device_, {.config = {.faceEnabled = false, .segmentationEnabled = false}});
    ASSERT_TRUE(engine.has_value());
    ITrackingEngine& e = **engine;
    ASSERT_TRUE(feed(e, 180s, [&] { return e.status().state != TrackingState::Loading; }));
    if (e.status().state == TrackingState::Unavailable) GTEST_SKIP() << e.status().lastError;

    const std::map<std::string, std::multiset<std::string>> expected{
        {"thumb_up.jpg", {"builtin.thumbs_up"}},
        // Two right hands (one upside down). Subject holds one hand per side, so one
        // open palm, and the side must not flip between them (no phantom swipe or wave).
        {"right_hands.jpg", {"builtin.open_palm"}},
    };
    for (const auto& [file, gestures] : expected) {
        image_ = loadFrame(device_->device(), std::filesystem::path(DANJI_PARITY_IMAGES) / file);
        ASSERT_NE(image_, nullptr) << file;
        gesture::GestureRecognizer         rec;
        std::multiset<std::string>         begun;
        std::shared_ptr<const TrackingResult> last;
        feed(e, 1500ms, [&] {
            const auto r = e.latest();
            if (r && r != last && r->sourceFrame > (last ? last->sourceFrame : FrameId{})) {
                last = r;
                for (const auto& ev : rec.update(*r)) {
                    if (ev.phase == gesture::GesturePhase::Begin) begun.insert(ev.gesture.value);
                }
            }
            return false;
        });
        EXPECT_EQ(begun, gestures) << file;
    }
}

}  // namespace
}  // namespace danji::tracking
