// Danji Cam — bounded, drop-oldest, multi-producer/multi-consumer queue (ADR-0012).
// Contract: see docs/api/core.md.
#pragma once

#include <cassert>
#include <cstddef>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace danji {

// Fixed-capacity FIFO. When full, push() evicts the OLDEST item and hands it
// back to the caller, so pooled resources (e.g. GPU frames) can be recycled and
// back-pressure never reaches the producer (the camera driver).
//
// Storage is allocated once at construction; push/pop never allocate.
// The lock guards only moves of T; destructors of evicted or popped items run
// in the caller, outside the lock.
template <class T>
class BoundedQueue {
public:
    explicit BoundedQueue(std::size_t capacity) : slots_(capacity) {
        assert(capacity > 0 && "BoundedQueue capacity must be positive");
    }

    BoundedQueue(const BoundedQueue&) = delete;
    BoundedQueue& operator=(const BoundedQueue&) = delete;

    // Appends `item`. Returns the evicted oldest item if the queue was full.
    [[nodiscard]] std::optional<T> push(T item) {
        std::optional<T> evicted;
        std::lock_guard lock(mutex_);
        if (count_ == slots_.size()) {
            evicted = std::exchange(slots_[head_], std::nullopt);
            head_ = next(head_);
            --count_;
        }
        slots_[index(count_)] = std::move(item);
        ++count_;
        return evicted;
    }

    // Removes and returns the oldest item, or nullopt if empty.
    [[nodiscard]] std::optional<T> tryPop() {
        std::lock_guard lock(mutex_);
        if (count_ == 0) {
            return std::nullopt;
        }
        std::optional<T> item = std::exchange(slots_[head_], std::nullopt);
        head_ = next(head_);
        --count_;
        return item;
    }

    [[nodiscard]] std::size_t size() const {
        std::lock_guard lock(mutex_);
        return count_;
    }

    [[nodiscard]] std::size_t capacity() const noexcept { return slots_.size(); }

private:
    [[nodiscard]] std::size_t next(std::size_t i) const noexcept { return (i + 1) % slots_.size(); }
    [[nodiscard]] std::size_t index(std::size_t offset) const noexcept {
        return (head_ + offset) % slots_.size();
    }

    mutable std::mutex          mutex_;
    std::vector<std::optional<T>> slots_;
    std::size_t                 head_ = 0;
    std::size_t                 count_ = 0;
};

}  // namespace danji
