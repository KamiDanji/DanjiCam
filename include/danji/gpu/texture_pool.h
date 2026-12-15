// Danji Cam — bounded pool of reusable GPU textures (ARCHITECTURE §6.1).
// Contract header: see docs/api/gpu.md.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_frame.h>

#include <d3d11_4.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace danji::gpu {

[[nodiscard]] DXGI_FORMAT toDxgiFormat(PixelFormat format) noexcept;

struct TextureDesc {
    Size2D      size{};
    PixelFormat format = PixelFormat::RGBA16F;
    UINT        bindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    UINT        miscFlags = 0;
    friend bool operator==(const TextureDesc&, const TextureDesc&) = default;
};

// Hands out GpuFrames whose texture returns to the pool when the last reference
// is released. Steady state creates no GPU resources (asserted by tests through
// texturesCreated()). Each TextureDesc has a hard limit; when all textures of a
// desc are in use, acquire() fails with ResourceExhausted rather than growing,
// so a consumer that hoards frames is detected instead of exhausting VRAM.
//
// Thread-safe. Frames may outlive the TexturePool object; the shared state and
// device stay alive until the last frame is released.
class TexturePool {
public:
    TexturePool(ID3D11Device5& device, std::size_t maxTexturesPerDesc);
    ~TexturePool();

    TexturePool(const TexturePool&) = delete;
    TexturePool& operator=(const TexturePool&) = delete;

    // The caller (producer) may write to the returned frame's texture until it
    // publishes the frame as a GpuFramePtr.
    [[nodiscard]] Result<std::shared_ptr<GpuFrame>> acquire(const TextureDesc& desc, FrameId id,
                                                            Timestamp captureTime);

    // Total textures ever created by this pool.
    [[nodiscard]] std::uint64_t texturesCreated() const noexcept;
    // Textures of `desc` currently idle in the pool.
    [[nodiscard]] std::size_t idleCount(const TextureDesc& desc) const;
    // Releases idle textures (memory pressure, before device recreation).
    void trim();

private:
    struct State;
    std::shared_ptr<State> state_;
};

}  // namespace danji::gpu
