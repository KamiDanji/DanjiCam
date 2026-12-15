// ColorConverter on WARP: scaling maths, NV12 -> linear RGB, linear RGB -> NV12, pool views.
#include <danji/gpu/color_converter.h>
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>

#include <gtest/gtest.h>

#include <DirectXPackedVector.h>

#include <array>
#include <cstdint>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace danji::gpu {
namespace {

TEST(ScaleRectTest, FillCropsTheLongerSide) {
    // 4096x2160 (1.896) into 1920x1080 (1.778): crop the sides.
    const UvRect r = scaleRect({4096, 2160}, {1920, 1080}, ScaleMode::Fill);
    EXPECT_NEAR(r.scaleX, (1920.0 / 1080) / (4096.0 / 2160), 1e-6);
    EXPECT_FLOAT_EQ(r.scaleY, 1.f);
    EXPECT_NEAR(r.offsetX, (1 - r.scaleX) / 2, 1e-6);
    EXPECT_FLOAT_EQ(r.offsetY, 0.f);
    // 4:3 into 16:9: crop top and bottom.
    const UvRect t = scaleRect({640, 480}, {1920, 1080}, ScaleMode::Fill);
    EXPECT_FLOAT_EQ(t.scaleX, 1.f);
    EXPECT_NEAR(t.scaleY, 0.75, 1e-6);
}

TEST(ScaleRectTest, FitAddsBarsAndSameAspectIsIdentity) {
    const UvRect r = scaleRect({640, 480}, {1920, 1080}, ScaleMode::Fit);
    EXPECT_NEAR(r.scaleX, (1920.0 / 1080) / (640.0 / 480), 1e-6);  // > 1: bars at the sides
    EXPECT_LT(r.offsetX, 0.f);
    EXPECT_EQ(scaleRect({3840, 2160}, {1920, 1080}, ScaleMode::Fill), UvRect{});
    EXPECT_EQ(scaleRect({3840, 2160}, {1920, 1080}, ScaleMode::Fit), UvRect{});
    EXPECT_EQ(scaleRect({0, 0}, {1920, 1080}, ScaleMode::Fit), UvRect{});
}

class ColorConverterTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto created = GpuDevice::create({.adapter = AdapterPreference::Warp, .debugLayer = false, .videoSupport = false});
        ASSERT_TRUE(created.has_value()) << created.error().message;
        device_ = std::move(*created);
        auto converter = ColorConverter::create(device_->device());
        ASSERT_TRUE(converter.has_value()) << converter.error().message;
        converter_ = std::move(*converter);
        pool_ = std::make_unique<TexturePool>(device_->device(), 4);
    }

    // A uniform NV12 frame with pool-created plane views.
    std::shared_ptr<GpuFrame> nv12(Size2D size, std::uint8_t y, std::uint8_t u, std::uint8_t v) {
        auto frame = pool_->acquire({size, PixelFormat::NV12}, FrameId{1}, Clock::now());
        EXPECT_TRUE(frame.has_value());
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size.width) * size.height * 3 / 2, y);
        for (std::size_t i = static_cast<std::size_t>(size.width) * size.height; i < bytes.size(); i += 2) {
            bytes[i] = u;
            bytes[i + 1] = v;
        }
        device_->immediateContext().UpdateSubresource((*frame)->texture.Get(), 0, nullptr, bytes.data(), size.width, 0);
        return *frame;
    }

    std::vector<std::uint8_t> readback(ID3D11Texture2D* texture) {
        D3D11_TEXTURE2D_DESC desc{};
        texture->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> staging;
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateTexture2D(&desc, nullptr, &staging));
        auto& ctx = device_->immediateContext();
        ctx.CopyResource(staging.Get(), texture);
        D3D11_MAPPED_SUBRESOURCE m{};
        EXPECT_HRESULT_SUCCEEDED(ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m));
        const bool planar = desc.Format == DXGI_FORMAT_NV12;
        const std::size_t rowBytes = planar ? desc.Width : desc.Width * (desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4);
        const std::size_t rows = planar ? desc.Height * 3 / 2 : desc.Height;
        std::vector<std::uint8_t> out(rowBytes * rows);
        for (std::size_t r = 0; r < rows; ++r) {
            std::memcpy(out.data() + r * rowBytes, static_cast<const std::uint8_t*>(m.pData) + r * m.RowPitch, rowBytes);
        }
        ctx.Unmap(staging.Get(), 0);
        return out;
    }

    static std::array<float, 4> pixel16f(const std::vector<std::uint8_t>& data, std::size_t index) {
        std::array<float, 4> px{};
        const auto* halves = reinterpret_cast<const DirectX::PackedVector::HALF*>(data.data()) + index * 4;
        for (int c = 0; c < 4; ++c) px[c] = DirectX::PackedVector::XMConvertHalfToFloat(halves[c]);
        return px;
    }

    std::array<float, 4> convertUniform(std::uint8_t y, std::uint8_t u, std::uint8_t v, YuvMatrix matrix, bool fullRange) {
        const Size2D size{64, 32};
        auto src = nv12(size, y, u, v);
        auto dst = pool_->acquire({size, PixelFormat::RGBA16F}, FrameId{1}, Clock::now());
        EXPECT_TRUE(dst.has_value());
        converter_->nv12ToRgb(device_->immediateContext(), src->srv.Get(), src->srvUV.Get(), size, matrix, fullRange,
                              (*dst)->rtv.Get(), size, ScaleMode::Fill);
        return pixel16f(readback((*dst)->texture.Get()), 16 * 64 + 20);
    }

    std::unique_ptr<GpuDevice>      device_;
    std::unique_ptr<ColorConverter> converter_;
    std::unique_ptr<TexturePool>    pool_;
};

