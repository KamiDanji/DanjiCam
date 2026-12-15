#include <danji/core/subscription.h>

#include <gtest/gtest.h>

#include <utility>

namespace danji {
namespace {

TEST(Subscription, DefaultIsEmpty) {
    Subscription s;
    EXPECT_FALSE(s);
    s.reset();  // no-op
}

TEST(Subscription, CancelsExactlyOnceOnDestruction) {
    int cancels = 0;
    {
        Subscription s([&] { ++cancels; });
        EXPECT_TRUE(s);
    }
    EXPECT_EQ(cancels, 1);
}

TEST(Subscription, ResetIsIdempotent) {
    int cancels = 0;
    Subscription s([&] { ++cancels; });
    s.reset();
    s.reset();
    EXPECT_FALSE(s);
    EXPECT_EQ(cancels, 1);
}

TEST(Subscription, MoveTransfersOwnership) {
    int cancels = 0;
    Subscription a([&] { ++cancels; });
    Subscription b(std::move(a));
    EXPECT_FALSE(a);  // NOLINT(bugprone-use-after-move): moved-from state is specified
    EXPECT_TRUE(b);
    b.reset();
    EXPECT_EQ(cancels, 1);
}

TEST(Subscription, MoveAssignmentCancelsTheReplacedRegistration) {
    int first = 0;
    int second = 0;
    Subscription s([&] { ++first; });
    s = Subscription([&] { ++second; });
    EXPECT_EQ(first, 1);
    EXPECT_EQ(second, 0);
    s.reset();
    EXPECT_EQ(second, 1);
}

}  // namespace
}  // namespace danji
