#include "TestTempDir.hpp"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using reg::test::TestTempDir;

static void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const fs::path parent(argv[1]);
        require(fs::is_empty(parent), "probe requires an empty directory");
        fs::create_directory(parent / "fixture");
        std::ofstream(parent / "fixture" / "sentinel") << "unchanged";
        fs::path normal;
        {
            TestTempDir fixture("fixture", parent);
            normal = fixture.path();
            require(fs::is_directory(normal), "not acquired");
            require(normal != parent / "fixture", "fixed path acquired");
            fs::create_directory(normal / "nested");
            std::ofstream(normal / "nested" / "file") << "disposable";
        }
        require(!fs::exists(normal), "ordinary cleanup failed");
        std::cout << "PASS unique ownership and ordinary nested cleanup\n";

        fs::path unwound;
        try {
            TestTempDir fixture("fixture", parent);
            unwound = fixture.path();
            throw std::runtime_error("synthetic failure");
        } catch (const std::runtime_error&) {}
        require(!unwound.empty() && !fs::exists(unwound), "exception cleanup failed");
        std::cout << "PASS cleanup after exception\n";

        bool rejected = false;
        try {
            TestTempDir fixture("fixture", parent / "fixture" / "sentinel");
        } catch (const fs::filesystem_error&) { rejected = true; }
        require(rejected, "non-directory parent was accepted");
        std::cout << "PASS failed acquisition preserves unowned file\n";

        std::mutex mutex;
        std::set<fs::path> paths;
        std::vector<std::thread> threads;
        std::exception_ptr errors[8];
        for (int i = 0; i < 8; ++i) {
            threads.emplace_back([&, i] {
                try {
                    for (int j=0; j<25; ++j) {
                        TestTempDir fixture("fixture", parent);
                        const auto path = fixture.path();
                        {
                            std::lock_guard<std::mutex> lock(mutex);
                            require(paths.insert(path).second, "name reused");
                        }
                        std::ofstream(path / "data") << i;
                    }
                } catch (...) { errors[i] = std::current_exception(); }
            });
        }
        for (auto& thread : threads) thread.join();
        for (const auto& error : errors) if (error) std::rethrow_exception(error);
        require(paths.size() == 200, "missing fixtures");
        for (const auto& path : paths) require(!fs::exists(path), "stale fixture");
        std::ifstream sentinel(parent / "fixture" / "sentinel");
        std::string value;
        sentinel >> value;
        require(value == "unchanged", "unowned data modified");
        std::cout << "PASS 200 parallel acquisitions, no residue, fixed-path data untouched\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
}