TEST_F(ColorConverterTest, PoolCreatesPlaneViewsForNv12) {
    auto frame = nv12({64, 32}, 16, 128, 128);
    EXPECT_NE(frame->srv, nullptr);
    EXPECT_NE(frame->srvUV, nullptr);
    EXPECT_NE(frame->rtv, nullptr);
    EXPECT_NE(frame->rtvUV, nullptr);
    auto rgb = pool_->acquire({{64, 32}, PixelFormat::RGBA16F}, FrameId{1}, Clock::now());
    ASSERT_TRUE(rgb.has_value());
    EXPECT_NE((*rgb)->srv, nullptr);
    EXPECT_NE((*rgb)->rtv, nullptr);
    EXPECT_EQ((*rgb)->srvUV, nullptr);
    auto srvOnly = pool_->acquire({{64, 32}, PixelFormat::RGBA16F, D3D11_BIND_SHADER_RESOURCE}, FrameId{1}, Clock::now());
    ASSERT_TRUE(srvOnly.has_value());
    EXPECT_EQ((*srvOnly)->rtv, nullptr);
}

TEST_F(ColorConverterTest, LimitedRangeWhiteBlackAndRedDecodeToLinear) {
    const auto white = convertUniform(235, 128, 128, YuvMatrix::BT709, false);
    const auto black = convertUniform(16, 128, 128, YuvMatrix::BT709, false);
    // BT.709 limited-range red: Y 63, Cb 102, Cr 240.
    const auto red = convertUniform(63, 102, 240, YuvMatrix::BT709, false);
    for (int c = 0; c < 3; ++c) {
        EXPECT_NEAR(white[c], 1.0f, 0.01f);
        EXPECT_NEAR(black[c], 0.0f, 0.01f);
    }
    EXPECT_NEAR(red[0], 1.0f, 0.02f);
    EXPECT_NEAR(red[1], 0.0f, 0.02f);
    EXPECT_NEAR(red[2], 0.0f, 0.02f);
    EXPECT_FLOAT_EQ(white[3], 1.0f);
}

TEST_F(ColorConverterTest, FullRangeAndBt601AreHonoured) {
    const auto fullWhite = convertUniform(255, 128, 128, YuvMatrix::BT601, true);
    EXPECT_NEAR(fullWhite[0], 1.0f, 0.01f);
    // Full-range Y 128 is sRGB 128/255; a limited-range decode would give a different value.
    const auto grey = convertUniform(128, 128, 128, YuvMatrix::BT601, true);
    EXPECT_NEAR(grey[1], 0.2158f, 0.01f);  // sRGB 128/255 -> linear
    // BT.601 full-range red (JPEG): Y 76, Cb 85, Cr 255.
    const auto red = convertUniform(76, 85, 255, YuvMatrix::BT601, true);
    EXPECT_NEAR(red[0], 1.0f, 0.02f);
    EXPECT_NEAR(red[1], 0.0f, 0.02f);
}

TEST_F(ColorConverterTest, LinearRgbEncodesToBt709LimitedNv12) {
    const Size2D size{64, 32};
    auto white = nv12(size, 235, 128, 128);
    auto rgb = pool_->acquire({size, PixelFormat::RGBA16F}, FrameId{1}, Clock::now());
    ASSERT_TRUE(rgb.has_value());
    auto& ctx = device_->immediateContext();
    converter_->nv12ToRgb(ctx, white->srv.Get(), white->srvUV.Get(), size, YuvMatrix::BT709, false, (*rgb)->rtv.Get(),
                          size, ScaleMode::Fill);
    auto out = pool_->acquire({size, PixelFormat::NV12}, FrameId{1}, Clock::now());
    ASSERT_TRUE(out.has_value());
    converter_->rgbToNv12(ctx, (*rgb)->srv.Get(), (*out)->rtv.Get(), (*out)->rtvUV.Get(), size);
    const auto bytes = readback((*out)->texture.Get());
    EXPECT_NEAR(bytes[10 * 64 + 10], 235, 1);
    const std::size_t uv = 64 * 32 + 4 * 64 + 10;
    EXPECT_NEAR(bytes[uv], 128, 1);
    EXPECT_NEAR(bytes[uv + 1], 128, 1);
}

TEST_F(ColorConverterTest, UnavailableFrameIsDarkWithALighterIcon) {
    const Size2D size{320, 180};
    auto dst = pool_->acquire({size, PixelFormat::RGBA16F}, FrameId{1}, Clock::now());
    ASSERT_TRUE(dst.has_value());
    converter_->drawUnavailable(device_->immediateContext(), (*dst)->rtv.Get(), size);
    const auto data = readback((*dst)->texture.Get());
    float darkest = 1.f, brightest = 0.f;
    for (std::size_t i = 0; i < static_cast<std::size_t>(size.width) * size.height; ++i) {
        const float g = pixel16f(data, i)[1];
        darkest = std::min(darkest, g);
        brightest = std::max(brightest, g);
    }
    EXPECT_LT(darkest, 0.03f);
    EXPECT_GT(brightest, 0.1f);   // the icon is visible
    EXPECT_LT(brightest, 0.25f);  // but subdued
}

}  // namespace
}  // namespace danji::gpu
