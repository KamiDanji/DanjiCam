// Producer side of the virtual camera transport (ADR-0005, P3): danjicam.exe
// creates the shared section and frame event in its session, learns the format
// the consumer negotiated, and publishes frames into it. The media source reads
// them (src/vcam/transport_reader.h). One writer per session: a second Danji Cam
// fails with DeviceBusy.
#pragma once

#include <danji/core/types.h>
#include <danji/vcam/transport_protocol.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace danji::vcam {

// What the consumer (Discord, the Camera app, ...) asked for, as the source reported it.
struct ConsumerRequest {
    bool                   streaming = false;
    transport::PixelFormat format = transport::PixelFormat::None;
    std::uint32_t          width = 0, height = 0;
    std::uint32_t          fpsNumerator = 0, fpsDenominator = 1;
    std::uint32_t          generation = 0;  // changes whenever the fields above change
    friend bool operator==(const ConsumerRequest&, const ConsumerRequest&) = default;
};

// Delivery counters kept by the source.
struct ConsumerCounters {
    std::uint64_t delivered = 0, skipped = 0, repeated = 0, offline = 0;
    std::uint64_t latencyMaxUs = 0;
    double        latencyMeanUs = 0;
};

struct TransportWriterOptions {
    // Appended to the object names (tests use a unique suffix; the product uses none).
    std::wstring nameSuffix;
};

class TransportWriter {
public:
    [[nodiscard]] static Result<std::unique_ptr<TransportWriter>> create(const TransportWriterOptions& options = {});
    ~TransportWriter();
    TransportWriter(const TransportWriter&) = delete;
    TransportWriter& operator=(const TransportWriter&) = delete;

    // The consumer's negotiated format, validated (a bad value reads as not streaming).
    [[nodiscard]] ConsumerRequest request() const noexcept;
    [[nodiscard]] ConsumerCounters counters() const noexcept;
    // True while the source's heartbeat is fresh (a consumer is attached and started).
    [[nodiscard]] bool consumerAlive() const noexcept;

    // Starts a frame: returns the slot's bytes (frameBytes(format, w, h), tightly
    // packed) or an empty span if the format is invalid. Exactly one endFrame()
    // must follow a non-empty beginFrame(). No allocation.
    [[nodiscard]] std::span<std::byte> beginFrame(transport::PixelFormat format, std::uint32_t width,
                                                  std::uint32_t height) noexcept;
    // Publishes the frame started by beginFrame and signals the source.
    void endFrame() noexcept;
    // Says the app is alive (the source shows the offline frame 500 ms after the
    // last heartbeat). endFrame() also beats; call this on ticks without a frame.
    void heartbeat() noexcept;

    [[nodiscard]] const std::wstring& sectionName() const noexcept;

private:
    TransportWriter() = default;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace danji::vcam
