#include <danji/gpu/color_converter.h>

#include "color_PSBlit.h"
#include "color_PSNv12ToRgb.h"
#include "color_PSRgbToUV.h"
#include "color_PSRgbToY.h"
#include "color_PSUnavailable.h"
#include "color_VSFullscreen.h"

#include <array>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace danji::gpu {

UvRect scaleRect(Size2D src, Size2D dst, ScaleMode mode) noexcept {
    if (src.width == 0 || src.height == 0 || dst.width == 0 || dst.height == 0) return {};
    const double srcAspect = static_cast<double>(src.width) / src.height;
    const double dstAspect = static_cast<double>(dst.width) / dst.height;
    double sx = 1.0, sy = 1.0;
    if (mode == ScaleMode::Fill) {
        if (srcAspect > dstAspect) sx = dstAspect / srcAspect;  // crop the sides
        else sy = srcAspect / dstAspect;                        // crop top and bottom
    } else {
        if (srcAspect > dstAspect) sy = srcAspect / dstAspect;  // bars top and bottom
        else sx = dstAspect / srcAspect;                        // bars at the sides
    }
    return {static_cast<float>((1.0 - sx) / 2), static_cast<float>((1.0 - sy) / 2), static_cast<float>(sx),
            static_cast<float>(sy)};
}

YuvCoefficients yuvCoefficients(YuvMatrix matrix, bool fullRange) noexcept {
    YuvCoefficients c{};
    if (fullRange) {
        c.yOffset = 0.f;
        c.yScale = 1.f;
        c.cOffset = 128.f / 255.f;
        c.cScale = 1.f;
    } else {
        c.yOffset = 16.f / 255.f;
        c.yScale = 255.f / 219.f;
        c.cOffset = 128.f / 255.f;
        c.cScale = 255.f / 224.f;
    }
    if (matrix == YuvMatrix::BT709) {
        c.crR = 1.5748f;
        c.cbG = 0.1873f;
        c.crG = 0.4681f;
        c.cbB = 1.8556f;
    } else {
        c.crR = 1.402f;
        c.cbG = 0.344136f;
        c.crG = 0.714136f;
        c.cbB = 1.772f;
    }
    return c;
}

struct ColorConverter::Constants {
    float uvRect[4];
    float yuvRange[4];
    float yuvToRgb[4];
    float footprint[4];
};
static_assert(sizeof(ColorConverter::Constants) % 16 == 0);

namespace {

ColorConverter::Constants scaled(Size2D src, Size2D dst, ScaleMode mode) {
    const UvRect r = scaleRect(src, dst, mode);
    ColorConverter::Constants c{};
    c.uvRect[0] = r.offsetX;
    c.uvRect[1] = r.offsetY;
    c.uvRect[2] = r.scaleX;
    c.uvRect[3] = r.scaleY;
    // One target pixel measured in source uv; supersample when it spans 1.5+ source pixels.
    c.footprint[0] = r.scaleX / static_cast<float>(dst.width);
    c.footprint[1] = r.scaleY / static_cast<float>(dst.height);
    const float spanX = c.footprint[0] * static_cast<float>(src.width);
    const float spanY = c.footprint[1] * static_cast<float>(src.height);
    c.footprint[2] = (spanX >= 1.5f || spanY >= 1.5f) ? 1.f : 0.f;
    return c;
}

}  // namespace

