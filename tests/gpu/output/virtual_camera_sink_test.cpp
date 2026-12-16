// VirtualCameraSink (M4.3) on WARP: nothing is read back until a consumer streams;
// then the frame arrives in the negotiated format (NV12 BT.709 limited, or RGB32
// sRGB), scaled for 720p, at the consumer's rate. The consumer side is the source's
// own TransportReader, connected to the sink's transport by name suffix.
#include <danji/output/virtual_camera_sink.h>

#include "transport_reader.h"

#include <gtest/gtest.h>
#include <windows.h>

#include <chrono>
#include <cmath>
#include <format>
#include <vector>

namespace danji::output {
namespace {

using namespace std::chrono_literals;
namespace tp = vcam::transport;

constexpr float kLinear[3] = {0.5f, 0.2f, 0.1f};

float srgb(float v) { return v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f; }

struct Expected {
    int y, u, v, r, g, b;
};
Expected expected() {
    const float r = srgb(kLinear[0]), g = srgb(kLinear[1]), b = srgb(kLinear[2]);
    const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    return {static_cast<int>(std::lround(16 + 219 * luma)), static_cast<int>(std::lround(128 + 224 * (b - luma) / 1.8556f)),
            static_cast<int>(std::lround(128 + 224 * (r - luma) / 1.5748f)), static_cast<int>(std::lround(255 * r)),
            static_cast<int>(std::lround(255 * g)), static_cast<int>(std::lround(255 * b))};
}

class VirtualCameraSinkTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto device = gpu::GpuDevice::create(
            {.adapter = gpu::AdapterPreference::Warp, .debugLayer = false, .videoSupport = false});
        ASSERT_TRUE(device.has_value()) << device.error().message;
        device_ = std::move(*device);
        suffix_ = std::format(L".sinktest.{}", ::GetCurrentProcessId());
        auto sink = VirtualCameraSink::create(*device_, {.nameSuffix = suffix_});
        ASSERT_TRUE(sink.has_value()) << sink.error().message;
        sink_ = std::move(*sink);
        ASSERT_TRUE(sink_->open({.size = {1920, 1080}, .rate = {60, 1}}).has_value());
        DWORD session = 0;
        ::ProcessIdToSessionId(::GetCurrentProcessId(), &session);
        ASSERT_TRUE(reader_.connect(session, suffix_));

        D3D11_TEXTURE2D_DESC d{};
        d.Width = 1920;
        d.Height = 1080;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        ASSERT_TRUE(SUCCEEDED(device_->device().CreateTexture2D(&d, nullptr, &frame_.texture)));
        ASSERT_TRUE(SUCCEEDED(device_->device().CreateShaderResourceView(frame_.texture.Get(), nullptr, &frame_.srv)));
        ASSERT_TRUE(SUCCEEDED(device_->device().CreateRenderTargetView(frame_.texture.Get(), nullptr, &frame_.rtv)));
        frame_.size = {1920, 1080};
        const float color[4] = {kLinear[0], kLinear[1], kLinear[2], 1.f};
        device_->immediateContext().ClearRenderTargetView(frame_.rtv.Get(), color);
    }

    // One output tick at 60 Hz.
    void tick() {
        info_.outputTime += std::chrono::duration_cast<Duration>(std::chrono::duration<double>(1.0 / 60));
        ++info_.sequence;
        sink_->push(frame_, info_);
        device_->immediateContext().Flush();
        std::this_thread::sleep_for(5ms);  // let WARP finish the copy
    }

    vcam::TransportReader::ReadResult read(const vcam::FrameFormat& f, std::vector<std::byte>& out) {
        const std::size_t row = f.format == tp::PixelFormat::NV12 ? f.width : f.width * 4;
        out.assign(tp::frameBytes(f.format, f.width, f.height), std::byte{0});
        vcam::TransportReader::Frame frame;
        return reader_.readLatest(f, {out.data(), static_cast<std::ptrdiff_t>(row), out.data(), out.size()},
                                  tp::nowUs(), &frame);
    }

