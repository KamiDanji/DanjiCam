// Inference on the real GPU (TensorRT-RTX, DirectML): the D3D11 -> provider interop
// gives the same outputs as feeding the same tensor from the CPU (P5b), with CPU
// fallback disabled. Skips a provider that is not available.
#include "inference_runtime.h"
#include "matte.h"
#include "preprocess.h"

#include <danji/gpu/gpu_device.h>

#include <gtest/gtest.h>

#include <DirectXPackedVector.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace danji::tracking::detail {
namespace {

std::filesystem::path modelsDir() {
    wchar_t path[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::filesystem::path(path).parent_path() / "models";
}

class InferenceGpuTest : public ::testing::TestWithParam<Provider> {
protected:
    void SetUp() override {
        auto created = gpu::GpuDevice::create({.adapter = gpu::AdapterPreference::HighPerformance});
        if (!created) GTEST_SKIP() << "no hardware GPU: " << created.error().message;
        device_ = std::move(*created);
        auto runtime = InferenceRuntime::create(*device_, {.preference = {GetParam()}});
        if (!runtime) GTEST_SKIP() << providerName(GetParam()) << " unavailable: " << runtime.error().message;
        runtime_ = std::move(*runtime);
        auto pre = Preprocessor::create(device_->device());
        ASSERT_TRUE(pre.has_value()) << pre.error().message;
        pre_ = std::move(*pre);
    }

    // A 1920x1080 RGBA16F frame with gradients and texture, like a camera image.
    ComPtr<ID3D11ShaderResourceView> frame() {
        using DirectX::PackedVector::XMConvertFloatToHalf;
        constexpr std::uint32_t w = 1920, h = 1080;
        std::vector<std::uint16_t> px(static_cast<std::size_t>(w) * h * 4);
        for (std::uint32_t y = 0; y < h; ++y) {
            for (std::uint32_t x = 0; x < w; ++x) {
                auto* p = &px[(static_cast<std::size_t>(y) * w + x) * 4];
                p[0] = XMConvertFloatToHalf(static_cast<float>(x) / w);
                p[1] = XMConvertFloatToHalf(static_cast<float>(y) / h);
                p[2] = XMConvertFloatToHalf(static_cast<float>((x ^ y) & 0xFF) / 255.f);
                p[3] = XMConvertFloatToHalf(1.f);
            }
        }
        D3D11_TEXTURE2D_DESC d{w, h, 1, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, {1, 0}, D3D11_USAGE_IMMUTABLE,
                               D3D11_BIND_SHADER_RESOURCE, 0, 0};
        const D3D11_SUBRESOURCE_DATA init{px.data(), w * 8, 0};
        ComPtr<ID3D11Texture2D>          tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateTexture2D(&d, &init, &tex));
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateShaderResourceView(tex.Get(), nullptr, &srv));
        return srv;
    }

