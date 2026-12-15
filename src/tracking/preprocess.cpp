// Danji Cam — tracking preprocessing on the engine's D3D11 device.
#include "preprocess.h"

#include "preprocess_CSPreprocess.h"

#include <cmath>
#include <cstring>

namespace danji::tracking::detail {

namespace {

struct alignas(16) Constants {
    float         uvFromPixelX[4];
    float         uvFromPixelY[4];
    float         normalize[4];
    std::uint32_t size[2];
    std::uint32_t pad[2];
};
static_assert(sizeof(Constants) == 64);

}  // namespace

Roi fullFrameRoi(Size2D source, float aspect) noexcept {
    const float w = static_cast<float>(source.width), h = static_cast<float>(source.height);
    Roi roi{.centerX = w * 0.5f, .centerY = h * 0.5f, .width = w, .height = h};
    if (w / h > aspect) {
        roi.height = w / aspect;  // pad top and bottom
    } else {
        roi.width = h * aspect;   // pad left and right
    }
    return roi;
}

UvAffine roiToUv(const Roi& roi, Size2D tensor, Size2D source) noexcept {
    const float c = std::cos(roi.rotation), s = std::sin(roi.rotation);
    const float sx = roi.width / static_cast<float>(tensor.width);   // source pixels per tensor pixel
    const float sy = roi.height / static_cast<float>(tensor.height);
    const float iw = 1.f / static_cast<float>(source.width), ih = 1.f / static_cast<float>(source.height);
    // source = R * ((p - tensor/2) * s) + centre, then divided by the source size.
    const float ox = roi.centerX - c * roi.width * 0.5f + s * roi.height * 0.5f;
    const float oy = roi.centerY - s * roi.width * 0.5f - c * roi.height * 0.5f;
    return {{{c * sx * iw, -s * sy * iw, ox * iw}, {s * sx * ih, c * sy * ih, oy * ih}}};
}

std::array<float, 2> tensorToSource(const Roi& roi, Size2D tensor, float x, float y) noexcept {
    const float c = std::cos(roi.rotation), s = std::sin(roi.rotation);
    const float lx = (x / static_cast<float>(tensor.width) - 0.5f) * roi.width;
    const float ly = (y / static_cast<float>(tensor.height) - 0.5f) * roi.height;
    return {roi.centerX + c * lx - s * ly, roi.centerY + s * lx + c * ly};
}

Result<std::unique_ptr<Preprocessor>> Preprocessor::create(ID3D11Device& device) {
    std::unique_ptr<Preprocessor> p(new Preprocessor());
    if (const HRESULT hr = device.CreateComputeShader(kCSPreprocess, sizeof(kCSPreprocess), nullptr, &p->shader_);
        FAILED(hr)) {
        return makeHResultError(hr, "tracking preprocess shader");
    }
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;  // border colour stays transparent black
    if (const HRESULT hr = device.CreateSamplerState(&sd, &p->sampler_); FAILED(hr)) {
        return makeHResultError(hr, "tracking preprocess sampler");
    }
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(Constants);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (const HRESULT hr = device.CreateBuffer(&bd, nullptr, &p->constants_); FAILED(hr)) {
        return makeHResultError(hr, "tracking preprocess constants");
    }
    return p;
}

void Preprocessor::run(ID3D11DeviceContext& context, ID3D11ShaderResourceView& source, Size2D sourceSize,
                       const Roi& roi, Normalization norm, ID3D11UnorderedAccessView& tensor, Size2D tensorSize) {
    const UvAffine m = roiToUv(roi, tensorSize, sourceSize);
    Constants k{};
    std::memcpy(k.uvFromPixelX, m[0].data(), sizeof(float) * 3);
    std::memcpy(k.uvFromPixelY, m[1].data(), sizeof(float) * 3);
    k.normalize[0] = norm.scale;
    k.normalize[1] = norm.offset;
    k.size[0] = tensorSize.width;
    k.size[1] = tensorSize.height;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context.Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
    std::memcpy(mapped.pData, &k, sizeof(k));
    context.Unmap(constants_.Get(), 0);

    ID3D11ShaderResourceView*  srv = &source;
    ID3D11UnorderedAccessView* uav = &tensor;
    ID3D11Buffer*              cb = constants_.Get();
    ID3D11SamplerState*        sampler = sampler_.Get();
    context.CSSetShader(shader_.Get(), nullptr, 0);
    context.CSSetShaderResources(0, 1, &srv);
    context.CSSetSamplers(0, 1, &sampler);
    context.CSSetConstantBuffers(0, 1, &cb);
    context.CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
    context.Dispatch((tensorSize.width + 7) / 8, (tensorSize.height + 7) / 8, 1);
    ID3D11ShaderResourceView*  noSrv = nullptr;
    ID3D11UnorderedAccessView* noUav = nullptr;
    context.CSSetShaderResources(0, 1, &noSrv);
    context.CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
}

}  // namespace danji::tracking::detail
