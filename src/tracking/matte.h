// Danji Cam — person matte from the segmenter's output tensor (private to src/tracking).
#pragma once

#include <danji/core/types.h>

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>

namespace danji::tracking::detail {

// selfie_multiclass_256x256: [1, 256, 256, 6] logits, stretched over the whole frame
// (no letterbox), so matte UV = frame UV.
inline constexpr Size2D        kSegmenterInput{256, 256};
inline constexpr std::uint32_t kSegmenterClasses = 6;
inline constexpr std::uint32_t kSegmenterBackground = 0;

// Draws the matte (R8: 1 = person) from a tensor texture. Output thread: it uses
// the immediate context (ADR-0012). No resources are created per call.
class MatteRenderer {
public:
    [[nodiscard]] static Result<std::unique_ptr<MatteRenderer>> create(ID3D11Device& device);

    // `tensor`: the segmenter output as a 64-floats-per-row R32_FLOAT texture.
    // `matte`: a render target of `size` (the segmenter's output size).
    void render(ID3D11DeviceContext& context, ID3D11ShaderResourceView& tensor, ID3D11RenderTargetView& matte,
                Size2D size);

private:
    MatteRenderer() = default;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>  ps_;
    Microsoft::WRL::ComPtr<ID3D11Buffer>       constants_;
};

}  // namespace danji::tracking::detail