    // Test-only readback of the model's input texture (the product never does this).
    std::vector<float> readInput(InferenceModel& m) {
        ComPtr<ID3D11Resource> res;
        m.inputUav()->GetResource(&res);
        ComPtr<ID3D11Texture2D> tex;
        EXPECT_HRESULT_SUCCEEDED(res.As(&tex));
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        d.MiscFlags = 0;
        ComPtr<ID3D11Texture2D> staging;
        EXPECT_HRESULT_SUCCEEDED(device_->device().CreateTexture2D(&d, nullptr, &staging));
        auto& ctx = device_->immediateContext();
        ctx.CopyResource(staging.Get(), tex.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        EXPECT_HRESULT_SUCCEEDED(ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
        std::vector<float> out(m.input().elements);
        for (std::size_t i = 0; i < out.size(); ++i) {
            const auto* row = static_cast<const std::byte*>(mapped.pData) + (i / kTensorRowFloats) * mapped.RowPitch;
            out[i] = reinterpret_cast<const float*>(row)[i % kTensorRowFloats];
        }
        ctx.Unmap(staging.Get(), 0);
        return out;
    }

    std::unique_ptr<gpu::GpuDevice>   device_;
    std::unique_ptr<InferenceRuntime> runtime_;
    std::unique_ptr<Preprocessor>     pre_;
};

TEST_P(InferenceGpuTest, InteropMatchesHostInputForEveryImageModel) {
    auto src = frame();
    auto& ctx = device_->immediateContext();
    for (const char* file : {"pose_detector.onnx", "pose_landmarks.onnx", "face_detector.onnx", "face_landmarks.onnx",
                             "hand_detector.onnx", "hand_landmarks.onnx", "selfie_multiclass.onnx"}) {
        SCOPED_TRACE(file);
        const auto t0 = std::chrono::steady_clock::now();
        auto model = InferenceModel::load(*runtime_, modelsDir() / file);
        ASSERT_TRUE(model.has_value()) << model.error().message;
        const auto loadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        auto& m = **model;
        ASSERT_NE(m.inputUav(), nullptr);

        const Roi roi{.centerX = 900, .centerY = 500, .width = 600, .height = 600, .rotation = 0.3f};
        pre_->run(ctx, *src.Get(), {1920, 1080}, roi, kZeroToOne, *m.inputUav(), m.inputSize());
        const std::uint64_t fence = runtime_->signalInputs(ctx);
        ASSERT_GT(fence, 0u);
        ASSERT_TRUE(m.run(fence).has_value());
        std::vector<std::vector<float>> viaGpu;
        for (std::size_t i = 0; i < m.outputs().size(); ++i) viaGpu.emplace_back(m.output(i).begin(), m.output(i).end());

        const auto input = readInput(m);
        ASSERT_TRUE(m.runHost(input).has_value());
        double maxDiff = 0, maxAbs = 0;
        for (std::size_t i = 0; i < viaGpu.size(); ++i) {
            const auto host = m.output(i);
            for (std::size_t k = 0; k < host.size(); ++k) {
                maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(viaGpu[i][k] - host[k])));
                maxAbs = std::max(maxAbs, static_cast<double>(std::fabs(host[k])));
            }
        }
        EXPECT_LE(maxDiff, 1e-3 * std::max(1.0, maxAbs));

        // Steady-state latency through the interop path.
        std::vector<double> ms;
        for (int n = 0; n < 60; ++n) {
            const auto s = std::chrono::steady_clock::now();
            pre_->run(ctx, *src.Get(), {1920, 1080}, roi, kZeroToOne, *m.inputUav(), m.inputSize());
            ASSERT_TRUE(m.run(runtime_->signalInputs(ctx)).has_value());
            ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s).count());
        }
        std::ranges::sort(ms);
        std::printf("  %-6s %-24s load %6.0f ms  run p50 %.2f ms  p95 %.2f ms  |diff| %.2g\n",
                    providerName(GetParam()), file, loadMs, ms[ms.size() / 2], ms[ms.size() * 95 / 100], maxDiff);
    }
}

