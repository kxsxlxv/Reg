#include "launcher/LocalBuildCatalog.hpp"
#include "TestTempDir.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
using namespace reg::launcher;

void verify(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void write(const fs::path& file, const std::string& value) {
    std::ofstream out(file, std::ios::binary);
    out << value;
    out.close();
    verify(static_cast<bool>(out), "fixture write");
}

fs::path fixture(const fs::path& root, char commitChar, int run,
                 int time, const std::string& branches) {
    const std::string commit(40, commitChar);
    auto dir = root / (commit + "-" + std::to_string(run) + "-1");
    fs::create_directory(dir);
    std::string records;
    for (const auto* path : {"reg_probe.exe", "reg_launcher.exe", "reg_replay.exe",
         "reg_updater.exe", "SDL3.dll", "config/vtr.default.toml", "ctest.xml",
         "fonts/Roboto.ttf", "shaders/video.vert.spv"}) {
        fs::create_directories((dir / path).parent_path());
        write(dir / path, "fixture");
        records += "file=" + std::string(64, 'a') + " 7 " + path + "\n";
    }
    write(dir / "build-info.txt",
          "REG_LOCAL_BUILD_V2\ncommit=" + commit +
          "\nrun=" + std::to_string(run) + "\nattempt=1\npublished=" +
          std::to_string(time) + "\npassed=64\nskipped=0\nfile_count=9\n" + records + branches);
    return dir;
}

int main() {
    reg::test::TestTempDir temporary("reg-local-catalog");
    auto root = temporary.path();
    auto old = fixture(root, 'a', 1, 100, "branch=master\nbranch=test/self-hosted-reg-ci\n");
    auto recent = fixture(root, 'b', 2, 200, "branch=fix/feature\n");
    auto newestMaster = fixture(root, 'c', 3, 300, "branch=master\n");
    auto invalid = fixture(root, 'd', 4, 400, "branch=master\nbranch=master\n");
    auto incomplete = fixture(root, 'e', 5, 500, "branch=master\n");
    fs::remove(incomplete / "reg_probe.exe");
    auto malformed = fixture(root, 'f', 6, 600, "branch=master"); // no final newline
    fs::create_directory(root / ".staging-123");
    auto builds = scanLocalBuilds(root);
    verify(builds.size() == 3, "reject malformed, duplicate, incomplete, staging");
    auto branches = localBuildBranches(builds);
    verify(branches == std::vector<std::string>{"master", "fix/feature", "test/self-hosted-reg-ci"},
           "master first, exact aliases");
    auto* latest = findLocalBuild(builds, "master");
    verify(latest && latest->directory == newestMaster && latest->passed == 64, "latest master");
    auto* previous = findLocalBuild(builds, "master", old.filename().string());
    verify(previous && previous->directory == old, "pin older commit");
    verify(!findLocalBuild(builds, "master", recent.filename().string()), "no wrong branch");
    verify(!findLocalBuild(builds, "master", "missing"), "no fallback on missing pin");
    verify(!findLocalBuild(builds, "unknown"), "no fallback on missing branch");
    verify(findLocalBuild(builds, "fix/feature")->directory == recent, "feature selection");
    auto fakeHash = [](const fs::path& path) {
        std::ifstream input(path, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(input)), {});
        return std::string(64, bytes == "fixture" ? 'a' : 'b');
    };
    verify(verifyLocalBuild(*latest, fakeHash).empty(), "complete snapshot validates");
    write(newestMaster / "SDL3.dll", "corrupt");
    verify(verifyLocalBuild(*latest, fakeHash).find("checksum mismatch") != std::string::npos,
           "same-size corruption rejected");
    write(newestMaster / "SDL3.dll", "short");
    verify(verifyLocalBuild(*latest, fakeHash).find("size mismatch") != std::string::npos,
           "truncated runtime rejected");
    fs::remove(newestMaster / "SDL3.dll");
    verify(verifyLocalBuild(*latest, fakeHash).find("Missing") != std::string::npos,
           "missing DLL rejected");
    write(newestMaster / "SDL3.dll", "fixture");
    fs::remove(newestMaster / "fonts/Roboto.ttf");
    verify(!verifyLocalBuild(*latest, fakeHash).empty(), "missing resource rejected");
    write(newestMaster / "fonts/Roboto.ttf", "fixture");
    verify(startupUsesLocalBuilds(BuildSelectionState::Invalid, false), "corrupt preference cannot start updater");
    verify(startupUsesLocalBuilds(BuildSelectionState::Local, false), "missing local root cannot start updater");
    verify(!startupUsesLocalBuilds(BuildSelectionState::Bundled, true), "explicit legacy choice preserved");
    verify(startupUsesLocalBuilds(BuildSelectionState::Missing, true), "existing catalogue selects local");
    verify(!startupUsesLocalBuilds(BuildSelectionState::Missing, false), "clean legacy install unchanged");
    verify(validLocalBuildSelection("master", old.filename().string()), "valid pin");
    verify(!validLocalBuildSelection("", old.filename().string()), "pin without branch invalid");
    verify(!validLocalBuildSelection("master", "../other"), "invalid pin");
    verify(!validRuntimePath("fonts/../reg_probe.exe") &&
           !validRuntimePath("C:/unrelated.dll") &&
           !validRuntimePath("config/vtr.toml"), "runtime allowlist");
    fs::remove(newestMaster / "ctest.xml");
    builds = scanLocalBuilds(root);
    verify(findLocalBuild(builds, "master")->directory == old, "latest available tested");
    verify(!findLocalBuild(builds, "master", newestMaster.filename().string()), "removed pin unavailable");
    verify(scanLocalBuilds(root / "absent").empty(), "absent root");
    std::cout << "Local build catalogue regressions passed\n";
}
