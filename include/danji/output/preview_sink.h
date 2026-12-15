// Danji Cam — the live preview sink: shared textures plus a shared fence for the
// Qt UI (ARCHITECTURE §4.10, docs/api/app.md "Live preview"). Contract: docs/api/output.md.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_device.h>
#include <danji/output/output.h>

#include <windows.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

namespace danji::output {

inline constexpr std::size_t kPreviewSlotCount = 3;

// Engine-owned NT handles, valid until the sink is destroyed or `generation` changes.
struct PreviewSurfaceHandles {
    std::array<HANDLE, kPreviewSlotCount> textures{};  // R8G8B8A8_UNORM_SRGB, `size`
    HANDLE        fence = nullptr;
    Size2D        size{};
    std::uint64_t generation = 0;
};

struct PreviewSlot {
    std::uint32_t   slot = 0;
    std::uint64_t   fenceValue = 0;  // the slot is complete once the fence reaches this
    std::uint64_t   generation = 0;
    OutputFrameInfo info{};
};

// Renders each pushed frame into the next of 3 shared slots (round robin, so a
// slot is rewritten only after 2 newer frames), then signals the fence.
class PreviewSink final : public IVideoSink {
public:
    [[nodiscard]] static Result<std::unique_ptr<PreviewSink>> create(gpu::GpuDevice& device, Size2D size);
    ~PreviewSink() override;

    Result<void> open(const OutputFormat& format) override;
    void push(const gpu::GpuFrame& frame, const OutputFrameInfo& info) override;
    void close() noexcept override;
    [[nodiscard]] bool connected() const noexcept override;  // enabled and open

    // Pausing stops the GPU work (FR-17, minimized while gaming). Thread-safe.
    void setEnabled(bool enabled) noexcept;

    // Thread-safe.
    [[nodiscard]] PreviewSurfaceHandles surface() const noexcept;
    [[nodiscard]] std::optional<PreviewSlot> latest() const;

private:
    PreviewSink();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace danji::output
