// Danji Cam — tracking preprocessing on the engine's D3D11 device (private to src/tracking).
#pragma once

#include "roi.h"

#include <danji/core/types.h>

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <memory>

namespace danji::tracking::detail {

// Floats per row of a tensor texture (see resources/shaders/tracking/preprocess.hlsl).
inline constexpr std::uint32_t kTensorRowFloats = 64;

// Rows of the R32_FLOAT texture that holds `elements` floats.
[[nodiscard]] constexpr std::uint32_t tensorTextureRows(std::size_t elements) noexcept {
    return static_cast<std::uint32_t>((elements + kTensorRowFloats - 1) / kTensorRowFloats);
}

// value = srgb * scale + offset. MediaPipe models use [0,1] or [-1,1].
struct Normalization {
    float scale = 1.f, offset = 0.f;
};
inline constexpr Normalization kZeroToOne{1.f, 0.f};
inline constexpr Normalization kMinusOneToOne{2.f, -1.f};

// Records one preprocessing dispatch. Owned by the output thread, which holds
// the immediate context (ADR-0012).
class Preprocessor {
public:
    [[nodiscard]] static Result<std::unique_ptr<Preprocessor>> create(ID3D11Device& device);

    void run(ID3D11DeviceContext& context, ID3D11ShaderResourceView& source, Size2D sourceSize, const Roi& roi,
             Normalization norm, ID3D11UnorderedAccessView& tensor, Size2D tensorSize);

private:
    Preprocessor() = default;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> shader_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>  sampler_;
    Microsoft::WRL::ComPtr<ID3D11Buffer>        constants_;
};

}  // namespace danji::tracking::detail
