#include "transport_reader.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>

namespace danji::vcam {

namespace tp = transport;

namespace {

// Is every row of the copy inside the destination buffer?
bool fits(const FrameDestination& dst, std::uint32_t rows, std::uint32_t rowBytes) noexcept {
    if (dst.scanline0 == nullptr || dst.bufferStart == nullptr || rows == 0) return false;
    const std::ptrdiff_t absPitch = dst.pitch < 0 ? -dst.pitch : dst.pitch;
    if (absPitch < static_cast<std::ptrdiff_t>(rowBytes)) return false;
    const auto start = reinterpret_cast<std::uintptr_t>(dst.bufferStart);
    const auto first = reinterpret_cast<std::uintptr_t>(dst.scanline0);
    if (first < start || first - start > dst.bufferBytes) return false;
    const std::uintptr_t firstOffset = first - start;
    // Offsets of the top and bottom rows from bufferStart, computed without overflow.
    const auto span = static_cast<std::uintptr_t>(absPitch) * (rows - 1);
    std::uintptr_t highest = firstOffset;  // the row with the highest address
    if (dst.pitch >= 0) {
        if (span > dst.bufferBytes) return false;
        highest = firstOffset + span;
    } else if (span > firstOffset) {
        return false;  // the bottom row would lie before bufferStart
    }
    return highest <= dst.bufferBytes && dst.bufferBytes - highest >= rowBytes;
}

}  // namespace

TransportReader::~TransportReader() { reset(); }

void TransportReader::reset() noexcept {
    if (view_ != nullptr && ownsView_) ::UnmapViewOfFile(view_);
    if (section_ != nullptr) ::CloseHandle(section_);
    if (event_ != nullptr) ::CloseHandle(event_);
    view_ = section_ = event_ = nullptr;
    block_ = nullptr;
    ownsView_ = false;
}

bool TransportReader::connect(unsigned long session, const std::wstring& nameSuffix) {
    if (block_ != nullptr) return true;
    const std::uint64_t now = ::GetTickCount64();
    if (lastAttemptMs_ != 0 && now - lastAttemptMs_ < 500) return false;
    lastAttemptMs_ = now;

    wchar_t name[160];
    swprintf_s(name, L"Session\\%lu\\%s%s", session, tp::kSectionName, nameSuffix.c_str());
    HANDLE section = ::OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name);
    if (section == nullptr) return false;
    void* view = ::MapViewOfFile(section, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 0);
    MEMORY_BASIC_INFORMATION info{};
    if (view == nullptr || ::VirtualQuery(view, &info, sizeof(info)) == 0) {
        if (view != nullptr) ::UnmapViewOfFile(view);
        ::CloseHandle(section);
        return false;
    }
    swprintf_s(name, L"Session\\%lu\\%s%s", session, tp::kFrameEventName, nameSuffix.c_str());
    HANDLE event = ::OpenEventW(SYNCHRONIZE, FALSE, name);
    section_ = section;
    event_ = event;
    if (!attach(view, info.RegionSize) || event == nullptr) {
        ::UnmapViewOfFile(view);
        reset();
        return false;
    }
    ownsView_ = true;
    return true;
}

bool TransportReader::attach(void* view, std::uint64_t mappedBytes) {
    if (view == nullptr || mappedBytes < tp::kSectionBytes) return false;
    // Plain fields: read once, here. Afterwards only compile-time constants are used.
    tp::Layout layout;
    std::memcpy(&layout, view, sizeof(layout));
    if (!tp::validateLayout(layout, mappedBytes)) return false;
    view_ = view;
    block_ = static_cast<tp::ControlBlock*>(view);
    block_->consumer.sourcePid.store(::GetCurrentProcessId(), std::memory_order_relaxed);
    return true;
}

bool TransportReader::producerAlive(std::uint64_t nowUs) const noexcept {
    if (block_ == nullptr) return false;
    const std::uint64_t beat = block_->producer.heartbeatUs.load(std::memory_order_acquire);
    return beat != 0 && nowUs >= beat && nowUs - beat < tp::kProducerTimeoutUs;
}

