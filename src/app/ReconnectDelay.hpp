#pragma once
namespace reg::app {
// CLI guarantees 0 < current <= maximum. Avoid multiplication overflow even
// at INT_MAX, while preserving the original exponential schedule.
constexpr int nextReconnectDelay(int current, int maximum) noexcept {
    return current > maximum / 2 ? maximum : current * 2;
}
} // namespace reg::app
