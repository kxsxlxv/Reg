#pragma once

#include <exception>
#include <utility>

namespace reg::app {

// Roll back local resources before degrading; device-wide failure always
// reaches the existing global recovery path. Cleanup must not throw.
template<class GlobalFailure, class Initialize, class Cleanup>
std::exception_ptr startOptionalDisplay(bool enabled, Initialize&& initialize,
                                        Cleanup&& cleanup) {
    if (!enabled) return {};
    try {
        std::forward<Initialize>(initialize)();
        return {};
    } catch (const GlobalFailure&) {
        std::forward<Cleanup>(cleanup)();
        throw;
    } catch (...) {
        auto error = std::current_exception();
        std::forward<Cleanup>(cleanup)();
        return error;
    }
}

} // namespace reg::app
