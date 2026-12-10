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
void require(bool ok) { if (!ok) throw std::runtime_error("CVM1 style check failed"); }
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
        require(static_cast<bool>(out));
    }
    refreshConfig();
    auto s = current()->style(kDetector);
    require(s.width == 6.0F && s.markerSize == 10.0F);
    require(!s.visible && s.label == "custom_label");
    require(s.pattern == Pattern::dashed);
    require(s.color.r > 0.065F && s.color.r < 0.068F);

    std::this_thread::sleep_for(std::chrono::milliseconds(340));
    {
        std::ofstream out(path, std::ios::trunc);
        out << R"({"version":2,"styles":{"detection":{"color":"#F5C542","width":3,"visible":true}}})";
        out.close();
        require(static_cast<bool>(out));
    }
    refreshConfig();
    s = current()->style(kDetector);
    require(s.width == 3.0F && s.visible);

    std::this_thread::sleep_for(std::chrono::milliseconds(340));
    {
        std::ofstream out(path, std::ios::trunc);
        out << "{ broken";
        out.close();
        require(static_cast<bool>(out));
    }
    refreshConfig();
    require(current()->style(kDetector).width == 3.0F);
    std::cout << "CVM1 style hot reload: PASS\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
