#pragma once

#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>

namespace reg::files {

// Staging for ordinary local user files in a trusted parent directory.
// A caller publishes only after its stream has been closed and checked.
// No power-loss durability or protection from hostile parent mutation is
// implied. Ownership is acquired by successful exclusive directory creation.
class StagedFile {
public:
    explicit StagedFile(const std::filesystem::path& destination) {
        namespace fs = std::filesystem;
        const auto parent = destination.parent_path();
        if (!parent.empty()) fs::create_directories(parent);

        std::random_device random;
        for (int attempt = 0; attempt < 32; ++attempt) {
            const auto first = random();
            const auto second = random();
            directory_ = parent / (".reg-local-write-" +
                std::to_string(first) + "-" + std::to_string(second));
            file_ = directory_ / "value";
            std::error_code error;
            if (fs::create_directory(directory_, error)) {
                owned_ = true;
                break;
            }
            if (error && error != std::errc::file_exists) {
                throw fs::filesystem_error("Cannot stage local file", directory_, error);
            }
        }
        if (!owned_) throw std::runtime_error("Cannot create temporary local file directory");

#ifndef _WIN32
        try {
            fs::permissions(directory_, fs::perms::owner_all, fs::perm_options::replace);
        } catch (...) {
            cleanup();
            throw;
        }
#endif
    }

    StagedFile(const StagedFile&) = delete;
    StagedFile& operator=(const StagedFile&) = delete;
    StagedFile(StagedFile&&) = delete;
    StagedFile& operator=(StagedFile&&) = delete;
    ~StagedFile() noexcept { cleanup(); }

    const std::filesystem::path& path() const noexcept { return file_; }

private:
    void cleanup() noexcept {
        if (!owned_) return;
        try {
            std::error_code ignored;
            std::filesystem::remove(file_, ignored);
            std::filesystem::remove(directory_, ignored);
        } catch (...) {
            // Cleanup must not mask a write or publication error.
        }
    }

    std::filesystem::path directory_;
    std::filesystem::path file_;
    bool owned_ = false;
};

} // namespace reg::files