// Renders the matte from `tensor` into an R8 target and reads it back (test only).
std::vector<std::uint8_t> renderMatte(gpu::GpuDevice& device, MatteRenderer& matte, ID3D11ShaderResourceView& tensor) {
    auto&                D = device.device();
    auto&                ctx = device.immediateContext();
    D3D11_TEXTURE2D_DESC md{kSegmenterInput.width, kSegmenterInput.height, 1, 1, DXGI_FORMAT_R8_UNORM, {1, 0},
                            D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    ComPtr<ID3D11Texture2D>        target, staging;
    ComPtr<ID3D11RenderTargetView> rtv;
    EXPECT_HRESULT_SUCCEEDED(D.CreateTexture2D(&md, nullptr, &target));
    EXPECT_HRESULT_SUCCEEDED(D.CreateRenderTargetView(target.Get(), nullptr, &rtv));
    matte.render(ctx, tensor, *rtv.Get(), kSegmenterInput);
    md.Usage = D3D11_USAGE_STAGING, md.BindFlags = 0, md.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    EXPECT_HRESULT_SUCCEEDED(D.CreateTexture2D(&md, nullptr, &staging));
    ctx.CopyResource(staging.Get(), target.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    EXPECT_HRESULT_SUCCEEDED(ctx.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m));
    std::vector<std::uint8_t> out(static_cast<std::size_t>(kSegmenterInput.width) * kSegmenterInput.height);
    for (std::uint32_t y = 0; y < kSegmenterInput.height; ++y) {
        std::memcpy(&out[y * kSegmenterInput.width], static_cast<const std::byte*>(m.pData) + y * m.RowPitch,
                    kSegmenterInput.width);
    }
    ctx.Unmap(staging.Get(), 0);
    return out;
}

// The segmenter's logits stay on the GPU (double-buffered, output fence) and give
// the same matte as the same logits brought back to the CPU and uploaded.
TEST_P(InferenceGpuTest, SegmentationStaysOnTheGpuAndMatchesTheCpuPath) {
    auto  src = frame();
    auto& ctx = device_->immediateContext();
    auto  onGpu = InferenceModel::load(*runtime_, modelsDir() / "selfie_multiclass.onnx", {.gpuOutputs = {0}});
    auto  onCpu = InferenceModel::load(*runtime_, modelsDir() / "selfie_multiclass.onnx");
    ASSERT_TRUE(onGpu.has_value()) << onGpu.error().message;
    ASSERT_TRUE(onCpu.has_value()) << onCpu.error().message;
    EXPECT_TRUE((*onGpu)->output(0).empty());
    EXPECT_EQ((*onGpu)->gpuOutput(0).srv, nullptr);  // nothing before the first run
    auto matte = MatteRenderer::create(device_->device());
    ASSERT_TRUE(matte.has_value());

    const Roi roi{.centerX = 960, .centerY = 540, .width = 1920, .height = 1080};
    std::array<ID3D11ShaderResourceView*, 2> slots{};
    for (int run = 0; run < 2; ++run) {
        pre_->run(ctx, *src.Get(), {1920, 1080}, roi, kMinusOneToOne, *(*onGpu)->inputUav(), kSegmenterInput);
        pre_->run(ctx, *src.Get(), {1920, 1080}, roi, kMinusOneToOne, *(*onCpu)->inputUav(), kSegmenterInput);
        const std::uint64_t fence = runtime_->signalInputs(ctx);
        ASSERT_TRUE((*onGpu)->run(fence).has_value());
        ASSERT_TRUE((*onCpu)->run(fence).has_value());
        const GpuTensorView view = (*onGpu)->gpuOutput(0);
        ASSERT_NE(view.srv, nullptr);
        ASSERT_GT(view.fence, 0u);
        slots[static_cast<std::size_t>(run)] = view.srv;

        runtime_->waitForOutputs(ctx, view.fence);
        const auto viaGpu = renderMatte(*device_, **matte, *view.srv);
        const auto logits = (*onCpu)->output(0);
        std::vector<float> padded(static_cast<std::size_t>(tensorTextureRows(logits.size())) * kTensorRowFloats);
        std::ranges::copy(logits, padded.begin());
        D3D11_TEXTURE2D_DESC td{kTensorRowFloats, tensorTextureRows(logits.size()), 1, 1, DXGI_FORMAT_R32_FLOAT,
                                {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
        const D3D11_SUBRESOURCE_DATA init{padded.data(), kTensorRowFloats * sizeof(float), 0};
        ComPtr<ID3D11Texture2D>          upload;
        ComPtr<ID3D11ShaderResourceView> uploadSrv;
        ASSERT_HRESULT_SUCCEEDED(device_->device().CreateTexture2D(&td, &init, &upload));
        ASSERT_HRESULT_SUCCEEDED(device_->device().CreateShaderResourceView(upload.Get(), nullptr, &uploadSrv));
        const auto viaCpu = renderMatte(*device_, **matte, *uploadSrv.Get());
        int maxDiff = 0;
        for (std::size_t i = 0; i < viaGpu.size(); ++i) {
            maxDiff = std::max(maxDiff, std::abs(static_cast<int>(viaGpu[i]) - static_cast<int>(viaCpu[i])));
        }
        EXPECT_LE(maxDiff, 1) << "run " << run;
    }
    EXPECT_NE(slots[0], slots[1]);  // consecutive runs write alternating slots
}

INSTANTIATE_TEST_SUITE_P(Providers, InferenceGpuTest, ::testing::Values(Provider::TensorRtRtx, Provider::DirectML),
                         [](const auto& info) { return info.param == Provider::TensorRtRtx ? "TensorRtRtx" : "DirectML"; });

}  // namespace
}  // namespace danji::tracking::detail
