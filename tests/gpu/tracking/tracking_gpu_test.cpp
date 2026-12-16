// Tracking on WARP: the preprocessing shader, and every model of set A on the CPU provider.
#include "inference_runtime.h"
#include "matte.h"
#include "preprocess.h"

#include <danji/gpu/gpu_device.h>

#include <gtest/gtest.h>

#include <DirectXPackedVector.h>

#include <cmath>
#include <filesystem>
#include <numbers>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace danji::tracking::detail {
namespace {

std::filesystem::path modelsDir() {
    wchar_t path[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(path).parent_path() / "models";
}

float srgb(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.f / 2.4f) - 0.055f; }

class PreprocessTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto created = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp, .videoSupport = false});
        ASSERT_TRUE(created.has_value()) << created.error().message;
        device_ = std::move(*created);
        auto pre = Preprocessor::create(device_->device());
        ASSERT_TRUE(pre.has_value()) << pre.error().message;
        pre_ = std::move(*pre);
    }

    // RGBA16F source whose left half is `left` and right half `right` (linear light).
    ComPtr<ID3D11ShaderResourceView> source(Size2D size, std::array<float, 3> left, std::array<float, 3> right) {
        using DirectX::PackedVector::XMConvertFloatToHalf;
        std::vector<std::uint16_t> px(static_cast<std::size_t>(size.width) * size.height * 4);
        for (std::uint32_t y = 0; y < size.height; ++y) {
            for (std::uint32_t x = 0; x < size.width; ++x) {
                const auto& c = x < size.width / 2 ? left : right;
                auto* p = &px[(static_cast<std::size_t>(y) * size.width + x) * 4];
                for (int i = 0; i < 3; ++i) p[i] = XMConvertFloatToHalf(c[i]);
                p[3] = XMConvertFloatToHalf(1.f);
            }
        }
        D3D11_TEXTURE2D_DESC d{size.width, size.height, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, {1, 0},
                               D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
        const D3D11_SUBRESOURCE_DATA init{px.data(), size.width * 8, 0};
        ComPtr<ID3D11Texture2D>          tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateTexture2D(&d, &init, &tex));
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateShaderResourceView(tex.Get(), nullptr, &srv));
        return srv;
    }

    // Runs the shader into a fresh tensor texture and reads it back as NHWC floats.
    std::vector<float> run(ID3D11ShaderResourceView& src, Size2D srcSize, const Roi& roi, Normalization norm,
                           Size2D tensor) {
        const std::size_t elements = static_cast<std::size_t>(tensor.width) * tensor.height * 3;
        const std::uint32_t rows = tensorTextureRows(elements);
        D3D11_TEXTURE2D_DESC d{kTensorRowFloats, rows, 1, 1, DXGI_FORMAT_R32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT,
                               D3D11_BIND_UNORDERED_ACCESS, 0, 0};
        ComPtr<ID3D11Texture2D>           tex;
        ComPtr<ID3D11UnorderedAccessView> uav;
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateTexture2D(&d, nullptr, &tex));
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateUnorderedAccessView(tex.Get(), nullptr, &uav));
        auto& ctx = device_->immediateContext();
        pre_->run(ctx, src, srcSize, roi, norm, *uav.Get(), tensor);
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateTexture2D(&d, nullptr, &staging));
        ctx.CopyResource(staging.Get(), tex.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        EXPECT_HRESULT_SUCCEEDED(ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m));
        std::vector<float> out(elements);
        for (std::size_t i = 0; i < elements; ++i) {
            out[i] = static_cast<const float*>(
                static_cast<const void*>(static_cast<const std::byte*>(m.pData) + (i / kTensorRowFloats) * m.RowPitch))
                [i % kTensorRowFloats];
        }
        ctx.Unmap(staging.Get(), 0);
        return out;
    }

    static std::array<float, 3> at(const std::vector<float>& t, Size2D size, std::uint32_t x, std::uint32_t y) {
        const std::size_t i = (static_cast<std::size_t>(y) * size.width + x) * 3;
        return {t[i], t[i + 1], t[i + 2]};
    }

    std::unique_ptr<gpu::GpuDevice> device_;
    std::unique_ptr<Preprocessor>   pre_;
};

