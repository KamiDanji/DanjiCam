// Danji Cam — Cross-device D3D11 shared-texture + fence consumer implementation.
#include "shared_texture_consumer.h"

#include <danji/gpu/texture_pool.h>

namespace danji::ui {
namespace {

// Maps a DXGI format to its typeless copy-compatibility family (ID3D11DeviceContext::CopyResource).
[[nodiscard]] DXGI_FORMAT typelessFamily(DXGI_FORMAT fmt) noexcept {
    switch (fmt) {
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_R8G8B8A8_UINT:
        case DXGI_FORMAT_R8G8B8A8_SNORM:
        case DXGI_FORMAT_R8G8B8A8_SINT:
            return DXGI_FORMAT_R8G8B8A8_TYPELESS;

        case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            return DXGI_FORMAT_B8G8R8A8_TYPELESS;

        case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_UNORM:
        case DXGI_FORMAT_R16G16B16A16_UINT:
        case DXGI_FORMAT_R16G16B16A16_SNORM:
        case DXGI_FORMAT_R16G16B16A16_SINT:
            return DXGI_FORMAT_R16G16B16A16_TYPELESS;

        case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        case DXGI_FORMAT_R10G10B10A2_UNORM:
        case DXGI_FORMAT_R10G10B10A2_UINT:
            return DXGI_FORMAT_R10G10B10A2_TYPELESS;

        default:
            return fmt;
    }
}

[[nodiscard]] bool isCopyCompatibleFormat(DXGI_FORMAT src, DXGI_FORMAT dst) noexcept {
    if (src == DXGI_FORMAT_UNKNOWN || dst == DXGI_FORMAT_UNKNOWN) {
        return false;
    }
    return src == dst || typelessFamily(src) == typelessFamily(dst);
}

}  // namespace

Result<void> SharedTextureConsumer::openSurface(ID3D11Device5& uiDevice,
                                                const app::PreviewSurface& surface) {
    release();

    if (surface.fence == nullptr || surface.size.width == 0 || surface.size.height == 0) {
        return makeError(ErrorCode::InvalidArgument,
                         "PreviewSurface must have a valid fence handle and non-zero size");
    }

    const DXGI_FORMAT expectedFmt = gpu::toDxgiFormat(surface.format);
    if (expectedFmt == DXGI_FORMAT_UNKNOWN) {
        return makeError(ErrorCode::InvalidArgument, "Unsupported PreviewSurface pixel format");
    }

    for (std::size_t i = 0; i < app::kPreviewSlots; ++i) {
        if (surface.textures[i] == nullptr) {
            release();
            return makeError(ErrorCode::InvalidArgument,
                             "PreviewSurface texture handle is null");
        }
        const HRESULT hr =
            uiDevice.OpenSharedResource1(surface.textures[i], IID_PPV_ARGS(&slots_[i]));
        if (FAILED(hr)) {
            release();
            return makeError(ErrorCode::Platform,
                             "OpenSharedResource1 failed for preview texture slot", hr);
        }

        D3D11_TEXTURE2D_DESC slotDesc{};
        slots_[i]->GetDesc(&slotDesc);
        if (slotDesc.Width != surface.size.width || slotDesc.Height != surface.size.height ||
            !isCopyCompatibleFormat(slotDesc.Format, expectedFmt)) {
            release();
            return makeError(ErrorCode::InvalidArgument,
                             "PreviewSurface slot texture desc does not match declared size/format");
        }
    }

    const HRESULT fenceHr = uiDevice.OpenSharedFence(surface.fence, IID_PPV_ARGS(&fence_));
    if (FAILED(fenceHr)) {
        release();
        return makeError(ErrorCode::Platform, "OpenSharedFence failed for preview fence", fenceHr);
    }

    size_       = surface.size;
    format_     = expectedFmt;
    generation_ = surface.generation;
    open_       = true;
    return {};
}

bool SharedTextureConsumer::copyFrame(ID3D11DeviceContext4& uiContext,
                                      const app::PreviewFrame& frame,
                                      ID3D11Texture2D& dstTexture) noexcept {
    if (!open_ || frame.generation != generation_ || frame.slot >= app::kPreviewSlots) {
        return false;
    }

    auto* src = slots_[frame.slot].Get();
    if (src == nullptr || !fence_) {
        return false;
    }

    // Verify size and DXGI typeless format-family compatibility before CopyResource
    // (CopyResource silently drops incompatible formats in non-debug runtimes).
    D3D11_TEXTURE2D_DESC dstDesc{};
    dstTexture.GetDesc(&dstDesc);
    if (dstDesc.Width != size_.width || dstDesc.Height != size_.height ||
        !isCopyCompatibleFormat(format_, dstDesc.Format)) {
        return false;
    }

    // GPU-side wait: zero CPU stall while ensuring the engine finished writing this slot.
    if (FAILED(uiContext.Wait(fence_.Get(), frame.fenceValue))) {
        return false;
    }

    // Byte copy directly into Qt's RHI texture (same size & R8G8B8A8_TYPELESS family:
    // engine RGBA8_sRGB -> Qt RGBA8 UNORM preserves sRGB-encoded bytes for display).
    uiContext.CopyResource(&dstTexture, src);
    return true;
}

void SharedTextureConsumer::release() noexcept {
    for (auto& slot : slots_) {
        slot.Reset();
    }
    fence_.Reset();
    size_       = {};
    format_     = DXGI_FORMAT_UNKNOWN;
    generation_ = 0;
    open_       = false;
}

}  // namespace danji::ui
