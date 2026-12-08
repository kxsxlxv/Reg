#pragma once

#include <string>
#include <string_view>

namespace reg::launcher::detail {

// For diagnostic display only, never for opening a URL. Keep the host/path of
// ordinary URLs, but hide all of userinfo, query and fragment, including keys.
inline std::string redactUrlForDisplay(std::string_view url) {
    if (url.empty()) return {};
    const auto scheme = url.find("://");
    const auto alpha = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    };
    if (scheme == std::string_view::npos || scheme == 0 || !alpha(url.front())) {
        return "***";
    }
    for (std::size_t i = 1; i < scheme; ++i) {
        const char c = url[i];
        if (!alpha(c) && !(c >= '0' && c <= '9') && c != '+' && c != '-' && c != '.') {
            return "***";
        }
    }
    for (unsigned char c : url) {
        if (c <= 0x20 || c == 0x7f) return "***";
    }

    const auto begin = scheme + 3;
    auto authorityEnd = url.find_first_of("/?#", begin);
    if (authorityEnd == std::string_view::npos) authorityEnd = url.size();
    if (begin == authorityEnd) return "***";

    const auto at = url.rfind('@', authorityEnd - 1);
    std::string result(url.substr(0, begin));
    auto hostBegin = begin;
    if (at != std::string_view::npos && at >= begin) {
        hostBegin = at + 1;
        if (hostBegin == authorityEnd) return "***";
        result += "***@";
    }
    result.append(url.substr(hostBegin, authorityEnd - hostBegin));
    auto tail = url.find_first_of("?#", authorityEnd);
    if (tail == std::string_view::npos) tail = url.size();
    result.append(url.substr(authorityEnd, tail - authorityEnd));
    if (tail != url.size()) {
        if (url[tail] == '?') {
            result += "?***";
            if (url.find('#', tail + 1) != std::string_view::npos) result += "#***";
        } else {
            result += "#***";
        }
    }
    return result;
}
} // namespace reg::launcher::detail
