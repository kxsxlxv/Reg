#pragma once

#include "common/StagedFile.hpp"

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace reg::launcher::detail {

// Local user files; not a guarantee of crash durability or secret storage.
template <typename Publish>
inline void writeStagedLocalTextFile(const std::filesystem::path& destination,
                                     std::string_view text, std::ios::openmode extraFlags,
                                     Publish publish) {
    namespace fs = std::filesystem;
    const reg::files::StagedFile staging(destination);
    std::ofstream out(staging.path(), std::ios::out | std::ios::trunc | extraFlags);
    if (!out) throw std::runtime_error("Cannot open temporary local text file");
    out << text;
    out.close();
    if (!out) throw std::runtime_error("Cannot finish writing local text file");

#ifndef _WIN32
    fs::permissions(staging.path(), fs::perms::owner_read | fs::perms::owner_write,
        fs::perm_options::replace);
#endif

    // Publication happens only after a checked close. The caller must not
    // remove or truncate the previous destination if publication fails.
    publish(staging.path(), destination);
}

inline void replaceLocalTextFile(const std::filesystem::path& destination,
                                 std::string_view text) {
    writeStagedLocalTextFile(destination, text, std::ios::openmode{},
        [](const auto& temporary, const auto& target) {
            std::filesystem::rename(temporary, target);
        });
}

inline void createLocalTextFile(const std::filesystem::path& destination,
                                std::string_view text) {
    writeStagedLocalTextFile(destination, text, std::ios::binary,
        [](const auto& temporary, const auto& target) {
            // No-replace publication; unsupported filesystems fail safely.
            std::filesystem::create_hard_link(temporary, target);
        });
}

} // namespace reg::launcher::detail
