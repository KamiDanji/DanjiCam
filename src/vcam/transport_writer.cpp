#include <danji/vcam/transport_writer.h>

#include <windows.h>
#include <sddl.h>

#include <atomic>
#include <cstring>
#include <format>

namespace danji::vcam {

namespace tp = transport;

namespace {

// "D:P(A;;GA;;;SY)(A;;GA;;;<user>)(A;;GA;;;LS)": SYSTEM, the user who runs the app
// and LocalService (the Frame Server host of the source). P3 granted interactive
// users; production narrows it to the owner.
Result<std::wstring> securityDescriptor() {
    HANDLE token = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return makeHResultError(HRESULT_FROM_WIN32(::GetLastError()), "OpenProcessToken");
    }
    alignas(TOKEN_USER) std::byte buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD size = 0;
    const BOOL ok = ::GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size);
    ::CloseHandle(token);
    if (!ok) return makeHResultError(HRESULT_FROM_WIN32(::GetLastError()), "GetTokenInformation(TokenUser)");
    wchar_t* sid = nullptr;
    if (!::ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid, &sid)) {
        return makeHResultError(HRESULT_FROM_WIN32(::GetLastError()), "ConvertSidToStringSid");
    }
    std::wstring sddl = std::format(L"D:P(A;;GA;;;SY)(A;;GA;;;{})(A;;GA;;;LS)", sid);
    ::LocalFree(sid);
    return sddl;
}

}  // namespace

struct TransportWriter::Impl {
    HANDLE            section = nullptr;
    HANDLE            event = nullptr;
    void*             view = nullptr;
    tp::ControlBlock* block = nullptr;
    std::wstring      sectionName;
    std::uint64_t     seq = 0;
    std::uint32_t     writingSlot = tp::kSlotCount;  // kSlotCount: none
    std::uint64_t     writingLock = 0;

    ~Impl() {
        if (block != nullptr) block->producer.heartbeatUs.store(0, std::memory_order_release);
        if (view != nullptr) ::UnmapViewOfFile(view);
        if (section != nullptr) ::CloseHandle(section);
        if (event != nullptr) ::CloseHandle(event);
    }
};

Result<std::unique_ptr<TransportWriter>> TransportWriter::create(const TransportWriterOptions& options) {
    auto sddl = securityDescriptor();
    if (!sddl) return std::unexpected(sddl.error());
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl->c_str(), SDDL_REVISION_1, &sd, nullptr)) {
        return makeHResultError(HRESULT_FROM_WIN32(::GetLastError()), "security descriptor");
    }
    SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};

    std::unique_ptr<TransportWriter> writer(new TransportWriter());
    writer->impl_ = std::make_unique<Impl>();
    Impl& s = *writer->impl_;
    s.sectionName = std::format(L"Local\\{}{}", tp::kSectionName, options.nameSuffix);
    s.section = ::CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE,
                                     static_cast<DWORD>(tp::kSectionBytes >> 32),
                                     static_cast<DWORD>(tp::kSectionBytes & 0xFFFFFFFFu), s.sectionName.c_str());
    const DWORD sectionError = ::GetLastError();
    const std::wstring eventName = std::format(L"Local\\{}{}", tp::kFrameEventName, options.nameSuffix);
    s.event = ::CreateEventW(&sa, FALSE, FALSE, eventName.c_str());
    const DWORD eventError = ::GetLastError();
    ::LocalFree(sd);
    if (s.section == nullptr) return makeHResultError(HRESULT_FROM_WIN32(sectionError), "create transport section");
    if (s.event == nullptr) return makeHResultError(HRESULT_FROM_WIN32(eventError), "create frame event");
    if (sectionError == ERROR_ALREADY_EXISTS) {
        // Another Danji Cam publishes in this session, or a source still holds the
        // section of a producer that just exited. Its layout says which.
        void* view = ::MapViewOfFile(s.section, FILE_MAP_READ, 0, 0, 0);
        const bool alive = view != nullptr && [&] {
            const auto* b = static_cast<const tp::ControlBlock*>(view);
            const std::uint64_t beat = b->producer.heartbeatUs.load(std::memory_order_acquire);
            const std::uint64_t now = tp::nowUs();
            return beat != 0 && beat <= now && now - beat < tp::kProducerTimeoutUs;
        }();
        if (view != nullptr) ::UnmapViewOfFile(view);
        if (alive) return makeError(ErrorCode::DeviceBusy, "another Danji Cam is feeding the virtual camera");
    }
    s.view = ::MapViewOfFile(s.section, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 0);
    if (s.view == nullptr) return makeHResultError(HRESULT_FROM_WIN32(::GetLastError()), "map transport section");
    s.block = static_cast<tp::ControlBlock*>(s.view);

    // (Re)initialize the control block. A source that still has the section open
    // keeps its consumer fields; slots are invalidated by the new sequence.
    tp::ControlBlock& b = *s.block;
    // Sequence numbers continue from an earlier producer's, so a source that kept the
    // section open never sees them go backwards (it waits for seq > its last one).
    s.seq = sectionError == ERROR_ALREADY_EXISTS ? b.producer.latestSeq.load(std::memory_order_relaxed) : 0;
    b.layout = {.magic = tp::kMagic,
                .version = tp::kVersion,
                .headerBytes = tp::kHeaderBytes,
                .slotCount = tp::kSlotCount,
                .slotStride = tp::kSlotStride,
                .reserved = 0,
                .sectionBytes = tp::kSectionBytes};
    b.producer.producerPid.store(::GetCurrentProcessId(), std::memory_order_relaxed);
    b.producer.heartbeatUs.store(tp::nowUs(), std::memory_order_release);
    return writer;
}

