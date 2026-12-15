// Danji Cam — GPU-resident frame shared between subsystems.
// Contract header: see docs/api/gpu.md. Direct3D 11 per ADR-0003.
#pragma once

#include <danji/core/types.h>

#include <d3d11_4.h>
#include <wrl/client.h>

#include <memory>

namespace danji::gpu {

enum class PixelFormat : std::uint8_t {
    NV12,         // camera / output
    YUY2,         // camera
    BGRA8,        // camera (some modes), UI
    RGBA8_sRGB,   // assets
    RGBA16F,      // linear working format (ADR-0003, confirmed by P2)
    R8,           // masks
    R16F,         // masks / depth-like data
};

// A pooled GPU texture plus the metadata needed to use it correctly.
//
// Ownership: always held through GpuFramePtr. The texture returns to its
// TexturePool when the last reference is released. Holders must not keep a
// frame longer than needed: pools are bounded, and holding frames starves
// capture. Consumers treat the texture as read-only unless they allocated it.
struct GpuFrame {
    FrameId     id{};
    Timestamp   captureTime{};  // camera exposure time mapped into Clock domain
    Size2D      size{};
    PixelFormat format = PixelFormat::RGBA16F;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    // Views created once per pooled texture and recycled with it (P2: creating
    // views per frame costs allocations). Null when the texture lacks the bind flag.
    // NV12: srv/rtv view the Y plane (R8), srvUV/rtvUV the chroma plane (R8G8).
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srvUV;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   rtv;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   rtvUV;
};

using GpuFramePtr = std::shared_ptr<const GpuFrame>;

}  // namespace danji::gpu
