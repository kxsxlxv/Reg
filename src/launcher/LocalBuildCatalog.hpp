#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace reg::launcher {

struct LocalBuild {
    std::filesystem::path directory;
    std::string id, commit;
    std::uint64_t published{}, passed{}, skipped{};
    std::vector<std::string> branches;
};

inline bool buildBranch(std::string_view value) {
    return !value.empty() && value.size() <= 200 &&
        std::all_of(value.begin(), value.end(), [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '/' || c == '-';
        });
}

inline std::optional<std::uint64_t> buildNumber(std::string_view value) {
    std::uint64_t number{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    if (error != std::errc{} || end != value.data() + value.size()) return std::nullopt;
    return number;
}

inline bool regularBuildFile(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)) && !ec;
}

inline std::optional<LocalBuild> readLocalBuild(const std::filesystem::path& directory) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(fs::symlink_status(directory, ec)) || ec) return std::nullopt;
    if (!regularBuildFile(directory / "reg_probe.exe") ||
        !regularBuildFile(directory / "build-info.txt") ||
        !regularBuildFile(directory / "ctest.xml")) return std::nullopt;
    const auto length = fs::file_size(directory / "build-info.txt", ec);
    if (ec || length > 16384) return std::nullopt;
    std::ifstream input(directory / "build-info.txt", std::ios::binary);
    std::string content(static_cast<std::size_t>(length), '\0');
    input.read(content.data(), static_cast<std::streamsize>(length));
    if (!input || input.peek() != std::char_traits<char>::eof()) return std::nullopt;
    LocalBuild build;
    build.directory = directory;
    auto nextLine = [&]() -> std::string {
        const auto end = content.find('\n');
        if (end == std::string::npos) { content.clear(); return {}; }
        auto line = content.substr(0, end);
        content.erase(0, end + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return line;
    };
    if (nextLine() != "REG_LOCAL_BUILD_V1") return std::nullopt;
    std::string run, attempt;
    std::set<std::string> fields, branches;
    while (!content.empty()) {
        const auto line = nextLine();
        const auto equals = line.find('=');
        if (equals == std::string::npos) return std::nullopt;
        const auto key = line.substr(0, equals);
        const auto value = line.substr(equals + 1);
        if (key == "branch") {
            if (!buildBranch(value) || !branches.insert(value).second || branches.size() > 64)
                return std::nullopt;
            continue;
        }
        if (!fields.insert(key).second) return std::nullopt;
        if (key == "commit") {
            if (value.size() != 40 || !std::all_of(value.begin(), value.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            })) return std::nullopt;
            build.commit = value;
        } else {
            const auto number = buildNumber(value);
            if (!number) return std::nullopt;
            if (key == "run" && *number && value.front() != '0') run = value;
            else if (key == "attempt" && *number && value.front() != '0') attempt = value;
            else if (key == "published" && *number && *number <= 253402300799ULL) build.published = *number;
            else if (key == "passed" && *number) build.passed = *number;
            else if (key == "skipped") build.skipped = *number;
            else return std::nullopt;
        }
    }
    if (fields.size() != 6 || branches.empty() || build.commit.empty() ||
        run.empty() || attempt.empty() || !build.published || !build.passed) return std::nullopt;
    build.id = build.commit + "-" + run + "-" + attempt;
    if (directory.filename() != build.id) return std::nullopt;
    build.branches.assign(branches.begin(), branches.end());
    return build;
}

inline std::vector<LocalBuild> scanLocalBuilds(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    std::vector<LocalBuild> builds;
    std::error_code ec;
    if (!fs::exists(root, ec) && !ec) return builds;
    for (const auto& entry : fs::directory_iterator(root)) {
        if (auto build = readLocalBuild(entry.path())) builds.push_back(std::move(*build));
    }
    std::sort(builds.begin(), builds.end(), [](const auto& a, const auto& b) {
        return a.published != b.published ? a.published > b.published : a.id > b.id;
    });
    return builds;
}

inline std::vector<std::string> localBuildBranches(const std::vector<LocalBuild>& builds) {
    std::set<std::string> names;
    for (const auto& build : builds) names.insert(build.branches.begin(), build.branches.end());
    std::vector<std::string> result;
    if (names.erase("master")) result.emplace_back("master");
    result.insert(result.end(), names.begin(), names.end());
    return result;
}

inline const LocalBuild* findLocalBuild(const std::vector<LocalBuild>& builds,
                                        std::string_view branch, std::string_view id = {}) {
    // An empty ID follows the newest successful build of this exact branch.
    // A missing pinned ID never falls back to another build.
    for (const auto& build : builds)
        if ((id.empty() || id == build.id) &&
            std::find(build.branches.begin(), build.branches.end(), branch) != build.branches.end())
            return &build;
    return nullptr;
}

} // namespace reg::launcher