TransportWriter::~TransportWriter() = default;

const std::wstring& TransportWriter::sectionName() const noexcept { return impl_->sectionName; }

ConsumerRequest TransportWriter::request() const noexcept {
    const tp::ConsumerStatus& c = impl_->block->consumer;
    ConsumerRequest r;
    // Read the generation around the fields: retry once if the source changed them meanwhile.
    for (int attempt = 0; attempt < 2; ++attempt) {
        const std::uint32_t before = c.requestGeneration.load(std::memory_order_acquire);
        r.streaming = c.streaming.load(std::memory_order_relaxed) == 1;
        r.format = static_cast<tp::PixelFormat>(c.pixelFormat.load(std::memory_order_relaxed));
        r.width = c.width.load(std::memory_order_relaxed);
        r.height = c.height.load(std::memory_order_relaxed);
        r.fpsNumerator = c.fpsNumerator.load(std::memory_order_relaxed);
        r.fpsDenominator = c.fpsDenominator.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        r.generation = c.requestGeneration.load(std::memory_order_relaxed);
        if (r.generation == before) break;
    }
    const std::uint32_t pitch = r.format == tp::PixelFormat::NV12 ? r.width : r.width * 4;
    const bool valid = tp::validateFrame(static_cast<std::uint32_t>(r.format), r.width, r.height, pitch,
                                         tp::frameBytes(r.format, r.width, r.height)) &&
                       r.fpsNumerator > 0 && r.fpsNumerator <= 240'000 && r.fpsDenominator > 0;
    if (!valid) {
        const std::uint32_t generation = r.generation;
        r = {};
        r.generation = generation;
    }
    return r;
}

ConsumerCounters TransportWriter::counters() const noexcept {
    const tp::ConsumerStatus& c = impl_->block->consumer;
    ConsumerCounters out;
    out.delivered = c.framesDelivered.load(std::memory_order_relaxed);
    out.skipped = c.framesSkipped.load(std::memory_order_relaxed);
    out.repeated = c.framesRepeated.load(std::memory_order_relaxed);
    out.offline = c.framesOffline.load(std::memory_order_relaxed);
    out.latencyMaxUs = c.latencyMaxUs.load(std::memory_order_relaxed);
    if (out.delivered > 0) {
        out.latencyMeanUs = static_cast<double>(c.latencySumUs.load(std::memory_order_relaxed)) /
                            static_cast<double>(out.delivered);
    }
    return out;
}

bool TransportWriter::consumerAlive() const noexcept {
    const tp::ConsumerStatus& c = impl_->block->consumer;
    const std::uint64_t beat = c.heartbeatUs.load(std::memory_order_acquire);
    const std::uint64_t now = tp::nowUs();
    return c.streaming.load(std::memory_order_relaxed) == 1 && beat != 0 && beat <= now &&
           now - beat < tp::kProducerTimeoutUs;
}

std::span<std::byte> TransportWriter::beginFrame(tp::PixelFormat format, std::uint32_t width,
                                                 std::uint32_t height) noexcept {
    Impl& s = *impl_;
    const std::uint32_t bytes = tp::frameBytes(format, width, height);
    const std::uint32_t pitch = format == tp::PixelFormat::NV12 ? width : width * 4;
    if (s.writingSlot != tp::kSlotCount ||
        !tp::validateFrame(static_cast<std::uint32_t>(format), width, height, pitch, bytes)) {
        return {};
    }
    // Never the slot the source may be reading (the latest).
    const std::uint32_t slotIndex = (s.block->producer.latestSlot.load(std::memory_order_relaxed) + 1) % tp::kSlotCount;
    tp::SlotHeader& slot = s.block->slots[slotIndex];
    s.writingLock = slot.lock.load(std::memory_order_relaxed) | 1U;  // odd: being written
    slot.lock.store(s.writingLock, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    slot.pixelFormat.store(static_cast<std::uint32_t>(format), std::memory_order_relaxed);
    slot.width.store(width, std::memory_order_relaxed);
    slot.height.store(height, std::memory_order_relaxed);
    slot.pitch.store(pitch, std::memory_order_relaxed);
    slot.bytes.store(bytes, std::memory_order_relaxed);
    s.writingSlot = slotIndex;
    return {tp::slotData(s.view, slotIndex), bytes};
}

void TransportWriter::endFrame() noexcept {
    Impl& s = *impl_;
    if (s.writingSlot == tp::kSlotCount) return;
    tp::SlotHeader& slot = s.block->slots[s.writingSlot];
    const std::uint64_t seq = ++s.seq;
    const std::uint64_t now = tp::nowUs();
    slot.seq.store(seq, std::memory_order_relaxed);
    slot.publishUs.store(now, std::memory_order_relaxed);
    slot.lock.store(s.writingLock + 1, std::memory_order_release);  // even: complete
    s.block->producer.latestSlot.store(s.writingSlot, std::memory_order_release);
    s.block->producer.latestSeq.store(seq, std::memory_order_release);
    s.block->producer.heartbeatUs.store(now, std::memory_order_release);
    s.writingSlot = tp::kSlotCount;
    ::SetEvent(s.event);
}

void TransportWriter::heartbeat() noexcept {
    impl_->block->producer.heartbeatUs.store(tp::nowUs(), std::memory_order_release);
}

}  // namespace danji::vcam
