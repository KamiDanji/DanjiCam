#include <danji/core/latest_value.h>

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace danji {
namespace {

TEST(LatestValue, StartsEmptyWithVersionZero) {
    LatestValue<int> value;
    EXPECT_EQ(value.load(), nullptr);
    EXPECT_EQ(value.snapshot().version, 0U);
}

TEST(LatestValue, LatestStoreWinsAndVersionIncrements) {
    LatestValue<int> value;
    value.store(std::make_shared<const int>(1));
    value.store(std::make_shared<const int>(2));
    const auto snap = value.snapshot();
    ASSERT_NE(snap.value, nullptr);
    EXPECT_EQ(*snap.value, 2);
    EXPECT_EQ(snap.version, 2U);
}

TEST(LatestValue, ReadersKeepTheirValueAfterReplacement) {
    LatestValue<int> value;
    value.store(std::make_shared<const int>(1));
    const auto held = value.load();
    value.store(std::make_shared<const int>(2));
    EXPECT_EQ(*held, 1);
}

// The replaced value must be destroyed outside the lock. If it were not, this
// destructor's load() would self-deadlock and the test would hit its timeout.
struct ReentrantProbe {
    LatestValue<ReentrantProbe>* owner = nullptr;
    ~ReentrantProbe() {
        if (owner != nullptr) {
            (void)owner->load();
        }
    }
};

TEST(LatestValue, DestroysReplacedValueOutsideTheLock) {
    LatestValue<ReentrantProbe> value;
    auto probe = std::make_shared<ReentrantProbe>();
    probe->owner = &value;
    value.store(std::move(probe));
    value.store(nullptr);  // destroys the probe, which calls load()
    SUCCEED();
}

TEST(LatestValue, ConcurrentReadersSeeMonotonicVersionsAndMatchingValues) {
    LatestValue<std::uint64_t> value;
    constexpr std::uint64_t kWrites = 20'000;
    std::atomic<bool> done{false};
    std::atomic<int> violations{0};

    std::vector<std::thread> readers;
    for (int r = 0; r < 3; ++r) {
        readers.emplace_back([&] {
            std::uint64_t lastVersion = 0;
            while (!done.load()) {
                const auto snap = value.snapshot();
                if (snap.version < lastVersion) {
                    violations.fetch_add(1);
                }
                // The writer stores value == version, so a torn pair would differ.
                if (snap.value && *snap.value != snap.version) {
                    violations.fetch_add(1);
                }
                lastVersion = snap.version;
            }
        });
    }
    for (std::uint64_t i = 1; i <= kWrites; ++i) {
        value.store(std::make_shared<const std::uint64_t>(i));
    }
    done.store(true);
    for (auto& t : readers) {
        t.join();
    }
    EXPECT_EQ(violations.load(), 0);
    EXPECT_EQ(*value.load(), kWrites);
}

}  // namespace
}  // namespace danji
