// P3 prototype: source side of the frame transport (see transport_protocol.h).
#pragma once

#include "test_pattern.h"
#include "transport_protocol.h"

#include <windows.h>

#include <cstdint>

namespace p4 {

class TransportReader {
public:
    TransportReader() = default;
    ~TransportReader();
    TransportReader(const TransportReader&) = delete;
    TransportReader& operator=(const TransportReader&) = delete;

    // Opens the producer's section and event in `session` (rate-limited retries).
    // Once open, they stay open: a restarted producer reopens the same objects.
    bool connect(DWORD session);
    [[nodiscard]] bool connected() const noexcept { return block_ != nullptr; }
    [[nodiscard]] bool producerAlive() const noexcept;

    // Tells the producer what the consumer negotiated (or that it stopped).
    void announce(const FrameFormat& format, bool streaming);

    // Waits up to `timeoutMs` for a frame newer than `lastSeq`. Returns true if one exists.
    bool waitForFrame(std::uint64_t lastSeq, DWORD timeoutMs) const;

    struct Frame {
        std::uint64_t seq = 0;
        std::uint64_t publishUs = 0;
    };
    enum class ReadResult { Ok, Mismatch, Unavailable };
    // Copies the newest frame if it matches `expected`; validates everything it
    // reads. On Mismatch (producer not yet switched to the negotiated format),
    // frame->seq still names the frame that was skipped.
    ReadResult readLatest(const FrameFormat& expected, BYTE* scanline0, LONG pitch, Frame* frame) const;

    [[nodiscard]] danji::vcam::transport::ConsumerStatus* consumer() const noexcept {
        return block_ ? &block_->consumer : nullptr;
    }

private:
    HANDLE                                  section_ = nullptr;
    HANDLE                                  event_ = nullptr;
    void*                                   view_ = nullptr;
    danji::vcam::transport::ControlBlock*   block_ = nullptr;
    ULONGLONG                               lastAttemptMs_ = 0;
};

}  // namespace p4
