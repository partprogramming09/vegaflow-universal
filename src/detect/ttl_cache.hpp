#pragma once

#include <chrono>
#include <functional>
#include <mutex>

namespace vegaflow {

// Keeps one bool for a short time so a sweep over N processes asks the system once. "Now" is a parameter so
// the expiry can be tested on the host without sleeping.
class TtlBoolCache {
public:
    using Clock = std::chrono::steady_clock;

    explicit TtlBoolCache(Clock::duration ttl) : ttl_(ttl) {}

    // Returns the cached value while it is younger than the ttl; otherwise calls `compute` and stores it.
    // The lock is held while computing, so concurrent callers share a single computation.
    bool Get(Clock::time_point now, const std::function<bool()>& compute) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!valid_ || now < stamp_ || now - stamp_ >= ttl_) {
            value_ = compute();
            stamp_ = now;
            valid_ = true;
        }
        return value_;
    }

private:
    std::mutex mu_;
    Clock::duration ttl_;
    Clock::time_point stamp_{};
    bool value_ = false;
    bool valid_ = false;
};

} // namespace vegaflow
