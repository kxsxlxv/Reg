#pragma once

#include <algorithm>
#include <chrono>
#include <thread>

namespace reg::app {

// Never start another device initialization after terminal shutdown was
// requested. A failed driver call itself is not made interruptible here.
template<class StopRequested>
bool waitForRecoveryDelay(std::chrono::milliseconds delay, StopRequested stopRequested) {
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + delay;
    constexpr auto quantum = std::chrono::milliseconds{50};
    while (!stopRequested()) {
        const auto now = Clock::now();
        if (now >= deadline) return true;
        std::this_thread::sleep_until(std::min(deadline, now + quantum));
    }
    return false;
}

} // namespace reg::app
