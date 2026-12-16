// Source side of the virtual camera transport (ADR-0005, P3). Used by
// danjicam_vcam.dll inside the Frame Server (LocalService, session 0).
//
// Security: the section is written by a user process, so nothing read from it is
// trusted (ARCHITECTURE §10). Every field is loaded once into a local, validated,
// and only then used; copies are bounded by compile-time constants and by the
// caller's buffer. A hostile producer can make frames fail, never make the reader
// read or write out of bounds. tests/unit/vcam/transport_reader_test.cpp attacks it.
#pragma once

#include <danji/vcam/transport_protocol.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace danji::vcam {

struct FrameFormat {
    transport::PixelFormat format = transport::PixelFormat::None;
    std::uint32_t          width = 0, height = 0;
    std::uint32_t          fpsNumerator = 0, fpsDenominator = 1;
};

// Where the source wants a frame: `scanline0` is the top row, `pitch` may be
// negative (bottom-up buffers); every byte written lies in [bufferStart, bufferStart + bufferBytes).
struct FrameDestination {
    std::byte*     scanline0 = nullptr;
    std::ptrdiff_t pitch = 0;
    std::byte*     bufferStart = nullptr;
    std::size_t    bufferBytes = 0;
};

// True if `rows` rows of `rowBytes` bytes, starting at dst.scanline0 and `dst.pitch`
// apart, all lie inside the destination buffer.
[[nodiscard]] bool destinationFits(const FrameDestination& dst, std::uint32_t rows, std::uint32_t rowBytes) noexcept;

class TransportReader {
public:
    TransportReader() = default;
    ~TransportReader();
    TransportReader(const TransportReader&) = delete;
    TransportReader& operator=(const TransportReader&) = delete;

    // Opens the producer's section and event in `session` ("Session\<id>\..."),
    // at most every 500 ms. Once open they stay open: a restarted producer in the
    // same session recreates the same objects only after the source lets go, so
    // the source reconnects when the producer stays dead (see reset()).
    bool connect(unsigned long session, const std::wstring& nameSuffix = {});
    // Tests: reads an existing mapping (not owned). Validates the layout.
    bool attach(void* view, std::uint64_t mappedBytes);
    void reset() noexcept;
    [[nodiscard]] bool connected() const noexcept { return block_ != nullptr; }

    [[nodiscard]] bool producerAlive(std::uint64_t nowUs) const noexcept;
    // Tells the producer what the consumer negotiated (or that it stopped).
    void announce(const FrameFormat& format, bool streaming, std::uint64_t nowUs) noexcept;
    // Counters for the producer's statistics.
    void countDelivered(std::uint64_t latencyUs) noexcept;
    void countRepeated() noexcept;
    void countOffline() noexcept;
    void countSkipped(std::uint64_t frames) noexcept;

    // Waits up to `timeoutMs` for a frame newer than `lastSeq`.
    bool waitForFrame(std::uint64_t lastSeq, std::uint32_t timeoutMs) const noexcept;

    struct Frame {
        std::uint64_t seq = 0;
        std::uint64_t publishUs = 0;
    };
    enum class ReadResult { Ok, Mismatch, Unavailable };
    // Copies the newest frame if it matches `expected` and is fresh. Mismatch: the
    // producer has not switched to the negotiated format yet (frame->seq is set).
    ReadResult readLatest(const FrameFormat& expected, const FrameDestination& dst, std::uint64_t nowUs,
                          Frame* frame) const noexcept;

private:
    void*                  section_ = nullptr;  // HANDLE
    void*                  event_ = nullptr;    // HANDLE
    void*                  view_ = nullptr;
    bool                   ownsView_ = false;
    transport::ControlBlock* block_ = nullptr;
    std::uint64_t          lastAttemptMs_ = 0;
};

}  // namespace danji::vcam
