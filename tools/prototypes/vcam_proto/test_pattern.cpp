#include "test_pattern.h"

#include <algorithm>
#include <cstring>

namespace p4 {
namespace {

constexpr UINT32 kBits = 32;
constexpr UINT32 kBlock = 16;
constexpr UINT32 kRows = 2;
constexpr UINT32 kBarWidth = 24;

struct Rgb {
    BYTE r, g, b;
};

// BT.709 limited range.
BYTE toY(Rgb c) { return static_cast<BYTE>(16 + (47 * c.r + 157 * c.g + 16 * c.b) / 256); }
BYTE toU(Rgb c) { return static_cast<BYTE>(128 + (-26 * c.r - 87 * c.g + 112 * c.b) / 256); }
BYTE toV(Rgb c) { return static_cast<BYTE>(128 + (112 * c.r - 102 * c.g - 10 * c.b) / 256); }

Rgb barColour(UINT32 x, UINT32 width) {
    static constexpr Rgb kBars[] = {{235, 235, 235}, {235, 235, 16}, {16, 235, 235}, {16, 235, 16},
                                    {235, 16, 235},  {235, 16, 16},  {16, 16, 235},  {40, 40, 60}};
    return kBars[std::min<UINT32>(x * 8 / width, 7)];
}

bool isNv12(const FrameFormat& f) { return f.subtype == MFVideoFormat_NV12; }

}  // namespace

// Precomputes the static colour bars once per format, tightly packed.
void TestPattern::configure(const FrameFormat& format) {
    format_ = format;
    const bool nv12 = isNv12(format);
    rowBytes_ = nv12 ? format.width : format.width * 4;
    rows_ = nv12 ? format.height * 3 / 2 : format.height;
    background_.assign(static_cast<std::size_t>(rowBytes_) * rows_, 0);

    for (UINT32 y = 0; y < format.height; ++y) {
        BYTE* row = background_.data() + static_cast<std::size_t>(y) * rowBytes_;
        for (UINT32 x = 0; x < format.width; ++x) {
            const Rgb c = barColour(x, format.width);
            if (nv12) {
                row[x] = toY(c);
            } else {
                row[x * 4 + 0] = c.b;
                row[x * 4 + 1] = c.g;
                row[x * 4 + 2] = c.r;
                row[x * 4 + 3] = 255;
            }
        }
    }
    if (nv12) {
        for (UINT32 y = 0; y < format.height / 2; ++y) {
            BYTE* row = background_.data() + static_cast<std::size_t>(format.height + y) * rowBytes_;
            for (UINT32 x = 0; x < format.width / 2; ++x) {
                const Rgb c = barColour(x * 2, format.width);
                row[x * 2] = toU(c);
                row[x * 2 + 1] = toV(c);
            }
        }
    }
}

// Per frame: copy the background, then stamp the moving bar and the counters.
void TestPattern::render(std::uint64_t frame, std::uint32_t stamp10us, BYTE* scanline0, LONG pitch) const {
    const bool nv12 = isNv12(format_);
    for (UINT32 y = 0; y < rows_; ++y) {
        std::memcpy(scanline0 + static_cast<ptrdiff_t>(y) * pitch,
                    background_.data() + static_cast<std::size_t>(y) * rowBytes_, rowBytes_);
    }

    const UINT32 bytesPerPixel = nv12 ? 1 : 4;
    const BYTE white = nv12 ? 235 : 255;
    const BYTE black = nv12 ? 16 : 0;
    const UINT32 barX = static_cast<UINT32>((frame * 8) % format_.width);
    const UINT32 barEnd = std::min(barX + kBarWidth, format_.width);
    const std::uint32_t values[kRows] = {static_cast<std::uint32_t>(frame), stamp10us};

    for (UINT32 y = 0; y < format_.height; ++y) {
        BYTE* row = scanline0 + static_cast<ptrdiff_t>(y) * pitch;
        std::memset(row + barX * bytesPerPixel, white, (barEnd - barX) * bytesPerPixel);
        if (y < kBlock * kRows) {
            const std::uint32_t value = values[y / kBlock];
            for (UINT32 bit = 0; bit < kBits; ++bit) {
                const bool on = ((value >> (kBits - 1 - bit)) & 1U) != 0;
                std::memset(row + bit * kBlock * bytesPerPixel, on ? white : black, kBlock * bytesPerPixel);
            }
        }
    }
    if (nv12) {
        // Neutral chroma for the bar and the counter blocks.
        BYTE* uv = scanline0 + static_cast<ptrdiff_t>(format_.height) * pitch;
        for (UINT32 y = 0; y < format_.height / 2; ++y) {
            BYTE* row = uv + static_cast<ptrdiff_t>(y) * pitch;
            std::memset(row + (barX & ~1U), 128, (barEnd - (barX & ~1U)));
            if (y < kBlock * kRows / 2) std::memset(row, 128, kBits * kBlock);
        }
    }
}

void TestPattern::renderOffline(BYTE* scanline0, LONG pitch) const {
    const bool nv12 = isNv12(format_);
    for (UINT32 y = 0; y < format_.height; ++y) {
        BYTE* row = scanline0 + static_cast<ptrdiff_t>(y) * pitch;
        if (nv12) {
            std::memset(row, 32, format_.width);
        } else {
            for (UINT32 x = 0; x < format_.width; ++x) {
                row[x * 4 + 0] = 40;
                row[x * 4 + 1] = 24;
                row[x * 4 + 2] = 24;
                row[x * 4 + 3] = 255;
            }
        }
    }
    if (nv12) {
        for (UINT32 y = 0; y < format_.height / 2; ++y) {
            std::memset(scanline0 + static_cast<ptrdiff_t>(format_.height + y) * pitch, 128, format_.width);
        }
    }
}

std::uint32_t decodePatternRow(const BYTE* scanline0, LONG pitch, bool nv12, int row) {
    std::uint32_t value = 0;
    const BYTE* line = scanline0 + static_cast<ptrdiff_t>(row * static_cast<int>(kBlock) + kBlock / 2) * pitch;
    for (UINT32 bit = 0; bit < kBits; ++bit) {
        const UINT32 x = bit * kBlock + kBlock / 2;
        const BYTE level = nv12 ? line[x] : line[x * 4 + 1];
        value = (value << 1) | (level > 128 ? 1U : 0U);
    }
    return value;
}

}  // namespace p4
