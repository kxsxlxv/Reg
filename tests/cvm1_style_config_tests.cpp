#include "render/Cvm1SemanticStyleConfig.hpp"
#include "render/Cvm1SemanticStyle.hpp"

#include "TestTempDir.hpp"
#include <stdexcept>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
using namespace reg::render::cvm1;

namespace {
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
void advanceStamp(const std::filesystem::path& path, std::filesystem::file_time_type old) {
    // The production reloader compares mtimes. A sub-second sleep need not
    // change the filesystem's timestamp (notably on Windows toolchains).
    std::filesystem::last_write_time(path, old + std::chrono::seconds(2));
    require(std::filesystem::last_write_time(path) != old, "test mtime did not change");
}
struct ScopedCwd {
    std::filesystem::path old = std::filesystem::current_path();
    explicit ScopedCwd(const std::filesystem::path& next) { std::filesystem::current_path(next); }
    ~ScopedCwd() { std::error_code ec; std::filesystem::current_path(old, ec); }
};
}

int main() try {
    // The test may run in a persistent CI build directory. Never rewrite a
    // real configuration or assume ownership of a fixed backup path.
    reg::test::TestTempDir fixture("reg-cvm1-style-test");
    ScopedCwd cwd(fixture.path());
    const auto path = std::filesystem::path("config") / "gt-range-ui.json";
    std::filesystem::create_directories(path.parent_path());
    {
        std::ofstream out(path, std::ios::trunc);
        out << R"({"version":2,"styles":{"detection":{"color":"#112233","width":6,"pattern":"dashed","marker_size":10,"label":"custom_label","visible":false}}})";
        out.close();
        require(static_cast<bool>(out), "fixture write failed");
    }
    refreshConfig();
    auto s = current()->style(kDetector);
    require(s.width == 6.0F && s.markerSize == 10.0F, "initial size");
    require(!s.visible && s.label == "custom_label", "initial visibility/label");
    require(s.pattern == Pattern::dashed, "initial pattern");
    require(s.color.r > 0.065F && s.color.r < 0.068F, "initial color");
    const auto firstStamp=std::filesystem::last_write_time(path);

    std::this_thread::sleep_for(std::chrono::milliseconds(340));
    {
        std::ofstream out(path, std::ios::trunc);
        out << R"({"version":2,"styles":{"detection":{"color":"#F5C542","width":3,"visible":true}}})";
        out.close();
        require(static_cast<bool>(out), "fixture write failed");
    }
    advanceStamp(path, firstStamp);
    refreshConfig();
    s = current()->style(kDetector);
    require(s.width == 3.0F && s.visible, "reload changed config");
    const auto secondStamp=std::filesystem::last_write_time(path);

    std::this_thread::sleep_for(std::chrono::milliseconds(340));
    {
        std::ofstream out(path, std::ios::trunc);
        out << "{ broken";
        out.close();
        require(static_cast<bool>(out), "fixture write failed");
    }
    advanceStamp(path, secondStamp);
    refreshConfig();
    require(current()->style(kDetector).width == 3.0F, "invalid config retained previous palette");
    std::cout << "CVM1 style hot reload: PASS\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
