// Danji Cam — GPU colour conversion and scaling (ADR-0003, ADR-0010).
// Contract header: see docs/api/gpu.md. The Clean output path uses only this.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/cpu_frame.h>

#include <d3d11_4.h>
#include <wrl/client.h>

#include <memory>

namespace danji::gpu {

enum class ScaleMode : std::uint8_t {
    Fill,  // cover the target, cropping the source symmetrically (camera -> output)
    Fit,   // fit inside the target, black bars where the aspect ratios differ
};

// Source uv rectangle for scaling `src` into `dst`: srcUV = offset + targetUV * scale.
struct UvRect {
    float offsetX = 0.f, offsetY = 0.f, scaleX = 1.f, scaleY = 1.f;
    friend constexpr bool operator==(const UvRect&, const UvRect&) = default;
};
[[nodiscard]] UvRect scaleRect(Size2D src, Size2D dst, ScaleMode mode) noexcept;

// Constants turning NV12 samples (0..1) into non-linear RGB:
// y = (Y - yOffset) * yScale, c = (C - cOffset) * cScale,
// R = y + crR*Cr, G = y - cbG*Cb - crG*Cr, B = y + cbB*Cb.
struct YuvCoefficients {
    float yOffset, yScale, cOffset, cScale;
    float crR, cbG, crG, cbB;
};
[[nodiscard]] YuvCoefficients yuvCoefficients(YuvMatrix matrix, bool fullRange) noexcept;

// Draws with full-screen triangles on the context passed to each call. Use it
// from one thread at a time (the output thread owns the immediate context).
// Each call sets the pipeline state it needs and unbinds its views afterwards.
// Steady state performs no allocation and creates no resources.
class ColorConverter {
public:
    [[nodiscard]] static Result<std::unique_ptr<ColorConverter>> create(ID3D11Device5& device);
    ~ColorConverter();
    ColorConverter(const ColorConverter&) = delete;
    ColorConverter& operator=(const ColorConverter&) = delete;

    // Camera NV12 (Y and chroma plane views) -> linear RGB in the target.
    // Minification of 1.5x or more takes 4 bilinear taps per pixel.
    void nv12ToRgb(ID3D11DeviceContext& ctx, ID3D11ShaderResourceView* y, ID3D11ShaderResourceView* uv,
                   Size2D srcSize, YuvMatrix matrix, bool fullRange, ID3D11RenderTargetView* dst, Size2D dstSize,
                   ScaleMode mode);

    // Linear RGB -> target, scaled. Into an _SRGB target the hardware encodes sRGB.
    void blit(ID3D11DeviceContext& ctx, ID3D11ShaderResourceView* src, Size2D srcSize,
              ID3D11RenderTargetView* dst, Size2D dstSize, ScaleMode mode);

    // Linear RGB -> BT.709 limited-range NV12 of the same size (plane render targets).
    void rgbToNv12(ID3D11DeviceContext& ctx, ID3D11ShaderResourceView* src, ID3D11RenderTargetView* dstY,
                   ID3D11RenderTargetView* dstUV, Size2D dstSize);

    // The "camera unavailable" frame (ARCHITECTURE §10), linear RGB.
    void drawUnavailable(ID3D11DeviceContext& ctx, ID3D11RenderTargetView* dst, Size2D dstSize);

    struct Constants;  // shader constants; defined in the implementation

private:
    ColorConverter() = default;
    void draw(ID3D11DeviceContext& ctx, ID3D11PixelShader* ps, const Constants& c,
              ID3D11ShaderResourceView* const* srvs, UINT srvCount, ID3D11RenderTargetView* rtv, Size2D size);

    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>  nv12ToRgb_, blit_, rgbToY_, rgbToUV_, unavailable_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11Buffer>       constants_;
};

}  // namespace danji::gpu
