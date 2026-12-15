// Danji Cam — RAII handle for a callback registration.
// Contract: see docs/api/core.md.
#pragma once

#include <functional>
#include <utility>

namespace danji {

// Owns one callback registration. Destroying or reset()-ing it cancels the
// registration. Move-only.
//
// Guarantee required from every publisher that hands out a Subscription: once
// cancellation returns, the callback is not running and will never run again.
// Exception: cancelling from inside the callback itself (same thread) must not
// wait for that invocation to finish; it only prevents later invocations.
class Subscription {
public:
    Subscription() noexcept = default;
    explicit Subscription(std::function<void()> cancel) noexcept : cancel_(std::move(cancel)) {}

    Subscription(const Subscription&) = delete;
    Subscription& operator=(const Subscription&) = delete;

    Subscription(Subscription&& other) noexcept : cancel_(std::exchange(other.cancel_, nullptr)) {}
    Subscription& operator=(Subscription&& other) noexcept {
        if (this != &other) {
            reset();
            cancel_ = std::exchange(other.cancel_, nullptr);
        }
        return *this;
    }

    ~Subscription() { reset(); }

    // Cancels the registration. Idempotent.
    void reset() noexcept {
        if (auto cancel = std::exchange(cancel_, nullptr)) {
            cancel();
        }
    }

    [[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(cancel_); }

private:
    std::function<void()> cancel_;
};

}  // namespace danji
