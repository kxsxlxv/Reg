#include "capture/BmpWriter.hpp"

#include <array>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <sys/resource.h>

namespace fs = std::filesystem;
using reg::capture::PixelOrder;
using reg::capture::writeBmp32;

static void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const fs::path directory(argv[1]);
        require(fs::is_empty(directory), "use a fresh directory");
        constexpr std::array<std::uint8_t, 4> dummy{20, 40, 60, 255};
        std::error_code error;
        require(fs::is_character_file(fs::status("/dev/full", error)) && !error,
            "standard /dev/full device unavailable");

        // A 1x1 BMP fits a typical output stream buffer. The actual device
        // rejects output; a successful return would be a false saved result.
        for (const auto order : {PixelOrder::Rgba8, PixelOrder::Bgra8}) {
            bool rejected = false;
            try { writeBmp32("/dev/full", 1, 1, dummy, order); }
            catch (const std::runtime_error&) { rejected = true; }
            require(rejected, "write to /dev/full returned success");
        }
        std::cout << "PASS both dummy pixel orders report /dev/full failure\n";

        struct rlimit saved{};
        require(getrlimit(RLIMIT_FSIZE, &saved) == 0, "getrlimit");
        auto limited = saved;
        limited.rlim_cur = 1;
        const auto oldSignal = std::signal(SIGXFSZ, SIG_IGN);
        require(oldSignal != SIG_ERR && setrlimit(RLIMIT_FSIZE, &limited) == 0,
            "limit setup");
        bool rejected = false;
        try { writeBmp32(directory / "limited.bmp", 1, 1, dummy, PixelOrder::Rgba8); }
        catch (const std::runtime_error&) { rejected = true; }
        require(setrlimit(RLIMIT_FSIZE, &saved) == 0, "restore limit");
        std::signal(SIGXFSZ, oldSignal);
        require(rejected, "limited output returned success");
        std::cout << "PASS controlled regular-file write failure reported\n";

        rejected = false;
        try { writeBmp32(directory, 1, 1, dummy, PixelOrder::Rgba8); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "directory output accepted");
        std::cout << "PASS open failure reported\n";

        for (const auto order : {PixelOrder::Rgba8, PixelOrder::Bgra8}) {
            const auto path = directory /
                (order == PixelOrder::Rgba8 ? "rgba.bmp" : "bgra.bmp");
            writeBmp32(path, 1, 1, dummy, order);
            require(fs::file_size(path) == 58, "normal complete size mismatch");
        }
        std::cout << "PASS normal complete writes in both orders\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
}
