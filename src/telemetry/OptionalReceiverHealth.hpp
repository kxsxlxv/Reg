#pragma once
#include <atomic>
#include <exception>
#include <utility>
namespace reg::telemetry {
// An optional input fails closed for this process session. Mandatory work
// must not run inside this boundary.
class OptionalReceiverHealth final {
public:
    explicit OptionalReceiverHealth(bool configured) noexcept : configured_(configured) {}
    bool failed() const noexcept { return failed_.load(std::memory_order_acquire); }
    bool active() const noexcept { return configured_ && !failed(); }
    template<class Operation, class Report>
    bool run(Operation&& operation, Report&& report) noexcept {
        if (!active()) return false;
        try {
            std::forward<Operation>(operation)();
            return true;
        } catch (...) {
            const auto error = std::current_exception();
            // Publish failure even if error formatting or logging itself fails.
            if (!failed_.exchange(true, std::memory_order_acq_rel)) {
                try { std::forward<Report>(report)(error); }
                catch (...) {} // reporting must not stop independent consumers
            }
            return false;
        }
    }
private:
    const bool configured_;
    std::atomic_bool failed_{false};
};
} // namespace reg::telemetry
