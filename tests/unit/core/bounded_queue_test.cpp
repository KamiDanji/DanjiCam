#include <danji/core/bounded_queue.h>

#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace danji {
namespace {

TEST(BoundedQueue, PopsInFifoOrder) {
    BoundedQueue<int> queue(3);
    EXPECT_FALSE(queue.push(1).has_value());
    EXPECT_FALSE(queue.push(2).has_value());
    EXPECT_EQ(queue.tryPop(), 1);
    EXPECT_EQ(queue.tryPop(), 2);
    EXPECT_FALSE(queue.tryPop().has_value());
}

TEST(BoundedQueue, NeverExceedsCapacityAndEvictsOldest) {
    BoundedQueue<int> queue(2);
    EXPECT_FALSE(queue.push(1).has_value());
    EXPECT_FALSE(queue.push(2).has_value());

    const auto evicted = queue.push(3);
    ASSERT_TRUE(evicted.has_value());
    EXPECT_EQ(*evicted, 1);
    EXPECT_EQ(queue.size(), 2U);
    EXPECT_EQ(queue.tryPop(), 2);
    EXPECT_EQ(queue.tryPop(), 3);
}

TEST(BoundedQueue, WrapsAroundRepeatedly) {
    BoundedQueue<int> queue(3);
    for (int i = 0; i < 100; ++i) {
        (void)queue.push(i);
        if (i % 2 == 0) {
            (void)queue.tryPop();
        }
    }
    EXPECT_LE(queue.size(), queue.capacity());
    // The remaining items are the newest, in order.
    int previous = -1;
    while (auto item = queue.tryPop()) {
        EXPECT_GT(*item, previous);
        previous = *item;
    }
    EXPECT_EQ(previous, 99);
}

TEST(BoundedQueue, HandsBackEvictedMoveOnlyItemsForRecycling) {
    BoundedQueue<std::unique_ptr<int>> queue(1);
    (void)queue.push(std::make_unique<int>(7));
    auto evicted = queue.push(std::make_unique<int>(8));
    ASSERT_TRUE(evicted.has_value());
    EXPECT_EQ(**evicted, 7);
    EXPECT_EQ(**queue.tryPop(), 8);
}

TEST(BoundedQueue, ConcurrentProducersAndConsumerAccountForEveryItem) {
    constexpr int kProducers = 4;
    constexpr int kPerProducer = 10'000;
    BoundedQueue<int> queue(3);
    std::atomic<long long> evicted{0};
    std::atomic<long long> popped{0};
    std::atomic<bool> producing{true};

    std::thread consumer([&] {
        while (producing.load() || queue.size() > 0) {
            if (queue.tryPop()) {
                popped.fetch_add(1);
            }
        }
    });
    std::vector<std::thread> producers;
    for (int p = 0; p < kProducers; ++p) {
        producers.emplace_back([&] {
            for (int i = 0; i < kPerProducer; ++i) {
                if (queue.push(i)) {
                    evicted.fetch_add(1);
                }
            }
        });
    }
    for (auto& t : producers) {
        t.join();
    }
    producing.store(false);
    consumer.join();

    EXPECT_EQ(evicted.load() + popped.load(), static_cast<long long>(kProducers) * kPerProducer);
    EXPECT_EQ(queue.size(), 0U);
}

}  // namespace
}  // namespace danji
