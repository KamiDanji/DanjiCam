// OutputRouter semantics (ADR-0010, EM-01..04, M0.7).
#include <danji/output/output.h>

#include <gtest/gtest.h>

#include <thread>
#include <vector>

namespace danji::output {
namespace {

static_assert(std::atomic<OutputSource>::is_always_lock_free,
              "the emergency toggle must never take a lock");

TEST(OutputRouter, StartsProcessed) {
    const OutputRouter router;
    EXPECT_EQ(router.source(), OutputSource::Processed);
}

TEST(OutputRouter, SetSourceIsIdempotent) {
    OutputRouter router;
    router.setSource(OutputSource::Clean);
    router.setSource(OutputSource::Clean);
    EXPECT_EQ(router.source(), OutputSource::Clean);
    router.setSource(OutputSource::Processed);
    EXPECT_EQ(router.source(), OutputSource::Processed);
}

TEST(OutputRouter, ToggleAlternates) {
    OutputRouter router;
    router.toggle();
    EXPECT_EQ(router.source(), OutputSource::Clean);
    router.toggle();
    EXPECT_EQ(router.source(), OutputSource::Processed);
}

// Concurrent toggles from the hotkey, UI and tray threads must never be lost:
// an even total number of toggles always lands back on the initial source.
TEST(OutputRouter, ConcurrentTogglesAreNeverLost) {
    OutputRouter router;
    constexpr int kThreads = 4;
    constexpr int kTogglesPerThread = 25'001;  // odd per thread, even in total
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < kTogglesPerThread; ++i) {
                router.toggle();
            }
        });
    }
    for (auto& t : threads) {
        t.join();
    }
    EXPECT_EQ(router.source(), OutputSource::Processed);
}

TEST(OutputRouter, ReaderOnlyEverSeesValidSources) {
    OutputRouter router;
    std::atomic<bool> done{false};
    std::thread writer([&] {
        for (int i = 0; i < 100'000; ++i) {
            router.toggle();
        }
        done.store(true);
    });
    int invalid = 0;
    while (!done.load()) {
        const auto s = router.source();
        if (s != OutputSource::Clean && s != OutputSource::Processed) {
            ++invalid;
        }
    }
    writer.join();
    EXPECT_EQ(invalid, 0);
}

}  // namespace
}  // namespace danji::output
