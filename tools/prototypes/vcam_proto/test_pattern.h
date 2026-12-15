// P3/P4 prototype: test pattern shared by the producer (live frames) and the
// source (offline frame). Compiled into each binary (they use different CRTs).
#pragma once

#include <windows.h>
#include <mfapi.h>

#include <cstdint>
#include <vector>

namespace p4 {

struct FrameFormat {
    GUID   subtype{};  // MFVideoFormat_NV12 or MFVideoFormat_RGB32
    UINT32 width = 0;
    UINT32 height = 0;
    UINT32 rateNumerator = 0;
    UINT32 rateDenominator = 1;
};

// Colour bars and a white bar moving 8 px per frame. Two rows of 32 black/white
// 16x16 blocks in the top-left corner (bit 31 first) carry the frame number
// (row 0) and the producer's publish time in units of 10 us, low 32 bits (row 1),
// so a consumer can count drops and measure end-to-end latency.
class TestPattern {
public:
    void configure(const FrameFormat& format);
    void render(std::uint64_t frameNumber, std::uint32_t stamp10us, BYTE* scanline0, LONG pitch) const;
    // Dark frame with no counters: "Danji Cam offline".
    void renderOffline(BYTE* scanline0, LONG pitch) const;

    [[nodiscard]] const FrameFormat& format() const noexcept { return format_; }

private:
    FrameFormat       format_{};
    UINT32            rowBytes_ = 0;
    UINT32            rows_ = 0;
    std::vector<BYTE> background_;
};

// Decodes row `row` (0 = frame number, 1 = stamp) from a frame. `pitch` in bytes.
[[nodiscard]] std::uint32_t decodePatternRow(const BYTE* scanline0, LONG pitch, bool nv12, int row);

// QPC now, in microseconds.
[[nodiscard]] inline std::uint64_t nowUs() noexcept {
    static const LONGLONG frequency = [] {
        LARGE_INTEGER f;
        ::QueryPerformanceFrequency(&f);
        return f.QuadPart;
    }();
    LARGE_INTEGER now;
    ::QueryPerformanceCounter(&now);
    return static_cast<std::uint64_t>(now.QuadPart / frequency) * 1'000'000ULL +
           static_cast<std::uint64_t>(now.QuadPart % frequency) * 1'000'000ULL / static_cast<std::uint64_t>(frequency);
}

}  // namespace p4