void TransportReader::announce(const FrameFormat& format, bool streaming, std::uint64_t nowUs) noexcept {
    if (block_ == nullptr) return;
    auto& c = block_->consumer;
    c.pixelFormat.store(static_cast<std::uint32_t>(format.format), std::memory_order_relaxed);
    c.width.store(format.width, std::memory_order_relaxed);
    c.height.store(format.height, std::memory_order_relaxed);
    c.fpsNumerator.store(format.fpsNumerator, std::memory_order_relaxed);
    c.fpsDenominator.store(format.fpsDenominator, std::memory_order_relaxed);
    c.streaming.store(streaming ? 1U : 0U, std::memory_order_relaxed);
    c.heartbeatUs.store(nowUs, std::memory_order_relaxed);
    c.requestGeneration.fetch_add(1, std::memory_order_release);
}

void TransportReader::countDelivered(std::uint64_t latencyUs) noexcept {
    if (block_ == nullptr) return;
    auto& c = block_->consumer;
    c.framesDelivered.fetch_add(1, std::memory_order_relaxed);
    c.latencySumUs.fetch_add(latencyUs, std::memory_order_relaxed);
    if (latencyUs > c.latencyMaxUs.load(std::memory_order_relaxed)) {
        c.latencyMaxUs.store(latencyUs, std::memory_order_relaxed);
    }
    c.heartbeatUs.store(tp::nowUs(), std::memory_order_relaxed);
}

void TransportReader::countRepeated() noexcept {
    if (block_ == nullptr) return;
    block_->consumer.framesRepeated.fetch_add(1, std::memory_order_relaxed);
    block_->consumer.heartbeatUs.store(tp::nowUs(), std::memory_order_relaxed);
}

void TransportReader::countOffline() noexcept {
    if (block_ == nullptr) return;
    block_->consumer.framesOffline.fetch_add(1, std::memory_order_relaxed);
    block_->consumer.heartbeatUs.store(tp::nowUs(), std::memory_order_relaxed);
}

void TransportReader::countSkipped(std::uint64_t frames) noexcept {
    if (block_ != nullptr) block_->consumer.framesSkipped.fetch_add(frames, std::memory_order_relaxed);
}

bool TransportReader::waitForFrame(std::uint64_t lastSeq, std::uint32_t timeoutMs) const noexcept {
    if (block_ == nullptr) return false;
    if (block_->producer.latestSeq.load(std::memory_order_acquire) > lastSeq) return true;
    if (event_ != nullptr) ::WaitForSingleObject(event_, timeoutMs);
    return block_->producer.latestSeq.load(std::memory_order_acquire) > lastSeq;
}

TransportReader::ReadResult TransportReader::readLatest(const FrameFormat& expected, const FrameDestination& dst,
                                                       std::uint64_t nowUs, Frame* frame) const noexcept {
    if (block_ == nullptr || frame == nullptr) return ReadResult::Unavailable;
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
    const std::uint64_t seq = slot.seq.load(std::memory_order_relaxed);
    const std::uint64_t publishUs = slot.publishUs.load(std::memory_order_relaxed);
    if (!tp::validateFrame(format, width, height, srcPitch, bytes)) return ReadResult::Unavailable;
    if (static_cast<tp::PixelFormat>(format) != expected.format || width != expected.width ||
        height != expected.height) {
        frame->seq = seq;
        return ReadResult::Mismatch;
    }
    // A frame left from before a producer restart is stale, not live.
    if (publishUs > nowUs || nowUs - publishUs > tp::kProducerTimeoutUs) return ReadResult::Unavailable;

    // From here only validated locals: rows * srcPitch == bytes <= kSlotStride.
    const std::uint32_t rows = static_cast<tp::PixelFormat>(format) == tp::PixelFormat::NV12 ? height * 3 / 2 : height;
    if (!fits(dst, rows, srcPitch)) return ReadResult::Unavailable;
    const std::byte* src = tp::slotData(view_, slotIndex);
    std::byte*       out = dst.scanline0;
    for (std::uint32_t row = 0; row < rows; ++row) {
        std::memcpy(out, src, srcPitch);
        src += srcPitch;
        out += dst.pitch;
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    if (slot.lock.load(std::memory_order_relaxed) != before) return ReadResult::Unavailable;  // torn

    frame->seq = seq;
    frame->publishUs = publishUs;
    return ReadResult::Ok;
}

}  // namespace danji::vcam
