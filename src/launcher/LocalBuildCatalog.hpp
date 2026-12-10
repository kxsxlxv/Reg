#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <exception>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace reg::launcher {

struct LocalBuildFile {
    std::string path, sha256;
    std::uint64_t size{};
};

struct LocalBuild {
    std::filesystem::path directory;
    std::string id, commit;
    std::uint64_t published{}, passed{}, skipped{};
    std::vector<std::string> branches;
    std::vector<LocalBuildFile> files;
};

inline bool buildBranch(std::string_view value) {
    return !value.empty() && value.size() <= 200 &&
        std::all_of(value.begin(), value.end(), [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '/' || c == '-';
        });
}

inline std::optional<std::uint64_t> buildNumber(std::string_view value) {
    if (value.empty()) return std::nullopt;
    std::uint64_t number{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    if (error != std::errc{} || end != value.data() + value.size()) return std::nullopt;
    return number;
}

inline bool regularBuildFile(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)) && !ec;
}

inline std::string lowerBuildPath(std::string value) {
    for (char& c : value) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return value;
}

inline bool validRuntimePath(std::string_view value) {
    if (value.empty() || value.size() > 240) return false;
    auto remaining = value;
    while (true) {
        const auto slash = remaining.find('/');
        const auto component = remaining.substr(0, slash);
        if (component.empty() || component == "." || component == ".." ||
            component.back() == '.' ||
            !std::all_of(component.begin(), component.end(), [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '+';
            })) return false;
        if (slash == std::string_view::npos) break;
        remaining.remove_prefix(slash + 1);
    }
    if (value == "reg_launcher.exe" || value == "reg_probe.exe" ||
        value == "reg_replay.exe" || value == "reg_updater.exe" ||
        value == "config/vtr.default.toml" || value == "ctest.xml") return true;
    const auto lower = lowerBuildPath(std::string(value));
    return (value.find('/') == std::string_view::npos && lower.ends_with(".dll")) ||
           (value.starts_with("fonts/") && lower.ends_with(".ttf")) ||
           (value.starts_with("shaders/") && lower.ends_with(".spv"));
}

inline bool isBuildHex(std::string_view value, std::size_t length) {
    return value.size() == length && std::all_of(value.begin(), value.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

inline bool validBuildId(std::string_view id) {
    if (id.size() < 44 || id.size() > 82 || id[40] != '-' ||
        !isBuildHex(id.substr(0, 40), 40)) return false;
    const auto separator = id.find('-', 41);
    if (separator == std::string_view::npos) return false;
    const auto run = id.substr(41, separator - 41);
    const auto attempt = id.substr(separator + 1);
    const auto runNumber = buildNumber(run), attemptNumber = buildNumber(attempt);
    return runNumber && *runNumber && run.front() != '0' &&
        attemptNumber && *attemptNumber && attempt.front() != '0';
}

enum class BuildSelectionState { Missing, Local, Bundled, Invalid };

inline bool startupUsesLocalBuilds(BuildSelectionState state, bool localCataloguePresent) {
    switch (state) {
        case BuildSelectionState::Local:
        case BuildSelectionState::Invalid: return true;
        case BuildSelectionState::Bundled: return false;
        case BuildSelectionState::Missing: return localCataloguePresent;
    }
    return true;
}

inline bool validLocalBuildSelection(std::string_view branch, std::string_view id) {
    return (branch.empty() ? id.empty() : buildBranch(branch) &&
        (id.empty() || validBuildId(id)));
}

inline std::optional<LocalBuild> readLocalBuild(const std::filesystem::path& directory) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(fs::symlink_status(directory, ec)) || ec) return std::nullopt;
    if (!regularBuildFile(directory / "reg_probe.exe") ||
        !regularBuildFile(directory / "build-info.txt") ||
        !regularBuildFile(directory / "ctest.xml")) return std::nullopt;
    const auto length = fs::file_size(directory / "build-info.txt", ec);
    if (ec || length > 192 * 1024) return std::nullopt;
    std::ifstream input(directory / "build-info.txt", std::ios::binary);
    std::string content(static_cast<std::size_t>(length), '\0');
    input.read(content.data(), static_cast<std::streamsize>(length));
    if (!input || input.peek() != std::char_traits<char>::eof()) return std::nullopt;
    LocalBuild build;
    build.directory = directory;
    std::size_t offset = 0;
    auto nextLine = [&]() -> std::string {
        const auto end = content.find('\n', offset);
        if (end == std::string::npos) { offset = content.size(); return {}; }
        auto line = content.substr(offset, end - offset);
        offset = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return line;
    };
    if (nextLine() != "REG_LOCAL_BUILD_V2") return std::nullopt;
    std::string run, attempt;
    std::set<std::string> fields, branches, paths;
    std::uint64_t fileCount{}, totalBytes{};
    bool fonts = false, shaders = false;
    while (offset < content.size()) {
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
        if (key == "file") {
            std::istringstream parser(value);
            std::string checksum, sizeText, path, extra;
            if (!(parser >> checksum >> sizeText >> path) || parser >> extra ||
                !isBuildHex(checksum, 64) || !validRuntimePath(path) ||
                !paths.insert(lowerBuildPath(path)).second || build.files.size() >= 514)
                return std::nullopt;
            const auto size = buildNumber(sizeText);
            if (!size || !*size || *size > 1500000000ULL - totalBytes) return std::nullopt;
            totalBytes += *size;
            fonts |= path.starts_with("fonts/");
            shaders |= path.starts_with("shaders/");
            build.files.push_back({std::move(path), std::move(checksum), *size});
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
            else if (key == "file_count" && *number <= 514) fileCount = *number;
            else return std::nullopt;
        }
    }
    if (fields.size() != 7 || fileCount != build.files.size() || !fonts || !shaders ||
        branches.empty() || build.commit.empty() ||
        run.empty() || attempt.empty() || !build.published || !build.passed) return std::nullopt;
    for (const auto* required : {"reg_probe.exe", "reg_launcher.exe", "reg_replay.exe",
         "reg_updater.exe", "sdl3.dll", "config/vtr.default.toml", "ctest.xml"})
        if (!paths.contains(required)) return std::nullopt;
    build.id = build.commit + "-" + run + "-" + attempt;
    if (directory.filename() != build.id) return std::nullopt;
    build.branches.assign(branches.begin(), branches.end());
    return build;
}

// Called once immediately before Start, not from periodic UI discovery.
// Hash is injected to keep the catalogue contract testable without Win32.
template<class Hash>
inline std::string verifyLocalBuild(const LocalBuild& build, Hash hash) {
    namespace fs = std::filesystem;
    for (const auto& file : build.files) {
        const fs::path path(file.path); // Runtime paths are restricted to ASCII.
        auto current = build.directory;
        for (auto component = path.begin(); component != path.end(); ++component) {
            current /= *component;
            std::error_code ec;
            const auto status = fs::symlink_status(current, ec);
            if (ec || (std::next(component) == path.end()
                       ? !fs::is_regular_file(status) : !fs::is_directory(status)))
                return "Missing or non-regular runtime file: " + file.path;
        }
        std::error_code ec;
        const auto size = fs::file_size(current, ec);
        if (ec || size != file.size) return "Runtime file size mismatch: " + file.path;
        try {
            if (hash(current) != file.sha256) return "Runtime file checksum mismatch: " + file.path;
        } catch (const std::exception&) {
            return "Cannot read runtime file: " + file.path;
        }
    }
    return {};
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
