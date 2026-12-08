#include "launcher/LocalTextFile.hpp"
#include <atomic>
#include <csignal>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <sys/resource.h>

namespace fs = std::filesystem;
using reg::launcher::detail::createLocalTextFile;
using reg::launcher::detail::replaceLocalTextFile;
static void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
static std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(bool(in), "cannot open fixture");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
static void noStaging(const fs::path& path) {
    for (const auto& entry : fs::directory_iterator(path)) {
        require(entry.path().filename().string().find(".reg-local-write-") != 0,
            "staging artifact remains");
    }
}
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const fs::path root(argv[1]);
        require(fs::is_empty(root), "use a fresh directory");
        const auto initial = root / "example.txt";
        createLocalTextFile(initial, "original\n");
        require(read(initial) == "original\n", "create mismatch");

        bool rejected = false;
        try { createLocalTextFile(initial, "replacement\n"); }
        catch (const fs::filesystem_error&) { rejected = true; }
        require(rejected && read(initial) == "original\n", "existing file replaced");
        const auto directory = root / "occupied";
        fs::create_directory(directory);
        replaceLocalTextFile(directory / "sentinel", "keep");
        const auto symlink = root / "dangling";
        fs::create_symlink(root / "absent", symlink);
        for (const auto& path : {directory, symlink}) {
            rejected = false;
            try { createLocalTextFile(path, "new"); }
            catch (const fs::filesystem_error&) { rejected = true; }
            require(rejected, "occupied path accepted");
        }
        require(read(directory / "sentinel") == "keep" && fs::is_symlink(symlink),
            "occupied fixture changed");
        noStaging(root);
        std::cout << "PASS create, existing file, directory, dangling symlink\n";

        struct rlimit saved{};
        require(getrlimit(RLIMIT_FSIZE, &saved) == 0, "getrlimit");
        auto limited = saved;
        limited.rlim_cur = 1;
        const auto oldSignal = std::signal(SIGXFSZ, SIG_IGN);
        require(oldSignal != SIG_ERR && setrlimit(RLIMIT_FSIZE, &limited) == 0, "limit setup");
        const auto incomplete = root / "incomplete";
        bool createFailed = false, replaceFailed = false;
        try { createLocalTextFile(incomplete, "exceeds limit"); }
        catch (const std::runtime_error&) { createFailed = true; }
        try { replaceLocalTextFile(initial, "exceeds limit"); }
        catch (const std::runtime_error&) { replaceFailed = true; }
        require(setrlimit(RLIMIT_FSIZE, &saved) == 0, "restore limit");
        std::signal(SIGXFSZ, oldSignal);
        require(createFailed && !fs::exists(incomplete) && replaceFailed &&
            read(initial) == "original\n", "write failure published data");
        noStaging(root);
        std::cout << "PASS failed create publishes nothing; failed replacement preserves prior data\n";

        // First writer owns the name; later writers may not replace its contents.
        constexpr int rounds = 40, writers = 8;
        for (int round = 0; round < rounds; ++round) {
            const auto destination = root / ("race-" + std::to_string(round));
            std::atomic<int> ready{0}, successes{0}, winner{-1};
            std::atomic<bool> go{false};
            std::exception_ptr errors[writers];
            std::vector<std::thread> threads;
            for (int i=0; i<writers; ++i) {
                threads.emplace_back([&, i] {
                    ready.fetch_add(1);
                    while (!go.load()) std::this_thread::yield();
                    try {
                        createLocalTextFile(destination, std::to_string(i) + "\n");
                        winner.store(i);
                        successes.fetch_add(1);
                    } catch (const fs::filesystem_error& e) {
                        if (e.code() != std::errc::file_exists) errors[i] = std::current_exception();
                    } catch (...) { errors[i] = std::current_exception(); }
                });
            }
            while (ready.load() != writers) std::this_thread::yield();
            go.store(true);
            for (auto& thread : threads) thread.join();
            for (auto error : errors) if (error) std::rethrow_exception(error);
            require(successes.load() == 1, "not exactly one creator");
            require(read(destination) == std::to_string(winner.load()) + "\n", "winner data changed");
            noStaging(root);
        }
        std::cout << "PASS 40 rounds, 320 concurrent attempts, exactly one winner per name\n";
        replaceLocalTextFile(initial, "updated\n");
        require(read(initial) == "updated\n", "explicit replacement did not work");
        noStaging(root);
        std::cout << "PASS explicit replacement remains permitted\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
}
