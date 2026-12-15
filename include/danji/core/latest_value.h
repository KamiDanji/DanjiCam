// Danji Cam — single-slot, latest-wins mailbox (ADR-0012).
// Contract and progress guarantee: see docs/api/core.md.
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>

namespace danji {

// Publishes immutable values from one or more writers to any number of readers.
//
// Progress guarantee: neither side ever waits on producer work. The lock guards
// only an O(1) shared_ptr copy/swap; no allocation or user code runs under it,
// and the replaced value is destroyed after the lock is released. Not wait-free.
template <class T>
class LatestValue {
public:
    using Ptr = std::shared_ptr<const T>;

    struct Snapshot {
        Ptr           value;
        std::uint64_t version = 0;  // 0 = never published; increases by 1 per store()
    };

    LatestValue() = default;
    LatestValue(const LatestValue&) = delete;
    LatestValue& operator=(const LatestValue&) = delete;

    void store(Ptr value) {
        Ptr previous;
        {
            std::lock_guard lock(mutex_);
            previous = std::exchange(value_, std::move(value));
            ++version_;
        }
        // `previous` is destroyed here, outside the lock.
    }

    [[nodiscard]] Ptr load() const {
        std::lock_guard lock(mutex_);
        return value_;
    }

    // Value and version read atomically together. Consumers compare versions to
    // detect whether anything new was published since their last look.
    [[nodiscard]] Snapshot snapshot() const {
        std::lock_guard lock(mutex_);
        return Snapshot{value_, version_};
    }

private:
    mutable std::mutex mutex_;
    Ptr                value_;
    std::uint64_t      version_ = 0;
};

}  // namespace danji
