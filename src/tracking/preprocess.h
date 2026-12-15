// Danji Cam — tracking preprocessing on the engine's D3D11 device (private to src/tracking).
#pragma once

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

// A rotated rectangle in source pixels: the region a model looks at.
struct Roi {
    float centerX = 0.f, centerY = 0.f;
    float width = 0.f, height = 0.f;
    float rotation = 0.f;  // radians, clockwise in image space (y down)
};

// The whole frame, letterboxed to `aspect` (tensor width / height) without cropping.
[[nodiscard]] Roi fullFrameRoi(Size2D source, float aspect) noexcept;

// Two rows of the affine map from a tensor pixel (x, y, 1) to a source UV.
using UvAffine = std::array<std::array<float, 3>, 2>;
[[nodiscard]] UvAffine roiToUv(const Roi& roi, Size2D tensor, Size2D source) noexcept;
// Maps a point in tensor pixels back to source pixels (decoding landmarks).
[[nodiscard]] std::array<float, 2> tensorToSource(const Roi& roi, Size2D tensor, float x, float y) noexcept;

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
