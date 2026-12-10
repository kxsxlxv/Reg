#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace reg::app {
// One decoder publishes retirement requests; the renderer acknowledges after
// retiring resources. Predicate writers share the wait mutex to prevent a
// lost notification between the predicate check and unlock-and-wait.
class DecoderCleanupGate final {
public:
    bool stopRequested() const noexcept { return stopped_.load(std::memory_order_acquire); }
    std::uint64_t requestCleanup() noexcept {
        return request_.fetch_add(1, std::memory_order_acq_rel) + 1;
    }
    std::uint64_t requested() const noexcept { return request_.load(std::memory_order_acquire); }
    std::uint64_t acknowledged() const noexcept { return ack_.load(std::memory_order_acquire); }
    void acknowledge(std::uint64_t token) {
        {
            std::lock_guard lock(mutex_);
            ack_.store(token, std::memory_order_release);
        }
        condition_.notify_all();
    }
    void requestStop() {
        {
            std::lock_guard lock(mutex_);
            stopped_.store(true, std::memory_order_release);
        }
        condition_.notify_all();
    }
    bool waitForCleanup(std::uint64_t token) {
        std::unique_lock lock(mutex_);
        condition_.wait(lock, [&]{ return stopRequested() || acknowledged() >= token; });
        return !stopRequested();
    }
private:
    std::atomic_bool stopped_{false};
    std::atomic_uint64_t request_{0}, ack_{0};
    std::mutex mutex_;
    std::condition_variable condition_;
};
} // namespace reg::app
