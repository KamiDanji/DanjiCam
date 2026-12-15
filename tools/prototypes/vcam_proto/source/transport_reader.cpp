#include "source/transport_reader.h"

#include "proto_shared.h"

#include <mfapi.h>

#include <atomic>
#include <cstdio>

namespace p4 {

namespace tp = danji::vcam::transport;

namespace {

tp::PixelFormat toPixelFormat(const GUID& subtype) {
    if (subtype == MFVideoFormat_NV12) return tp::PixelFormat::NV12;
    if (subtype == MFVideoFormat_RGB32) return tp::PixelFormat::RGB32;
    return tp::PixelFormat::None;
}

}  // namespace

TransportReader::~TransportReader() {
    if (view_ != nullptr) ::UnmapViewOfFile(view_);
    if (section_ != nullptr) ::CloseHandle(section_);
    if (event_ != nullptr) ::CloseHandle(event_);
}

bool TransportReader::connect(DWORD session) {
    if (block_ != nullptr) return true;
    const ULONGLONG now = ::GetTickCount64();
    if (lastAttemptMs_ != 0 && now - lastAttemptMs_ < 500) return false;
    lastAttemptMs_ = now;

    wchar_t name[96];
    swprintf_s(name, L"Session\\%lu\\%s", session, tp::kSectionName);
    HANDLE section = ::OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name);
    if (section == nullptr) return false;
    void* view = ::MapViewOfFile(section, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 0);
    MEMORY_BASIC_INFORMATION info{};
    if (view == nullptr || ::VirtualQuery(view, &info, sizeof(info)) == 0 ||
        !tp::validateLayout(*static_cast<const tp::ControlBlock*>(view), info.RegionSize)) {
        log(L"transport", L"section %s rejected (view=%p)", name, view);
        if (view != nullptr) ::UnmapViewOfFile(view);
        ::CloseHandle(section);
        return false;
    }
    swprintf_s(name, L"Session\\%lu\\%s", session, tp::kFrameEventName);
    HANDLE event = ::OpenEventW(SYNCHRONIZE, FALSE, name);
    if (event == nullptr) {
        ::UnmapViewOfFile(view);
        ::CloseHandle(section);
        return false;
    }
    section_ = section;
    event_ = event;
    view_ = view;
    block_ = static_cast<tp::ControlBlock*>(view);
    block_->consumer.sourcePid.store(::GetCurrentProcessId(), std::memory_order_relaxed);
    log(L"transport", L"connected to session %lu (producer pid %lu)", session,
        block_->producer.producerPid.load(std::memory_order_relaxed));
    return true;
}

bool TransportReader::producerAlive() const noexcept {
    if (block_ == nullptr) return false;
    const std::uint64_t beat = block_->producer.heartbeatUs.load(std::memory_order_acquire);
    const std::uint64_t now = nowUs();
    return beat != 0 && now >= beat && now - beat < tp::kProducerTimeoutUs;
}

void TransportReader::announce(const FrameFormat& format, bool streaming) {
    if (block_ == nullptr) return;
    auto& c = block_->consumer;
    c.pixelFormat.store(static_cast<std::uint32_t>(toPixelFormat(format.subtype)), std::memory_order_relaxed);
    c.width.store(format.width, std::memory_order_relaxed);
    c.height.store(format.height, std::memory_order_relaxed);
    c.fpsNumerator.store(format.rateNumerator, std::memory_order_relaxed);
    c.fpsDenominator.store(format.rateDenominator, std::memory_order_relaxed);
    c.streaming.store(streaming ? 1U : 0U, std::memory_order_relaxed);
    c.heartbeatUs.store(nowUs(), std::memory_order_relaxed);
    c.requestGeneration.fetch_add(1, std::memory_order_release);
}

bool TransportReader::waitForFrame(std::uint64_t lastSeq, DWORD timeoutMs) const {
    if (block_ == nullptr) return false;
    if (block_->producer.latestSeq.load(std::memory_order_acquire) > lastSeq) return true;
    ::WaitForSingleObject(event_, timeoutMs);
    return block_->producer.latestSeq.load(std::memory_order_acquire) > lastSeq;
}

TransportReader::ReadResult TransportReader::readLatest(const FrameFormat& expected, BYTE* scanline0, LONG pitch,
                                                       Frame* frame) const {
    if (block_ == nullptr) return ReadResult::Unavailable;
    const std::uint32_t slotIndex = block_->producer.latestSlot.load(std::memory_order_acquire);
    if (slotIndex >= tp::kSlotCount) return ReadResult::Unavailable;
    const tp::SlotHeader& slot = block_->slots[slotIndex];

    const std::uint64_t before = slot.lock.load(std::memory_order_acquire);
    if ((before & 1U) != 0) return ReadResult::Unavailable;  // being written
    const std::uint32_t format = slot.pixelFormat.load(std::memory_order_relaxed);
    const std::uint32_t width = slot.width.load(std::memory_order_relaxed);
    const std::uint32_t height = slot.height.load(std::memory_order_relaxed);
    const std::uint32_t srcPitch = slot.pitch.load(std::memory_order_relaxed);
    const std::uint32_t bytes = slot.bytes.load(std::memory_order_relaxed);
    if (!tp::validateFrame(format, width, height, srcPitch, bytes)) return ReadResult::Unavailable;
    const std::uint64_t seq = slot.seq.load(std::memory_order_relaxed);
    if (static_cast<tp::PixelFormat>(format) != toPixelFormat(expected.subtype) || width != expected.width ||
        height != expected.height) {
        frame->seq = seq;
        return ReadResult::Mismatch;  // producer has not switched to the negotiated format yet
    }
    const std::uint64_t publishUs = slot.publishUs.load(std::memory_order_relaxed);
    // A frame left over from before a producer restart is stale, not live.
    const std::uint64_t now = nowUs();
    if (publishUs > now || now - publishUs > tp::kProducerTimeoutUs) return ReadResult::Unavailable;

    const UINT32 rows = static_cast<tp::PixelFormat>(format) == tp::PixelFormat::NV12 ? height * 3 / 2 : height;
    if (FAILED(::MFCopyImage(scanline0, pitch, reinterpret_cast<const BYTE*>(tp::slotData(view_, slotIndex)),
                             static_cast<LONG>(srcPitch), srcPitch, rows))) {
        return ReadResult::Unavailable;
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    if (slot.lock.load(std::memory_order_relaxed) != before) return ReadResult::Unavailable;  // torn

    frame->seq = seq;
    frame->publishUs = publishUs;
    return ReadResult::Ok;
}

}  // namespace p4
