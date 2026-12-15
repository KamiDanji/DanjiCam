// Danji Cam — Cross-device D3D11 shared-texture + fence consumer (P7, ARCHITECTURE §4.10).
// Implements the PreviewSurface / PreviewFrame protocol from docs/api/app.md:
// opens engine-owned NT handles once per generation on the UI's D3D11 device,
// GPU-waits on the shared ID3D11Fence, and copies the published slot into the
// UI's destination texture without CPU readbacks.
#pragma once

#include <danji/app/engine_controller.h>
#include <danji/core/types.h>

#include <d3d11_4.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>

namespace danji::ui {

class SharedTextureConsumer final {
public:
    SharedTextureConsumer() = default;
    ~SharedTextureConsumer() = default;

    SharedTextureConsumer(const SharedTextureConsumer&) = delete;
    SharedTextureConsumer& operator=(const SharedTextureConsumer&) = delete;

    // Opens engine-owned shared NT handles (textures + fence) on uiDevice for
    // the given surface generation. Never closes the engine-owned HANDLEs.
    [[nodiscard]] Result<void> openSurface(ID3D11Device5& uiDevice,
                                           const app::PreviewSurface& surface);

    // GPU-waits on frame.fenceValue and copies the published slot into dstTexture.
    // Returns false if the surface is not open, generation mismatches, slot is out
    // of range, or dstTexture's size/DXGI format family is not copy-compatible.
    [[nodiscard]] bool copyFrame(ID3D11DeviceContext4& uiContext, const app::PreviewFrame& frame,
                                 ID3D11Texture2D& dstTexture) noexcept;

    void release() noexcept;

    [[nodiscard]] bool          isOpen() const noexcept { return open_; }
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }
    [[nodiscard]] Size2D        surfaceSize() const noexcept { return size_; }
    [[nodiscard]] DXGI_FORMAT   surfaceFormat() const noexcept { return format_; }

private:
    std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, app::kPreviewSlots> slots_{};
    Microsoft::WRL::ComPtr<ID3D11Fence>                                     fence_;
    Size2D                                                                  size_{};
    DXGI_FORMAT                                                             format_     = DXGI_FORMAT_UNKNOWN;
    std::uint64_t                                                           generation_ = 0;
    bool                                                                    open_       = false;
};

}  // namespace danji::ui