    std::unique_ptr<gpu::GpuDevice>    device_;
    std::wstring                       suffix_;
    std::unique_ptr<VirtualCameraSink> sink_;
    vcam::TransportReader              reader_;
    gpu::GpuFrame                      frame_;
    OutputFrameInfo                    info_{.outputTime = Clock::now()};
};

TEST_F(VirtualCameraSinkTest, ReadsNothingBackWithoutAConsumer) {
    for (int i = 0; i < 5; ++i) tick();
    EXPECT_FALSE(sink_->connected());
    EXPECT_EQ(sink_->status().published, 0U);
    EXPECT_TRUE(reader_.producerAlive(tp::nowUs()));  // the heartbeat still runs
}

TEST_F(VirtualCameraSinkTest, DeliversNv12At1080p60) {
    const vcam::FrameFormat f{tp::PixelFormat::NV12, 1920, 1080, 60, 1};
    reader_.announce(f, true, tp::nowUs());
    for (int i = 0; i < 12; ++i) tick();
    EXPECT_TRUE(sink_->connected());
    const auto status = sink_->status();
    EXPECT_TRUE(status.streaming);
    EXPECT_GE(status.published, 8U);  // one per tick, minus the readback delay
    std::vector<std::byte> out;
    ASSERT_EQ(read(f, out), vcam::TransportReader::ReadResult::Ok);
    const Expected e = expected();
    const auto at = [&](std::size_t i) { return static_cast<int>(out[i]); };
    EXPECT_NEAR(at(1920 * 540 + 960), e.y, 1);
    EXPECT_NEAR(at(0), e.y, 1);
    const std::size_t uv = 1920 * 1080 + 1920 * 270 + 960;
    EXPECT_NEAR(at(uv), e.u, 1);
    EXPECT_NEAR(at(uv + 1), e.v, 1);
}

TEST_F(VirtualCameraSinkTest, DeliversRgb32At720p30EveryOtherTick) {
    const vcam::FrameFormat f{tp::PixelFormat::RGB32, 1280, 720, 30, 1};
    reader_.announce(f, true, tp::nowUs());
    for (int i = 0; i < 21; ++i) tick();
    const auto published = sink_->status().published;
    EXPECT_GE(published, 8U);
    EXPECT_LE(published, 11U);  // 30 of 60 fps
    std::vector<std::byte> out;
    ASSERT_EQ(read(f, out), vcam::TransportReader::ReadResult::Ok);
    const Expected    e = expected();
    const std::size_t px = (1280 * 360 + 640) * 4;  // BGRA
    EXPECT_NEAR(static_cast<int>(out[px + 0]), e.b, 1);
    EXPECT_NEAR(static_cast<int>(out[px + 1]), e.g, 1);
    EXPECT_NEAR(static_cast<int>(out[px + 2]), e.r, 1);
}

TEST_F(VirtualCameraSinkTest, FollowsAFormatSwitchAndStopsWhenTheConsumerStops) {
    reader_.announce({tp::PixelFormat::NV12, 1920, 1080, 60, 1}, true, tp::nowUs());
    for (int i = 0; i < 6; ++i) tick();
    const vcam::FrameFormat f720{tp::PixelFormat::NV12, 1280, 720, 30, 1};
    reader_.announce(f720, true, tp::nowUs());
    for (int i = 0; i < 8; ++i) tick();
    std::vector<std::byte> out;
    ASSERT_EQ(read(f720, out), vcam::TransportReader::ReadResult::Ok);
    EXPECT_NEAR(static_cast<int>(out[1280 * 360 + 640]), expected().y, 1);

    reader_.announce(f720, false, tp::nowUs());
    tick();
    const auto published = sink_->status().published;
    for (int i = 0; i < 5; ++i) tick();
    EXPECT_EQ(sink_->status().published, published);
    EXPECT_FALSE(sink_->connected());
}

TEST_F(VirtualCameraSinkTest, ASecondDanjiCamIsRefused) {
    auto second = VirtualCameraSink::create(*device_, {.nameSuffix = suffix_});
    ASSERT_FALSE(second.has_value());
    EXPECT_EQ(second.error().code, ErrorCode::DeviceBusy);
}

}  // namespace
}  // namespace danji::output
