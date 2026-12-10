#pragma once

#include <exception>
#include <functional>
#include <type_traits>
#include <utility>

namespace reg::recorder {

// Live recording is optional; a requested benchmark is not.
template<class Factory>
auto startRecorder(bool enabled, bool required, Factory&& factory,
                   std::exception_ptr& failure)
    -> std::invoke_result_t<Factory> {
    failure = {};
    if (!enabled) return {};
    try {
        return std::invoke(std::forward<Factory>(factory));
    } catch (...) {
        if (required) throw;
        failure = std::current_exception();
        return {};
    }
}

} // namespace reg::recorder
