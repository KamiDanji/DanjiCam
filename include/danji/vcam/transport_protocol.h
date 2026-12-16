// Frame transport between the producer (danjicam.exe, user session) and the
// virtual camera source (danjicam_vcam.dll in the Frame Server: LocalService,
// session 0). ADR-0005, proven in P3 (docs/prototypes/P3.md). Both binaries
// include it; it depends on the standard library only.
//
// Layout of the shared section (created by the producer):
//   [0, kHeaderBytes)                       ControlBlock
//   [kHeaderBytes + i * kSlotStride, ...)   pixel data of slot i (tightly packed)
//
// Producer publishes a frame:  slot.lock odd -> write pixels + metadata ->
//   slot.lock even -> producer.latestSlot/latestSeq -> SetEvent(frame ready).
// Source reads: latestSlot -> lock (must be even) -> copy -> lock unchanged?
// The source never trusts the producer: every field is validated (validate*).
#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <type_traits>

// Cache-line alignment separates producer- and consumer-written fields; the
// resulting padding is intended.
#pragma warning(push)
#pragma warning(disable : 4324)

namespace danji::vcam::transport {

inline constexpr std::uint32_t kMagic = 0x43564A44;  // "DJVC"
inline constexpr std::uint32_t kVersion = 1;
inline constexpr std::uint32_t kSlotCount = 3;
inline constexpr std::uint32_t kMaxWidth = 1920;
inline constexpr std::uint32_t kMaxHeight = 1080;
inline constexpr std::uint32_t kMaxFrameBytes = kMaxWidth * kMaxHeight * 4;  // RGB32
inline constexpr std::uint32_t kHeaderBytes = 4096;
inline constexpr std::uint32_t kSlotStride = (kMaxFrameBytes + 4095U) & ~4095U;
inline constexpr std::uint64_t kSectionBytes =
    kHeaderBytes + static_cast<std::uint64_t>(kSlotCount) * kSlotStride;

// Object names, in the producer's session namespace. The producer creates
// "Local\<name>"; the source (session 0) opens "Session\<id>\<name>".
inline constexpr wchar_t kSectionName[] = L"DanjiCamTransport.v1";
inline constexpr wchar_t kFrameEventName[] = L"DanjiCamFrameReady.v1";

// The producer is considered gone when its heartbeat is older than this.
inline constexpr std::uint64_t kProducerTimeoutUs = 500'000;

// Both processes stamp with this clock (QPC on MSVC: one timeline machine-wide).
[[nodiscard]] inline std::uint64_t nowUs() noexcept {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

enum class PixelFormat : std::uint32_t { None = 0, NV12 = 1, RGB32 = 2 };

static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

// Written by the producer.
struct alignas(64) ProducerStatus {
    std::atomic<std::uint64_t> heartbeatUs;  // QPC in microseconds
    std::atomic<std::uint64_t> latestSeq;    // 0 = no frame yet
    std::atomic<std::uint32_t> latestSlot;
    std::atomic<std::uint32_t> producerPid;
};

// Written by the source: what the consumer negotiated, and delivery counters.
struct alignas(64) ConsumerStatus {
    std::atomic<std::uint32_t> streaming;          // 1 while a consumer is started
    std::atomic<std::uint32_t> requestGeneration;  // bumped after the fields below change
    std::atomic<std::uint32_t> pixelFormat;        // PixelFormat
    std::atomic<std::uint32_t> width;
    std::atomic<std::uint32_t> height;
    std::atomic<std::uint32_t> fpsNumerator;
    std::atomic<std::uint32_t> fpsDenominator;
    std::atomic<std::uint32_t> sourcePid;
    std::atomic<std::uint64_t> heartbeatUs;
    std::atomic<std::uint64_t> framesDelivered;    // producer frames delivered
    std::atomic<std::uint64_t> framesSkipped;      // producer frames never delivered
    std::atomic<std::uint64_t> framesRepeated;     // no new frame in time: last one re-sent
    std::atomic<std::uint64_t> framesOffline;      // offline pattern delivered
    std::atomic<std::uint64_t> latencySumUs;       // publish -> sample queued
    std::atomic<std::uint64_t> latencyMaxUs;
};

struct alignas(64) SlotHeader {
    std::atomic<std::uint64_t> lock;  // seqlock: odd while the producer writes
    std::atomic<std::uint64_t> seq;
    std::atomic<std::uint64_t> publishUs;
    std::atomic<std::uint32_t> pixelFormat;
    std::atomic<std::uint32_t> width;
    std::atomic<std::uint32_t> height;
    std::atomic<std::uint32_t> pitch;
    std::atomic<std::uint32_t> bytes;
};

// Written once by the producer; the source copies it once and validates the copy.
struct Layout {
    std::uint32_t magic;
    std::uint32_t version;
    std::uint32_t headerBytes;
    std::uint32_t slotCount;
    std::uint32_t slotStride;
    std::uint32_t reserved;
    std::uint64_t sectionBytes;
};
static_assert(std::is_trivially_copyable_v<Layout>);

struct ControlBlock {
    Layout         layout;
    ProducerStatus producer;
    ConsumerStatus consumer;
    SlotHeader     slots[kSlotCount];
};
static_assert(sizeof(ControlBlock) <= kHeaderBytes);

[[nodiscard]] inline std::byte* slotData(void* base, std::uint32_t slot) noexcept {
    return static_cast<std::byte*>(base) + kHeaderBytes + static_cast<std::size_t>(slot) * kSlotStride;
}

[[nodiscard]] constexpr std::uint32_t frameBytes(PixelFormat format, std::uint32_t width,
                                                 std::uint32_t height) noexcept {
    return format == PixelFormat::NV12 ? width * height * 3 / 2
           : format == PixelFormat::RGB32 ? width * height * 4
                                          : 0;
}

// Source side: is this a section we understand, of the size we mapped?
[[nodiscard]] constexpr bool validateLayout(const Layout& block, std::uint64_t mappedBytes) noexcept {
    return block.magic == kMagic && block.version == kVersion && block.headerBytes == kHeaderBytes &&
           block.slotCount == kSlotCount && block.slotStride == kSlotStride &&
           block.sectionBytes == kSectionBytes && mappedBytes >= kSectionBytes;
}

// Source side: are a slot's metadata self-consistent and within bounds?
[[nodiscard]] constexpr bool validateFrame(std::uint32_t pixelFormat, std::uint32_t width, std::uint32_t height,
                                           std::uint32_t pitch, std::uint32_t bytes) noexcept {
    const auto format = static_cast<PixelFormat>(pixelFormat);
    if (format != PixelFormat::NV12 && format != PixelFormat::RGB32) return false;
    if (width == 0 || height == 0 || width > kMaxWidth || height > kMaxHeight) return false;
    if (format == PixelFormat::NV12 && ((width | height) & 1U) != 0) return false;
    const std::uint32_t rowBytes = format == PixelFormat::NV12 ? width : width * 4;
    if (pitch != rowBytes) return false;  // v1: tightly packed only
    return bytes == frameBytes(format, width, height) && bytes <= kSlotStride;
}

}  // namespace danji::vcam::transport

#pragma warning(pop)