Result<std::unique_ptr<ColorConverter>> ColorConverter::create(ID3D11Device5& device) {
    std::unique_ptr<ColorConverter> c(new ColorConverter());
    auto check = [](HRESULT hr, const char* what) -> Result<void> {
        if (FAILED(hr)) return makeHResultError(hr, what);
        return {};
    };
    if (auto r = check(device.CreateVertexShader(kVSFullscreen, sizeof(kVSFullscreen), nullptr, &c->vs_), "color VS"); !r) {
        return std::unexpected(r.error());
    }
    const std::array<std::pair<const void*, std::size_t>, 5> ps = {{
        {kPSNv12ToRgb, sizeof(kPSNv12ToRgb)},
        {kPSBlit, sizeof(kPSBlit)},
        {kPSRgbToY, sizeof(kPSRgbToY)},
        {kPSRgbToUV, sizeof(kPSRgbToUV)},
        {kPSUnavailable, sizeof(kPSUnavailable)},
    }};
    ComPtr<ID3D11PixelShader>* targets[] = {&c->nv12ToRgb_, &c->blit_, &c->rgbToY_, &c->rgbToUV_, &c->unavailable_};
    for (std::size_t i = 0; i < ps.size(); ++i) {
        if (auto r = check(device.CreatePixelShader(ps[i].first, ps[i].second, nullptr, &*targets[i]), "color PS"); !r) {
            return std::unexpected(r.error());
        }
    }
    D3D11_SAMPLER_DESC s{};
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    s.MaxLOD = D3D11_FLOAT32_MAX;
    if (auto r = check(device.CreateSamplerState(&s, &c->sampler_), "color sampler"); !r) return std::unexpected(r.error());
    const D3D11_BUFFER_DESC b{sizeof(Constants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER,
                              D3D11_CPU_ACCESS_WRITE, 0, 0};
    if (auto r = check(device.CreateBuffer(&b, nullptr, &c->constants_), "color constants"); !r) {
        return std::unexpected(r.error());
    }
    return c;
}

ColorConverter::~ColorConverter() = default;

void ColorConverter::draw(ID3D11DeviceContext& ctx, ID3D11PixelShader* ps, const Constants& c,
                          ID3D11ShaderResourceView* const* srvs, UINT srvCount, ID3D11RenderTargetView* rtv,
                          Size2D size) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx.Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        std::memcpy(m.pData, &c, sizeof(c));
        ctx.Unmap(constants_.Get(), 0);
    }
    const D3D11_VIEWPORT vp{0.f, 0.f, static_cast<float>(size.width), static_cast<float>(size.height), 0.f, 1.f};
    ctx.IASetInputLayout(nullptr);
    ctx.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx.VSSetShader(vs_.Get(), nullptr, 0);
    ctx.PSSetShader(ps, nullptr, 0);
    ctx.PSSetConstantBuffers(0, 1, constants_.GetAddressOf());
    ctx.PSSetSamplers(0, 1, sampler_.GetAddressOf());
    ctx.RSSetState(nullptr);
    ctx.RSSetViewports(1, &vp);
    ctx.OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    ctx.OMSetDepthStencilState(nullptr, 0);
    ctx.OMSetRenderTargets(1, &rtv, nullptr);
    if (srvCount > 0) ctx.PSSetShaderResources(0, srvCount, srvs);
    ctx.Draw(3, 0);
    // Unbind so the target and sources can change roles in the next call.
    ID3D11ShaderResourceView* const none[2] = {nullptr, nullptr};
    ctx.PSSetShaderResources(0, 2, none);
    ctx.OMSetRenderTargets(0, nullptr, nullptr);
}

void ColorConverter::nv12ToRgb(ID3D11DeviceContext& ctx, ID3D11ShaderResourceView* y, ID3D11ShaderResourceView* uv,
                               Size2D srcSize, YuvMatrix matrix, bool fullRange, ID3D11RenderTargetView* dst,
                               Size2D dstSize, ScaleMode mode) {
    Constants c = scaled(srcSize, dstSize, mode);
    const YuvCoefficients k = yuvCoefficients(matrix, fullRange);
    c.yuvRange[0] = k.yOffset;
    c.yuvRange[1] = k.yScale;
    c.yuvRange[2] = k.cOffset;
    c.yuvRange[3] = k.cScale;
    c.yuvToRgb[0] = k.crR;
    c.yuvToRgb[1] = k.cbG;
    c.yuvToRgb[2] = k.crG;
    c.yuvToRgb[3] = k.cbB;
    ID3D11ShaderResourceView* const srvs[2] = {y, uv};
    draw(ctx, nv12ToRgb_.Get(), c, srvs, 2, dst, dstSize);
}

void ColorConverter::blit(ID3D11DeviceContext& ctx, ID3D11ShaderResourceView* src, Size2D srcSize,
                          ID3D11RenderTargetView* dst, Size2D dstSize, ScaleMode mode) {
    draw(ctx, blit_.Get(), scaled(srcSize, dstSize, mode), &src, 1, dst, dstSize);
}

void ColorConverter::rgbToNv12(ID3D11DeviceContext& ctx, ID3D11ShaderResourceView* src, ID3D11RenderTargetView* dstY,
                               ID3D11RenderTargetView* dstUV, Size2D dstSize) {
    const Constants c{};
    draw(ctx, rgbToY_.Get(), c, &src, 1, dstY, dstSize);
    draw(ctx, rgbToUV_.Get(), c, &src, 1, dstUV, {dstSize.width / 2, dstSize.height / 2});
}

void ColorConverter::drawUnavailable(ID3D11DeviceContext& ctx, ID3D11RenderTargetView* dst, Size2D dstSize) {
    Constants c{};
    c.footprint[0] = 1.f / static_cast<float>(dstSize.width);
    c.footprint[1] = 1.f / static_cast<float>(dstSize.height);
    draw(ctx, unavailable_.Get(), c, nullptr, 0, dst, dstSize);
}

}  // namespace danji::gpu
