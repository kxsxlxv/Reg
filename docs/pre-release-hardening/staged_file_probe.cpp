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
using reg::launcher::detail::writeStagedLocalTextFile;
static void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
static std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(bool(in), "cannot open fixture");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
static void write(const fs::path& path, const std::string& value) {
    writeStagedLocalTextFile(path, value, std::ios::binary,
        [](const auto& staged, const auto& target) { fs::rename(staged, target); });
}
static void noStaging(const fs::path& root) {
    for (const auto& entry : fs::directory_iterator(root)) {
        require(entry.path().filename().string().find(".reg-local-write-") != 0,
            "staging artifact remains");
    }
}
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const fs::path root(argv[1]);
        require(fs::is_empty(root), "use a fresh directory");
        const auto dest = root / "state.json";
        const auto oldTemporary = root / "state.json.tmp";
        std::ofstream(oldTemporary) << "unowned";
        const std::string binary("a\r\nb\0c", 6);
        write(dest, "old");
        bool published = false;
        writeStagedLocalTextFile(dest, binary, std::ios::binary,
            [&](const auto& staged, const auto& target) {
                require(read(staged) == binary && read(target) == "old",
                    "publication called before complete write");
                fs::rename(staged, target);
                published = true;
            });
        require(published && read(dest) == binary, "binary data altered");
        noStaging(root);
        std::cout << "PASS complete binary staging before publication\n";

        bool rejected = false;
        try {
            writeStagedLocalTextFile(dest, "new", std::ios::binary,
                [](const auto&, const auto&) { throw std::runtime_error("injected publish failure"); });
        } catch (const std::runtime_error&) { rejected = true; }
        require(rejected && read(dest) == binary, "failed publication modified destination");
        noStaging(root);
        std::cout << "PASS publish failure leaves previous bytes intact\n";

        struct rlimit saved{};
        require(getrlimit(RLIMIT_FSIZE, &saved) == 0, "getrlimit");
        auto limited = saved;
        limited.rlim_cur = 1;
        const auto oldSignal = std::signal(SIGXFSZ, SIG_IGN);
        require(oldSignal != SIG_ERR && setrlimit(RLIMIT_FSIZE, &limited) == 0, "limit setup");
        published = false;
        rejected = false;
        try {
            writeStagedLocalTextFile(dest, "exceeds limit", std::ios::binary,
                [&](const auto&, const auto&) { published = true; });
        } catch (const std::runtime_error&) { rejected = true; }
        require(setrlimit(RLIMIT_FSIZE, &saved) == 0, "restore limit");
        std::signal(SIGXFSZ, oldSignal);
        require(rejected && !published && read(dest) == binary, "failed write reached publication");
        noStaging(root);
        std::cout << "PASS write failure never invokes publication\n";

        constexpr int writers = 6, iterations = 40;
        const std::string initial(16384, 'x');
        write(dest, initial);
        std::vector<std::string> values;
        for (int i=0; i<writers; ++i) values.emplace_back(16384, static_cast<char>('a'+i));
        std::atomic<bool> finished{false};
        std::atomic<int> reads{0};
        std::exception_ptr readerError, writerErrors[writers];
        std::thread reader([&] {
            try {
                do {
                    const auto value = read(dest);
                    bool valid = value == initial;
                    for (const auto& expected : values) valid |= value == expected;
                    require(valid, "reader observed incomplete file");
                    ++reads;
                } while (!finished.load());
            } catch (...) { readerError = std::current_exception(); }
        });
        std::vector<std::thread> threads;
        for (int i=0; i<writers; ++i) {
            threads.emplace_back([&, i] {
                try { for(int j=0; j<iterations; ++j) write(dest, values[i]); }
                catch (...) { writerErrors[i] = std::current_exception(); }
            });
        }
        for (auto& thread : threads) thread.join();
        finished.store(true);
        reader.join();
        if (readerError) std::rethrow_exception(readerError);
        for (auto error : writerErrors) if (error) std::rethrow_exception(error);
        require(reads.load() > 0, "no read observations");
        require(read(oldTemporary) == "unowned", "old fixed-name artifact was modified");
        noStaging(root);
        std::cout << "PASS " << writers*iterations << " replacements and " << reads.load()
                  << " concurrent reader observations; old fixed .tmp preserved\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
}
