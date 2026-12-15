// Danji Cam — callback registrations that honour the Subscription guarantee (docs/api/core.md).
#pragma once

#include <danji/core/subscription.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <mutex>
#include <utility>
#include <vector>

namespace danji::app::detail {

// invoke() runs under a recursive mutex that cancellation also takes, so once
// a Subscription is reset from another thread its callback is not running and
// never runs again. Resetting from inside the callback re-enters the same mutex
// and only removes the entry.
template <class... Args>
class CallbackList {
public:
    using Callback = std::function<void(const Args&...)>;

    CallbackList() = default;
    CallbackList(const CallbackList&) = delete;
    CallbackList& operator=(const CallbackList&) = delete;

    // The list must outlive the returned Subscription.
    [[nodiscard]] Subscription add(Callback callback) {
        std::scoped_lock lock(mutex_);
        const std::uint64_t id = ++nextId_;
        entries_.push_back({id, std::make_shared<Callback>(std::move(callback))});
        return Subscription([this, id] { remove(id); });
    }

    void invoke(const Args&... args) {
        std::scoped_lock lock(mutex_);
        // A snapshot: callbacks may add or remove entries while they run.
        const auto snapshot = entries_;
        for (const auto& entry : snapshot) {
            if (contains(entry.id)) {
                (*entry.callback)(args...);
            }
        }
    }

    [[nodiscard]] std::size_t size() const {
        std::scoped_lock lock(mutex_);
        return entries_.size();
    }

private:
    struct Entry {
        std::uint64_t             id = 0;
        std::shared_ptr<Callback> callback;
    };

    void remove(std::uint64_t id) {
        std::scoped_lock lock(mutex_);
        std::erase_if(entries_, [id](const Entry& e) { return e.id == id; });
    }

    [[nodiscard]] bool contains(std::uint64_t id) const {
        return std::ranges::any_of(entries_, [id](const Entry& e) { return e.id == id; });
    }

    mutable std::recursive_mutex mutex_;
    std::vector<Entry>           entries_;
    std::uint64_t                nextId_ = 0;
};

}  // namespace danji::app::detail
