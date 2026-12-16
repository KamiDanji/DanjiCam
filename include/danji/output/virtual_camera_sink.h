// Danji Cam — the virtual camera sink (M4.3, ADR-0005): the routed output frame,
// converted on the GPU to the format the camera's consumer negotiated, read back
// without stalling (3 staging textures, polled) and published to the transport
// that danjicam_vcam.dll reads. Contract: docs/api/output.md.
//
// Nothing is converted or read back while no consumer is streaming. Steady state:
// no allocation and no texture creation in push(); textures are made only when
// the consumer's format changes.
#pragma once

#include <danji/core/types.h>
#include <danji/gpu/gpu_device.h>
#include <danji/output/output.h>
#include <danji/vcam/transport_writer.h>

#include <cstdint>
#include <memory>
#include <string>

namespace danji::output {

struct VirtualCameraSinkOptions {
    std::wstring nameSuffix;  // tests: TransportWriterOptions::nameSuffix
};

struct VirtualCameraSinkStatus {
    bool                   streaming = false;  // a consumer is started and alive
    vcam::ConsumerRequest  request{};          // what it negotiated
    vcam::ConsumerCounters counters{};         // delivery counters kept by the source
    std::uint64_t          published = 0;      // frames handed to the transport
    std::uint64_t          readbackBusy = 0;   // frames skipped: every staging texture still in flight
};

class VirtualCameraSink final : public IVideoSink {
public:
    // DeviceBusy if another Danji Cam already feeds the camera in this session.
    [[nodiscard]] static Result<std::unique_ptr<VirtualCameraSink>> create(gpu::GpuDevice& device,
                                                                           const VirtualCameraSinkOptions& options = {});
    ~VirtualCameraSink() override;

    Result<void> open(const OutputFormat& format) override;
    void push(const gpu::GpuFrame& frame, const OutputFrameInfo& info) override;
    void close() noexcept override;
    [[nodiscard]] bool connected() const noexcept override;  // a consumer is streaming

    // Thread-safe.
    [[nodiscard]] VirtualCameraSinkStatus status() const;

private:
    VirtualCameraSink();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace danji::output
