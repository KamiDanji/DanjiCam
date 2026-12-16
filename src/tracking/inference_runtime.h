// Danji Cam — inference backend adapter (ADR-0006), private to src/tracking.
//
// Windows ML (ONNX Runtime) with TensorRT-RTX from the Windows ML catalog, then
// DirectML, then CPU (tests). Model inputs are written on the engine's D3D11
// device by the preprocessing shader into shared tensor textures; a shared fence
// hands them to the execution provider, which copies them on its own GPU queue
// (P5b). The camera image is never read back. Outputs come back to the CPU.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_device.h>

#include <d3d11_4.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace danji::tracking::detail {

enum class Provider : std::uint8_t { TensorRtRtx, DirectML, Cpu };
[[nodiscard]] const char* providerName(Provider p) noexcept;

struct RuntimeOptions {
    // Tried in order; the first that is available is used.
    std::vector<Provider> preference{Provider::TensorRtRtx, Provider::DirectML};
    std::filesystem::path trtCacheDir;  // TensorRT-RTX runtime cache; empty: none
};

// Loads Windows ML (onnxruntime.dll and friends) from the executable's folder and
// initializes the ONNX Runtime API. System32 has an older onnxruntime.dll, so the
// app folder is required. Safe to call more than once.
[[nodiscard]] Result<void> loadInferenceLibraries();

class InferenceRuntime {
public:
    // Blocking: Windows may need to prepare the TensorRT-RTX provider. Call it on
    // the thread that runs inference.
    [[nodiscard]] static Result<std::unique_ptr<InferenceRuntime>> create(gpu::GpuDevice& device,
                                                                          const RuntimeOptions& options);
    ~InferenceRuntime();
    InferenceRuntime(const InferenceRuntime&) = delete;
    InferenceRuntime& operator=(const InferenceRuntime&) = delete;

    [[nodiscard]] Provider provider() const noexcept;

    // Output thread, after dispatching the preprocessing of every model input for
    // a frame: signals the input fence. Models then run with this value.
    [[nodiscard]] std::uint64_t signalInputs(ID3D11DeviceContext4& context);
    // Output thread, before reading a GPU output: makes the D3D11 context wait (on
    // the GPU) until the provider has written it. `fence` is GpuTensorView::fence.
    void waitForOutputs(ID3D11DeviceContext4& context, std::uint64_t fence);

    struct Impl;
    [[nodiscard]] Impl& impl() noexcept { return *impl_; }

private:
    InferenceRuntime();
    std::unique_ptr<Impl> impl_;
};

struct TensorInfo {
    std::string               name;
    std::vector<std::int64_t> shape;  // dynamic dimensions resolved to 1
    std::size_t               elements = 0;
};

struct ModelOptions {
    // Outputs that stay on the GPU (e.g. the segmentation logits). Ignored by the CPU provider.
    std::vector<std::size_t> gpuOutputs;
};

// A GPU output as written by the last run: a 64-floats-per-row R32_FLOAT texture
// (the tensor layout of preprocess.h) and the output-fence value to wait for.
struct GpuTensorView {
    ID3D11ShaderResourceView* srv = nullptr;
    std::uint64_t             fence = 0;
};

// One model: a float input and float outputs. An image model (NHWC [1,H,W,3]
// input) on a GPU provider is fed from D3D11 through its shared texture. Outputs
// come back to the CPU unless listed in ModelOptions::gpuOutputs.
//
// GPU outputs are double-buffered: run N writes slot N % 2. A consumer must finish
// reading a slot on the GPU before the run after next waits for its input fence:
// record the read before the next signalInputs() (docs/api/tracking.md, M2.4).
class InferenceModel {
public:
    [[nodiscard]] static Result<std::unique_ptr<InferenceModel>> load(InferenceRuntime& runtime,
                                                                      const std::filesystem::path& file,
                                                                      const ModelOptions& options = {});
    ~InferenceModel();
    InferenceModel(const InferenceModel&) = delete;
    InferenceModel& operator=(const InferenceModel&) = delete;

    [[nodiscard]] const TensorInfo& input() const noexcept;
    [[nodiscard]] bool isImageInput() const noexcept;
    [[nodiscard]] Size2D inputSize() const noexcept;  // W x H of an image input; {} otherwise
    [[nodiscard]] const std::vector<TensorInfo>& outputs() const noexcept;

    // The shared tensor texture the preprocessing shader writes; nullptr for the
    // CPU provider and for non-image models.
    [[nodiscard]] ID3D11UnorderedAccessView* inputUav() const noexcept;
    // GPU input: the provider waits for `fenceValue` on the GPU, copies the tensor
    // and runs. Blocks the calling thread until the outputs are on the CPU.
    [[nodiscard]] Result<void> run(std::uint64_t fenceValue);
    // CPU input (tests, CPU provider). `nhwc` holds input().elements floats.
    [[nodiscard]] Result<void> runHost(std::span<const float> nhwc);

    // CPU output `i` of the last run; valid until the next run. Empty for GPU outputs.
    [[nodiscard]] std::span<const float> output(std::size_t i) const noexcept;
    // GPU output `i` of the last run; {} for CPU outputs or before the first run.
    [[nodiscard]] GpuTensorView gpuOutput(std::size_t i) const noexcept;

private:
    InferenceModel();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace danji::tracking::detail
