// The virtual camera transport (M4.1): writer and reader through real named
// objects, and the reader under attack. The reader runs inside the Frame Server
// and reads memory a user process writes, so a hostile producer must never make
// it read or write out of bounds (ARCHITECTURE §10).
#include "transport_reader.h"

#include <danji/vcam/transport_writer.h>

#include <gtest/gtest.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <format>
#include <memory>
#include <random>
#include <thread>
#include <vector>

namespace danji::vcam {
namespace {

namespace tp = transport;
using enum tp::PixelFormat;

constexpr FrameFormat k1080p60{NV12, 1920, 1080, 60, 1};

std::wstring uniqueSuffix() {
    static std::atomic<int> n{0};
    return std::format(L".test.{}.{}", ::GetCurrentProcessId(), n++);
}

unsigned long currentSession() {
    DWORD session = 0;
    ::ProcessIdToSessionId(::GetCurrentProcessId(), &session);
    return session;
}

// A destination buffer with guard bytes on both sides.
struct GuardedBuffer {
    static constexpr std::size_t kGuard = 4096;
    std::vector<std::byte>       storage;
    std::size_t                  bytes;
    explicit GuardedBuffer(std::size_t size) : storage(size + 2 * kGuard, std::byte{0xAB}), bytes(size) {}
    std::byte* data() { return storage.data() + kGuard; }
    FrameDestination dest(std::ptrdiff_t pitch) {
        return {.scanline0 = pitch >= 0 ? data() : data() + bytes + pitch, .pitch = pitch, .bufferStart = data(),
                .bufferBytes = bytes};
    }
    [[nodiscard]] bool guardsIntact() const {
        auto ok = [](auto first, auto last) { return std::all_of(first, last, [](std::byte b) { return b == std::byte{0xAB}; }); };
        return ok(storage.begin(), storage.begin() + kGuard) && ok(storage.end() - kGuard, storage.end());
    }
};

void publish(TransportWriter& w, const FrameFormat& f, std::byte value) {
    auto span = w.beginFrame(f.format, f.width, f.height);
    ASSERT_FALSE(span.empty());
    std::fill(span.begin(), span.end(), value);
    w.endFrame();
}

TEST(VcamTransport, FramesAndTheNegotiatedFormatCrossProcessesBoundaries) {
    const auto suffix = uniqueSuffix();
    auto writer = TransportWriter::create({.nameSuffix = suffix});
    ASSERT_TRUE(writer.has_value()) << writer.error().message;
    TransportReader reader;
    ASSERT_TRUE(reader.connect(currentSession(), suffix));
    EXPECT_TRUE(reader.producerAlive(tp::nowUs()));

    EXPECT_FALSE((*writer)->request().streaming);
    reader.announce(k1080p60, true, tp::nowUs());
    const ConsumerRequest req = (*writer)->request();
    EXPECT_TRUE(req.streaming);
    EXPECT_EQ(req.format, NV12);
    EXPECT_EQ(req.width, 1920U);
    EXPECT_EQ(req.height, 1080U);
    EXPECT_EQ(req.fpsNumerator, 60U);
    EXPECT_TRUE((*writer)->consumerAlive());

    publish(**writer, k1080p60, std::byte{42});
    ASSERT_TRUE(reader.waitForFrame(0, 100));
    GuardedBuffer           out(1920 * 1080 * 3 / 2);
    TransportReader::Frame  frame;
    ASSERT_EQ(reader.readLatest(k1080p60, out.dest(1920), tp::nowUs(), &frame), TransportReader::ReadResult::Ok);
    EXPECT_EQ(frame.seq, 1U);
    EXPECT_TRUE(std::all_of(out.data(), out.data() + out.bytes, [](std::byte b) { return b == std::byte{42}; }));
    EXPECT_TRUE(out.guardsIntact());
    EXPECT_FALSE(reader.waitForFrame(1, 10));

    reader.countDelivered(700);
    EXPECT_EQ((*writer)->counters().delivered, 1U);
    EXPECT_EQ((*writer)->counters().latencyMaxUs, 700U);
}

TEST(VcamTransport, ReportsMismatchesStaleFramesAndBadDestinations) {
    const auto suffix = uniqueSuffix();
    auto writer = TransportWriter::create({.nameSuffix = suffix});
    ASSERT_TRUE(writer.has_value());
    TransportReader reader;
    ASSERT_TRUE(reader.connect(currentSession(), suffix));
    publish(**writer, {NV12, 1280, 720, 30, 1}, std::byte{7});

    GuardedBuffer          out(1920 * 1080 * 4);
    TransportReader::Frame frame;
    using enum TransportReader::ReadResult;
    EXPECT_EQ(reader.readLatest(k1080p60, out.dest(1920), tp::nowUs(), &frame), Mismatch);
    EXPECT_EQ(frame.seq, 1U);
    const FrameFormat f720{NV12, 1280, 720, 30, 1};
    EXPECT_EQ(reader.readLatest(f720, out.dest(1280), tp::nowUs() + 2'000'000, &frame), Unavailable);  // stale
    EXPECT_EQ(reader.readLatest(f720, out.dest(1000), tp::nowUs(), &frame), Unavailable);  // pitch < row
    GuardedBuffer small(1280 * 720);  // NV12 needs 1.5x
    EXPECT_EQ(reader.readLatest(f720, small.dest(1280), tp::nowUs(), &frame), Unavailable);
    EXPECT_TRUE(small.guardsIntact());
    // Bottom-up destination: rows land in reverse order, inside the buffer.
    GuardedBuffer flipped(1280 * 1080);
    EXPECT_EQ(reader.readLatest(f720, flipped.dest(-1280), tp::nowUs(), &frame), Ok);
    EXPECT_TRUE(flipped.guardsIntact());
    EXPECT_TRUE(out.guardsIntact());
}

TEST(VcamTransport, OneProducerPerSessionAndSequenceNumbersNeverGoBack) {
    const auto suffix = uniqueSuffix();
    TransportReader reader;
    {
        auto first = TransportWriter::create({.nameSuffix = suffix});
        ASSERT_TRUE(first.has_value());
        ASSERT_TRUE(reader.connect(currentSession(), suffix));  // the source keeps the section open
        auto second = TransportWriter::create({.nameSuffix = suffix});
        ASSERT_FALSE(second.has_value());
        EXPECT_EQ(second.error().code, ErrorCode::DeviceBusy);
        publish(**first, k1080p60, std::byte{1});
        publish(**first, k1080p60, std::byte{2});
    }
    EXPECT_FALSE(reader.producerAlive(tp::nowUs()));  // a clean exit clears the heartbeat
    auto restarted = TransportWriter::create({.nameSuffix = suffix});
    ASSERT_TRUE(restarted.has_value()) << restarted.error().message;
    EXPECT_TRUE(reader.producerAlive(tp::nowUs()));
    EXPECT_FALSE(reader.waitForFrame(2, 0));
    publish(**restarted, k1080p60, std::byte{3});
    EXPECT_TRUE(reader.waitForFrame(2, 0));
}

TEST(VcamTransport, InvalidConsumerRequestsReadAsNotStreaming) {
    const auto suffix = uniqueSuffix();
    auto writer = TransportWriter::create({.nameSuffix = suffix});
    ASSERT_TRUE(writer.has_value());
    TransportReader reader;
    ASSERT_TRUE(reader.connect(currentSession(), suffix));
    for (const FrameFormat bad : {FrameFormat{NV12, 3840, 2160, 60, 1}, FrameFormat{NV12, 1921, 1080, 60, 1},
                                  FrameFormat{static_cast<tp::PixelFormat>(9), 640, 480, 30, 1},
                                  FrameFormat{RGB32, 640, 480, 0, 1}, FrameFormat{RGB32, 640, 480, 30, 0}}) {
        reader.announce(bad, true, tp::nowUs());
        EXPECT_FALSE((*writer)->request().streaming) << bad.width << "x" << bad.height;
    }
    EXPECT_TRUE((*writer)->beginFrame(NV12, 3840, 2160).empty());
    EXPECT_TRUE((*writer)->beginFrame(NV12, 641, 480).empty());
}

// A section in plain memory, so a test can write anything into it.
struct FakeSection {
    std::unique_ptr<std::byte[]> memory{new std::byte[tp::kSectionBytes]{}};
    tp::ControlBlock&            block() { return *reinterpret_cast<tp::ControlBlock*>(memory.get()); }
    FakeSection() {
        block().layout = {tp::kMagic, tp::kVersion, tp::kHeaderBytes, tp::kSlotCount, tp::kSlotStride, 0,
                          tp::kSectionBytes};
    }
};

TEST(VcamTransport, RejectsSectionsItDoesNotUnderstand) {
    FakeSection s;
    TransportReader r;
    EXPECT_FALSE(r.attach(s.memory.get(), tp::kSectionBytes - 1));
    for (int field = 0; field < 6; ++field) {
        FakeSection bad;
        auto& l = bad.block().layout;
        (field == 0 ? l.magic : field == 1 ? l.version : field == 2 ? l.headerBytes
         : field == 3 ? l.slotCount : field == 4 ? l.slotStride : l.reserved) += 1;
        if (field == 5) l.sectionBytes += 4096;
        TransportReader reader;
        EXPECT_FALSE(reader.attach(bad.memory.get(), tp::kSectionBytes)) << "field " << field;
    }
    EXPECT_TRUE(r.attach(s.memory.get(), tp::kSectionBytes));
}

// Random and adversarial control blocks: the reader may fail, never overrun.
TEST(VcamTransport, SurvivesHostileControlBlocks) {
    FakeSection     s;
    TransportReader reader;
    ASSERT_TRUE(reader.attach(s.memory.get(), tp::kSectionBytes));
    std::mt19937_64 rng(12345);
    GuardedBuffer   out(1920 * 1080 * 4);
    const std::uint64_t interesting[] = {0, 1, 2, 3, 4, 0xFF, 0xFFFF, 1080, 1920, 1620, 2160, 3840, 4097,
                                          1920ull * 1080 * 3 / 2, 1920ull * 1080 * 4, tp::kSlotStride,
                                          tp::kSlotStride + 1, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF,
                                          0xFFFFFFFFFFFFFFFFull};
    auto value = [&] { return rng() % 3 == 0 ? rng() : interesting[rng() % std::size(interesting)]; };
    auto* bytes = reinterpret_cast<std::uint8_t*>(&s.block().producer);
    const std::size_t region = sizeof(tp::ControlBlock) - offsetof(tp::ControlBlock, producer);
    int ok = 0;
    for (int i = 0; i < 200'000; ++i) {
        // Overwrite 1-4 random 4- or 8-byte fields after the layout with interesting values.
        for (int k = 0, n = 1 + static_cast<int>(rng() % 4); k < n; ++k) {
            const std::size_t at = (rng() % (region / 4)) * 4;
            const std::uint64_t v = value();
            std::memcpy(bytes + at, &v, std::min<std::size_t>(rng() % 2 ? 8 : 4, region - at));
        }
        if (rng() % 4 == 0) {  // sometimes make one slot look plausible
            auto& p = s.block().producer;
            const auto slot = static_cast<std::uint32_t>(rng() % 4);  // 3 is out of range
            p.latestSlot.store(slot);
            if (slot < tp::kSlotCount) {
                auto& h = s.block().slots[slot];
                h.lock.store(rng() % 2 * 2);
                h.pixelFormat.store(1 + rng() % 2);
                h.width.store(static_cast<std::uint32_t>(interesting[rng() % std::size(interesting)]));
                h.height.store(static_cast<std::uint32_t>(interesting[rng() % std::size(interesting)]));
                h.pitch.store(h.pixelFormat.load() == 1 ? h.width.load() : h.width.load() * 4);
                h.bytes.store(tp::frameBytes(static_cast<tp::PixelFormat>(h.pixelFormat.load()), h.width.load(),
                                             h.height.load()));
                h.publishUs.store(tp::nowUs());
            }
        }
        const auto& h = s.block().slots[s.block().producer.latestSlot.load() % tp::kSlotCount];
        const FrameFormat expected{static_cast<tp::PixelFormat>(h.pixelFormat.load()), h.width.load(), h.height.load(), 60, 1};
        const std::ptrdiff_t pitches[] = {static_cast<std::ptrdiff_t>(expected.width), 1920 * 4, -1920 * 4, 0, -1};
        TransportReader::Frame frame;
        if (reader.readLatest(expected, out.dest(pitches[rng() % std::size(pitches)]), tp::nowUs(), &frame) ==
            TransportReader::ReadResult::Ok) {
            ++ok;
        }
        (void)reader.producerAlive(tp::nowUs());
        (void)reader.waitForFrame(value(), 0);
        reader.countDelivered(value());
        ASSERT_TRUE(out.guardsIntact()) << "iteration " << i;
    }
    EXPECT_GT(ok, 100);  // valid frames still come through
}

// The producer rewrites fields while the reader copies (time-of-check to time-of-use).
TEST(VcamTransport, SurvivesFieldsChangingDuringReads) {
    FakeSection     s;
    TransportReader reader;
    ASSERT_TRUE(reader.attach(s.memory.get(), tp::kSectionBytes));
    std::atomic<bool> stop{false};
    std::thread attacker([&] {
        std::mt19937 rng(7);
        while (!stop.load(std::memory_order_relaxed)) {
            auto& p = s.block().producer;
            p.latestSlot.store(rng() % 5);
            auto& h = s.block().slots[rng() % tp::kSlotCount];
            const bool big = rng() % 2;
            h.lock.store(rng() % 3);
            h.pixelFormat.store(big ? 2 : 1);
            h.width.store(big ? 1920 : 640);
            h.height.store(big ? 1080 : 480);
            h.pitch.store(big ? 1920 * 4 : 640);
            h.bytes.store(big ? 1920 * 1080 * 4 : 640 * 480 * 3 / 2);
            h.publishUs.store(tp::nowUs());
        }
    });
    GuardedBuffer out(640 * 720);  // fits small NV12 only
    int           reads = 0;
    const auto    deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (std::chrono::steady_clock::now() < deadline) {
        TransportReader::Frame frame;
        (void)reader.readLatest({NV12, 640, 480, 30, 1}, out.dest(640), tp::nowUs(), &frame);
        (void)reader.readLatest({RGB32, 1920, 1080, 30, 1}, out.dest(1920 * 4), tp::nowUs(), &frame);
        ++reads;
    }
    stop = true;
    attacker.join();
    EXPECT_TRUE(out.guardsIntact());
    EXPECT_GT(reads, 1000);
}

}  // namespace
}  // namespace danji::vcam
