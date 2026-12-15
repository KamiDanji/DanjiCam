// Danji Cam — Cross-device D3D11 shared-texture + fence consumer implementation.
#include "shared_texture_consumer.h"

namespace danji::ui {

Result<void> SharedTextureConsumer::openSurface(ID3D11Device5& uiDevice,
                                                const app::PreviewSurface& surface) {
    release();

    if (surface.fence == nullptr || surface.size.width == 0 || surface.size.height == 0) {
        return makeError(ErrorCode::InvalidArgument,
                         "PreviewSurface must have a valid fence handle and non-zero size");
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
    }

    const HRESULT fenceHr = uiDevice.OpenSharedFence(surface.fence, IID_PPV_ARGS(&fence_));
    if (FAILED(fenceHr)) {
        release();
        return makeError(ErrorCode::Platform, "OpenSharedFence failed for preview fence", fenceHr);
    }

    size_       = surface.size;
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

    // GPU-side wait: zero CPU stall while ensuring the engine finished writing this slot.
    if (FAILED(uiContext.Wait(fence_.Get(), frame.fenceValue))) {
        return false;
    }

    // Copy directly into Qt's RHI texture (same size & BGRA8 format).
    uiContext.CopyResource(&dstTexture, src);
    return true;
}

void SharedTextureConsumer::release() noexcept {
    for (auto& slot : slots_) {
        slot.Reset();
    }
    fence_.Reset();
    size_       = {};
    generation_ = 0;
    open_       = false;
}

}  // namespace danji::ui
