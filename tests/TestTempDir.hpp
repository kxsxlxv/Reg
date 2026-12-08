#pragma once

#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace reg::test {

// Own only a directory successfully created by this instance. Fixed-name
// test artifacts and directories left by other runs are never removed.
class TestTempDir {
public:
    explicit TestTempDir(std::string_view prefix,
                         const std::filesystem::path& parent = std::filesystem::temp_directory_path()) {
        namespace fs = std::filesystem;
        std::random_device random;
        for (int attempt = 0; attempt < 32; ++attempt) {
            const auto first = random();
            const auto second = random();
            path_ = parent / (std::string(prefix) + "-" +
                std::to_string(first) + "-" + std::to_string(second));
            std::error_code error;
            if (fs::create_directory(path_, error)) return;
            if (error && error != std::errc::file_exists) {
                throw fs::filesystem_error("Cannot create test directory", path_, error);
            }
        }
        throw std::runtime_error("Cannot acquire an unused test directory");
    }

    TestTempDir(const TestTempDir&) = delete;
    TestTempDir& operator=(const TestTempDir&) = delete;
    TestTempDir(TestTempDir&&) = delete;
    TestTempDir& operator=(TestTempDir&&) = delete;

    ~TestTempDir() noexcept {
        try {
            std::error_code ignored;
            std::filesystem::remove_all(path_, ignored);
        } catch (...) {
            // Do not mask the original test failure during unwinding.
        }
    }

    const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

} // namespace reg::test