TEST_F(PreprocessTest, WritesSrgbNormalizedNhwc) {
    const Size2D src{64, 32}, tensor{8, 4};
    const std::array<float, 3> a{0.2f, 0.5f, 0.05f}, b{1.f, 0.f, 0.7f};
    auto srv = source(src, a, b);
    const Roi roi{.centerX = 32, .centerY = 16, .width = 64, .height = 32};
    const auto t = run(*srv.Get(), src, roi, kMinusOneToOne, tensor);
    for (int c = 0; c < 3; ++c) {
        EXPECT_NEAR(at(t, tensor, 1, 2)[c], srgb(a[c]) * 2 - 1, 2e-3) << c;
        EXPECT_NEAR(at(t, tensor, 6, 1)[c], srgb(b[c]) * 2 - 1, 2e-3) << c;
    }
}

TEST_F(PreprocessTest, RotationAndLetterboxing) {
    const Size2D src{64, 32}, tensor{8, 8};
    const std::array<float, 3> a{1.f, 1.f, 1.f}, b{0.f, 0.f, 0.f};
    auto srv = source(src, a, b);
    // Square model, whole 2:1 frame: rows outside the image read the black border.
    const auto boxed = run(*srv.Get(), src, fullFrameRoi(src, 1.f), kZeroToOne, tensor);
    EXPECT_NEAR(at(boxed, tensor, 1, 0)[0], 0.f, 1e-3);      // bar
    EXPECT_NEAR(at(boxed, tensor, 1, 4)[0], 1.f, 1e-3);      // image, white half
    EXPECT_NEAR(at(boxed, tensor, 6, 4)[0], 0.f, 1e-3);      // image, black half
    // Rotated by 180 degrees: white appears on the right.
    Roi turned{.centerX = 32, .centerY = 16, .width = 64, .height = 32, .rotation = std::numbers::pi_v<float>};
    const auto flipped = run(*srv.Get(), src, turned, kZeroToOne, tensor);
    EXPECT_NEAR(at(flipped, tensor, 1, 4)[0], 0.f, 1e-3);
    EXPECT_NEAR(at(flipped, tensor, 6, 4)[0], 1.f, 1e-3);
}

