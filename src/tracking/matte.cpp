// Danji Cam — person matte from the segmenter's output tensor.
#include "matte.h"

#include "matte_PSMatte.h"
#include "matte_VSFullscreen.h"

#include <cstring>

namespace danji::tracking::detail {

namespace {

struct alignas(16) Constants {
    std::uint32_t size[2];
    std::uint32_t classes;
    std::uint32_t background;
};
static_assert(sizeof(Constants) == 16);

}  // namespace

Result<std::unique_ptr<MatteRenderer>> MatteRenderer::create(ID3D11Device& device) {
    std::unique_ptr<MatteRenderer> r(new MatteRenderer());
    if (const HRESULT hr = device.CreateVertexShader(kVSFullscreen, sizeof(kVSFullscreen), nullptr, &r->vs_);
        FAILED(hr)) {
        return makeHResultError(hr, "matte vertex shader");
    }
    if (const HRESULT hr = device.CreatePixelShader(kPSMatte, sizeof(kPSMatte), nullptr, &r->ps_); FAILED(hr)) {
        return makeHResultError(hr, "matte pixel shader");
    }
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(Constants);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (const HRESULT hr = device.CreateBuffer(&bd, nullptr, &r->constants_); FAILED(hr)) {
        return makeHResultError(hr, "matte constants");
    }
    return r;
}

void MatteRenderer::render(ID3D11DeviceContext& context, ID3D11ShaderResourceView& tensor,
                           ID3D11RenderTargetView& matte, Size2D size) {
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context.Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
    const Constants k{{size.width, size.height}, kSegmenterClasses, kSegmenterBackground};
    std::memcpy(mapped.pData, &k, sizeof(k));
    context.Unmap(constants_.Get(), 0);

    ID3D11RenderTargetView*   rtv = &matte;
    ID3D11ShaderResourceView* srv = &tensor;
    ID3D11Buffer*             cb = constants_.Get();
    const D3D11_VIEWPORT      vp{0, 0, static_cast<float>(size.width), static_cast<float>(size.height), 0, 1};
    context.OMSetRenderTargets(1, &rtv, nullptr);
    context.OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    context.RSSetViewports(1, &vp);
    context.RSSetState(nullptr);
    context.IASetInputLayout(nullptr);
    context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context.VSSetShader(vs_.Get(), nullptr, 0);
    context.PSSetShader(ps_.Get(), nullptr, 0);
    context.PSSetShaderResources(0, 1, &srv);
    context.PSSetConstantBuffers(0, 1, &cb);
    context.Draw(3, 0);
    ID3D11ShaderResourceView* noSrv = nullptr;
    ID3D11RenderTargetView*   noRtv = nullptr;
    context.PSSetShaderResources(0, 1, &noSrv);
    context.OMSetRenderTargets(1, &noRtv, nullptr);
}

}  // namespace danji::tracking::detail
