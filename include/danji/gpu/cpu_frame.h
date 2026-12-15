// Danji Cam — an NV12 image in system memory, as camera capture delivers it.
// Contract header: see docs/api/gpu.md. Uploaded by the output thread (ADR-0012, M1_PLAN).
#pragma once

#include <danji/core/types.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace danji::gpu {

enum class YuvMatrix : std::uint8_t { BT601, BT709 };

// One NV12 frame in system memory. The planes stay valid while the pointer is
// alive. Producers may keep an OS buffer locked behind it (capture does), so
// hold frames briefly.
struct CpuNv12Frame {
    FrameId          id{};
    Timestamp        captureTime{};  // exposure time in the Clock (QPC) domain
    Size2D           size{};
    std::uint32_t    pitch = 0;      // bytes per row, both planes
    const std::byte* y  = nullptr;   // size.height rows
    const std::byte* uv = nullptr;   // size.height / 2 rows of interleaved U, V
    YuvMatrix        matrix = YuvMatrix::BT709;
    bool             fullRange = false;  // false: Y 16-235, UV 16-240
};
using CpuNv12FramePtr = std::shared_ptr<const CpuNv12Frame>;

}  // namespace danji::gpu