// The matte is 1 - softmax(background) per segmenter pixel, read from the tensor layout.
TEST_F(PreprocessTest, MatteIsOneMinusBackgroundProbability) {
    const Size2D size{8, 4};
    std::vector<float> logits(static_cast<std::size_t>(size.width) * size.height * kSegmenterClasses, 0.f);
    auto pixel = [&](std::uint32_t x, std::uint32_t y) {
        return &logits[(static_cast<std::size_t>(y) * size.width + x) * kSegmenterClasses];
    };
    pixel(1, 0)[0] = 10.f;                       // confident background
    pixel(2, 1)[4] = 10.f;                       // confident clothes
    pixel(7, 3)[0] = 1.f, pixel(7, 3)[3] = 1.f;  // tie between background and face
    std::vector<float> padded(static_cast<std::size_t>(tensorTextureRows(logits.size())) * kTensorRowFloats);
    std::ranges::copy(logits, padded.begin());
    D3D11_TEXTURE2D_DESC td{kTensorRowFloats, tensorTextureRows(logits.size()), 1, 1, DXGI_FORMAT_R32_FLOAT, {1, 0},
                            D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    const D3D11_SUBRESOURCE_DATA init{padded.data(), kTensorRowFloats * sizeof(float), 0};
    auto& dev = device_->device();
    ComPtr<ID3D11Texture2D>          tensor, target, staging;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11RenderTargetView>   rtv;
    ASSERT_HRESULT_SUCCEEDED(dev.CreateTexture2D(&td, &init, &tensor));
    ASSERT_HRESULT_SUCCEEDED(dev.CreateShaderResourceView(tensor.Get(), nullptr, &srv));
    D3D11_TEXTURE2D_DESC md{size.width, size.height, 1, 1, DXGI_FORMAT_R8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT,
                            D3D11_BIND_RENDER_TARGET, 0, 0};
    ASSERT_HRESULT_SUCCEEDED(dev.CreateTexture2D(&md, nullptr, &target));
    ASSERT_HRESULT_SUCCEEDED(dev.CreateRenderTargetView(target.Get(), nullptr, &rtv));
    auto matte = MatteRenderer::create(dev);
    ASSERT_TRUE(matte.has_value()) << matte.error().message;
    auto& ctx = device_->immediateContext();
    (*matte)->render(ctx, *srv.Get(), *rtv.Get(), size);
    md.Usage = D3D11_USAGE_STAGING, md.BindFlags = 0, md.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ASSERT_HRESULT_SUCCEEDED(dev.CreateTexture2D(&md, nullptr, &staging));
    ctx.CopyResource(staging.Get(), target.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    ASSERT_HRESULT_SUCCEEDED(ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m));
    auto at = [&](std::uint32_t x, std::uint32_t y) {
        return static_cast<int>(static_cast<const std::uint8_t*>(m.pData)[y * m.RowPitch + x]);
    };
    auto expect = [](float pBackground) { return static_cast<int>(std::lround((1.f - pBackground) * 255.f)); };
    EXPECT_NEAR(at(0, 0), expect(1.f / 6.f), 1);  // all logits equal
    EXPECT_NEAR(at(1, 0), expect(1.f / (1.f + 5.f * std::exp(-10.f))), 1);
    EXPECT_NEAR(at(2, 1), expect(1.f / (1.f + std::exp(10.f) + 4.f)), 1);
    const float e = std::exp(1.f);
    EXPECT_NEAR(at(7, 3), expect(e / (2.f * e + 4.f)), 1);
    ctx.Unmap(staging.Get(), 0);
}

// Every model of set A loads with CPU fallback rules intact and runs on the CPU provider.
TEST(InferenceCpuTest, ModelSetALoadsAndRuns) {
    auto created = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::Warp, .videoSupport = false});
    ASSERT_TRUE(created.has_value()) << created.error().message;
    auto runtime = InferenceRuntime::create(**created, {.preference = {Provider::Cpu}});
    ASSERT_TRUE(runtime.has_value()) << runtime.error().message;
    EXPECT_EQ((*runtime)->provider(), Provider::Cpu);

    struct Expect {
        const char*  file;
        Size2D       input;  // {} for non-image input
        std::size_t  outputs;
    };
    for (const Expect& e : {Expect{"pose_detector.onnx", {224, 224}, 2}, Expect{"pose_landmarks.onnx", {256, 256}, 5},
                            Expect{"face_detector.onnx", {128, 128}, 2}, Expect{"face_landmarks.onnx", {256, 256}, 3},
                            Expect{"face_blendshapes.onnx", {}, 1}, Expect{"hand_detector.onnx", {192, 192}, 2},
                            Expect{"hand_landmarks.onnx", {224, 224}, 4},
                            Expect{"selfie_multiclass.onnx", {256, 256}, 1}}) {
        SCOPED_TRACE(e.file);
        auto model = InferenceModel::load(**runtime, modelsDir() / e.file);
        ASSERT_TRUE(model.has_value()) << model.error().message;
        auto& m = **model;
        EXPECT_EQ(m.inputSize(), e.input);
        EXPECT_EQ(m.isImageInput(), e.input.width != 0);
        EXPECT_EQ(m.inputUav(), nullptr);
        ASSERT_EQ(m.outputs().size(), e.outputs);
        // Varied: a constant input has zero variance, which the blendshape model normalizes to NaN.
        std::vector<float> in(m.input().elements);
        for (std::size_t i = 0; i < in.size(); ++i) in[i] = 0.5f + 0.4f * std::sin(static_cast<float>(i) * 0.37f);
        ASSERT_TRUE(m.runHost(in).has_value());
        for (std::size_t i = 0; i < e.outputs; ++i) {
            const auto out = m.output(i);
            ASSERT_EQ(out.size(), m.outputs()[i].elements);
            for (const float v : out) ASSERT_TRUE(std::isfinite(v));
        }
        EXPECT_FALSE(m.runHost(std::vector<float>(3)).has_value());  // wrong size
        EXPECT_FALSE(m.run(1).has_value());                         // no GPU input on CPU
    }
}

}  // namespace
}  // namespace danji::tracking::detail
