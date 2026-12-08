#include "launcher/LocalTextFile.hpp"

#include <csignal>
#include <exception>
#include <filesystem>
#include <functional>
#include <iterator>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <sys/resource.h>

namespace fs = std::filesystem;
using reg::launcher::detail::replaceLocalTextFile;

static void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
static std::string contents(const fs::path& path) {
    std::ifstream in(path);
    require(bool(in), "read failed");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
static void noStaging(const fs::path& path) {
    for (const auto& entry : fs::directory_iterator(path)) {
        require(entry.path().filename().string().find(".reg-local-write-") != 0,
                "unexpected temporary artifact");
    }
}
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const fs::path root(argv[1]);
        require(fs::is_empty(root), "probe directory must be empty");
        const auto file = root / "selection.txt";
        replaceLocalTextFile(file, "first\n");
        require(contents(file) == "first\n", "first write");
        replaceLocalTextFile(file, "second\n");
        require(contents(file) == "second\n", "replacement");
        noStaging(root);
        std::cout << "PASS new and replacement file\n";

        const auto blocked = root / "blocked";
        fs::create_directory(blocked);
        replaceLocalTextFile(blocked / "sentinel", "keep\n");
        bool failed = false;
        try { replaceLocalTextFile(blocked, "new\n"); }
        catch (const fs::filesystem_error&) { failed = true; }
        require(failed && contents(blocked / "sentinel") == "keep\n", "failed rename damaged directory");
        noStaging(root);
        std::cout << "PASS failed replacement preserves existing directory and sentinel\n";

        // Linux-only controlled write failure. Limits apply only to this probe.
        struct rlimit saved{};
        require(getrlimit(RLIMIT_FSIZE, &saved) == 0, "getrlimit failed");
        const auto oldSignal = std::signal(SIGXFSZ, SIG_IGN);
        require(oldSignal != SIG_ERR, "signal failed");
        auto limited = saved;
        limited.rlim_cur = 1;
        require(setrlimit(RLIMIT_FSIZE, &limited) == 0, "setrlimit failed");
        failed = false;
        try { replaceLocalTextFile(file, "this write exceeds the limit\n"); }
        catch (const std::runtime_error&) { failed = true; }
        require(setrlimit(RLIMIT_FSIZE, &saved) == 0, "restore limit failed");
        std::signal(SIGXFSZ, oldSignal);
        require(failed && contents(file) == "second\n", "failed write damaged old value");
        noStaging(root);
        std::cout << "PASS controlled write failure preserves previous file\n";

        std::exception_ptr failures[2];
        auto writer = [&](int n, const std::string& value) {
            try { for (int i=0; i<25; ++i) replaceLocalTextFile(file, value); }
            catch (...) { failures[n] = std::current_exception(); }
        };
        const std::string a(500, 'a'), b(500, 'b');
        std::thread one(writer, 0, std::cref(a));
        std::thread two(writer, 1, std::cref(b));
        one.join(); two.join();
        for (auto error : failures) if (error) std::rethrow_exception(error);
        const auto final = contents(file);
        require(final == a || final == b, "mixed or partial value");
        noStaging(root);
        std::cout << "PASS 50 concurrent replacements, no partial final value or temp residue\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << '\n';
        return 1;
    }
}
