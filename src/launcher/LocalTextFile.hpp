#pragma once

#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace reg::launcher::detail {

// Local preference text only. Do not use for crash-durable or secret storage.
inline void replaceLocalTextFile(const std::filesystem::path& destination,
                                 std::string_view text) {
    namespace fs = std::filesystem;
    const auto parent = destination.parent_path();
    if (!parent.empty()) {
        fs::create_directories(parent);
    }

    // Exclusive ownership comes from successful directory creation, not from
    // the random name. Never remove an existing candidate.
    struct TemporaryDirectory {
        fs::path directory;
        fs::path file;
        bool owned = false;
        ~TemporaryDirectory() noexcept {
            if (!owned) return;
            try {
                std::error_code ignored;
                fs::remove(file, ignored);
                fs::remove(directory, ignored);
            } catch (...) {
                // Cleanup must not mask the original write or rename error.
            }
        }
    } staging;

    std::random_device random;
    for (int attempt = 0; attempt < 32; ++attempt) {
        staging.directory = parent / (".reg-local-write-" +
            std::to_string(random()) + "-" + std::to_string(random()));
        staging.file = staging.directory / "value";
        std::error_code error;
        if (fs::create_directory(staging.directory, error)) {
            staging.owned = true;
            break;
        }
        if (error && error != std::errc::file_exists) {
            throw fs::filesystem_error("Cannot stage local text file", staging.directory, error);
        }
    }
    if (!staging.owned) {
        throw std::runtime_error("Cannot create temporary local text directory");
    }
#ifndef _WIN32
    fs::permissions(staging.directory, fs::perms::owner_all,
        fs::perm_options::replace);
#endif

    std::ofstream out(staging.file, std::ios::out | std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot open temporary local text file");
    out << text;
    out.close();
    if (!out) throw std::runtime_error("Cannot finish writing local text file");

#ifndef _WIN32
    fs::permissions(staging.file, fs::perms::owner_read | fs::perms::owner_write,
        fs::perm_options::replace);
#endif

    // Same filesystem; never remove the previous destination on error.
    fs::rename(staging.file, destination);
}

} // namespace reg::launcher::detail
