// TexturePool on WARP: reuse, bounds and lifetime (ARCHITECTURE §6.1, M0.6).
#include <danji/gpu/gpu_device.h>
#include <danji/gpu/texture_pool.h>

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>
#include <vector>

// Counts every global operator new in this test binary, so the steady-state
// test below can assert that acquire/release performs no heap allocation.
namespace {
std::atomic<std::uint64_t> g_allocations{0};
}  // namespace

void* operator new(std::size_t size) {
    g_allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace danji::gpu {
namespace {

class TexturePoolTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto created = GpuDevice::create({.adapter = AdapterPreference::Warp, .debugLayer = false,
                                          .videoSupport = false});
        ASSERT_TRUE(created.has_value()) << created.error().message;
        device_ = std::move(*created);
    }

    static constexpr TextureDesc kDesc{.size = {64, 32}, .format = PixelFormat::RGBA16F};
    std::unique_ptr<GpuDevice> device_;
};

TEST_F(TexturePoolTest, ReturnsTextureMatchingTheRequest) {
    TexturePool pool(device_->device(), 3);
    auto frame = pool.acquire(kDesc, FrameId{42}, Timestamp{});
    ASSERT_TRUE(frame.has_value()) << frame.error().message;

    D3D11_TEXTURE2D_DESC d3d{};
    (*frame)->texture->GetDesc(&d3d);
    EXPECT_EQ(d3d.Width, 64U);
    EXPECT_EQ(d3d.Height, 32U);
    EXPECT_EQ(d3d.Format, DXGI_FORMAT_R16G16B16A16_FLOAT);
    EXPECT_EQ((*frame)->id, FrameId{42});
    EXPECT_EQ((*frame)->size, (Size2D{64, 32}));
}

TEST_F(TexturePoolTest, SteadyStateCreatesNoTexturesAfterWarmUp) {
    TexturePool pool(device_->device(), 3);
    for (std::uint64_t i = 0; i < 1000; ++i) {
        // Simulates a 2-deep pipeline: two frames alive at a time.
        auto a = pool.acquire(kDesc, FrameId{i}, Timestamp{});
        auto b = pool.acquire(kDesc, FrameId{i}, Timestamp{});
        ASSERT_TRUE(a.has_value() && b.has_value());
    }
    EXPECT_EQ(pool.texturesCreated(), 2U);
    EXPECT_EQ(pool.idleCount(kDesc), 2U);
}

TEST_F(TexturePoolTest, SteadyStateAcquireAndReleaseDoNotAllocate) {
    TexturePool pool(device_->device(), 3);
    auto cycle = [&pool](std::uint64_t i) {
        auto a = pool.acquire(kDesc, FrameId{i}, Timestamp{});
        auto b = pool.acquire(kDesc, FrameId{i}, Timestamp{});
        return a.has_value() && b.has_value();
    };
    ASSERT_TRUE(cycle(0));  // warm-up: creates the textures and frame handles

    bool ok = true;
    const std::uint64_t before = g_allocations.load();
    for (std::uint64_t i = 1; i <= 1000; ++i) ok = cycle(i) && ok;
    const std::uint64_t allocations = g_allocations.load() - before;

    EXPECT_TRUE(ok);
    EXPECT_EQ(allocations, 0U);  // ARCHITECTURE §6.1, P2
}

TEST_F(TexturePoolTest, FailsInsteadOfGrowingPastTheLimit) {
    TexturePool pool(device_->device(), 2);
    auto a = pool.acquire(kDesc, FrameId{1}, Timestamp{});
    auto b = pool.acquire(kDesc, FrameId{2}, Timestamp{});
    auto c = pool.acquire(kDesc, FrameId{3}, Timestamp{});
    ASSERT_TRUE(a.has_value() && b.has_value());
    ASSERT_FALSE(c.has_value());
    EXPECT_EQ(c.error().code, ErrorCode::ResourceExhausted);

    a->reset();  // releasing one frame makes room again
    EXPECT_TRUE(pool.acquire(kDesc, FrameId{4}, Timestamp{}).has_value());
}

TEST_F(TexturePoolTest, DistinctDescsUseSeparateBuckets) {
    TexturePool pool(device_->device(), 1);
    constexpr TextureDesc kMask{.size = {64, 32}, .format = PixelFormat::R8};
    auto color = pool.acquire(kDesc, FrameId{1}, Timestamp{});
    auto mask = pool.acquire(kMask, FrameId{1}, Timestamp{});
    EXPECT_TRUE(color.has_value());
    EXPECT_TRUE(mask.has_value());
}

TEST_F(TexturePoolTest, FramesMayOutliveThePool) {
    GpuFramePtr survivor;
    {
        TexturePool pool(device_->device(), 1);
        auto frame = pool.acquire(kDesc, FrameId{1}, Timestamp{});
        ASSERT_TRUE(frame.has_value());
        survivor = std::move(*frame);
    }
    ASSERT_NE(survivor->texture, nullptr);
    survivor.reset();  // returns to the orphaned state without crashing
}

TEST_F(TexturePoolTest, TrimReleasesIdleTextures) {
    TexturePool pool(device_->device(), 2);
    { auto frame = pool.acquire(kDesc, FrameId{1}, Timestamp{}); }
    EXPECT_EQ(pool.idleCount(kDesc), 1U);
    pool.trim();
    EXPECT_EQ(pool.idleCount(kDesc), 0U);
    EXPECT_TRUE(pool.acquire(kDesc, FrameId{2}, Timestamp{}).has_value());
    EXPECT_EQ(pool.texturesCreated(), 2U);
}

}  // namespace
}  // namespace danji::gpu
