#include "capture/BmpWriter.hpp"

#include <array>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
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
static std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(bool(in), "cannot open fixture");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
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
        const fs::path directory(argv[1]);
        require(fs::is_empty(directory), "use a fresh directory");
        constexpr std::array<std::uint8_t, 4> dummy{20, 40, 60, 255};
        std::error_code error;
        require(fs::is_character_file(fs::status("/dev/full", error)) && !error,
            "standard /dev/full device unavailable");

        // A device is not an ordinary local output destination.
        for (const auto order : {PixelOrder::Rgba8, PixelOrder::Bgra8}) {
            bool rejected = false;
            try { writeBmp32("/dev/full", 1, 1, dummy, order); }
            catch (const std::runtime_error&) { rejected = true; }
            require(rejected, "write to /dev/full returned success");
        }
        std::cout << "PASS special-device output rejected in both orders\n";

        const auto previous = directory / "previous.bmp";
        writeBmp32(previous, 1, 1, dummy, PixelOrder::Rgba8);
        const auto original = read(previous);
        constexpr std::array<std::uint8_t, 4> other{1, 2, 3, 255};

        struct rlimit saved{};
        require(getrlimit(RLIMIT_FSIZE, &saved) == 0, "getrlimit");
        auto limited = saved;
        limited.rlim_cur = 1;
        const auto oldSignal = std::signal(SIGXFSZ, SIG_IGN);
        require(oldSignal != SIG_ERR && setrlimit(RLIMIT_FSIZE, &limited) == 0,
            "limit setup");
        bool rejected = false, previousRejected = false;
        const auto limitedPath = directory / "limited.bmp";
        try { writeBmp32(limitedPath, 1, 1, dummy, PixelOrder::Rgba8); }
        catch (const std::runtime_error&) { rejected = true; }
        try { writeBmp32(previous, 1, 1, other, PixelOrder::Rgba8); }
        catch (const std::runtime_error&) { previousRejected = true; }
        require(setrlimit(RLIMIT_FSIZE, &saved) == 0, "restore limit");
        std::signal(SIGXFSZ, oldSignal);
        require(rejected && previousRejected, "limited output returned success");
        require(!fs::exists(limitedPath), "failed create published partial file");
        require(read(previous) == original, "failed replacement changed existing file");
        noStaging(directory);
        std::cout << "PASS failed create publishes nothing; previous BMP remains unchanged\n";

        rejected = false;
        try { writeBmp32(directory, 1, 1, dummy, PixelOrder::Rgba8); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "directory output accepted");
        std::cout << "PASS directory output rejected\n";

        const auto link = directory / "link.bmp";
        fs::create_symlink(previous, link);
        rejected = false;
        try { writeBmp32(link, 1, 1, other, PixelOrder::Bgra8); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected && fs::is_symlink(link) && read(previous) == original,
            "symlink destination was modified");
        std::cout << "PASS symlink and its target preserved\n";

        for (const auto order : {PixelOrder::Rgba8, PixelOrder::Bgra8}) {
            const auto path = directory /
                (order == PixelOrder::Rgba8 ? "rgba.bmp" : "bgra.bmp");
            writeBmp32(path, 1, 1, dummy, order);
            require(fs::file_size(path) == 58, "normal complete size mismatch");
        }
        writeBmp32(previous, 1, 1, other, PixelOrder::Rgba8);
        require(read(previous) != original && fs::file_size(previous) == 58,
            "normal replacement failed");
        const auto nested = directory / "new-subdir" / "new.bmp";
        writeBmp32(nested, 1, 1, dummy, PixelOrder::Rgba8);
        require(fs::file_size(nested) == 58, "missing parent not created");
        noStaging(directory);
        noStaging(nested.parent_path());
        std::cout << "PASS complete create and replacement, both orders, missing parent, no staging residue\n";

        const auto invalid = directory / "invalid.bmp";
        const auto max = std::numeric_limits<std::uint32_t>::max();
        for (const auto dimensions : {std::array<std::uint32_t, 2>{max, max},
                std::array<std::uint32_t, 2>{0x80000000U, 0x80000000U},
                std::array<std::uint32_t, 2>{max, 1}}) {
            rejected = false;
            try { writeBmp32(invalid, dimensions[0], dimensions[1], {}, PixelOrder::Rgba8); }
            catch (const std::overflow_error&) { rejected = true; }
            require(rejected && !fs::exists(invalid), "oversize dimensions were not rejected");
        }
        rejected = false;
        try { writeBmp32(invalid, 2, 2, dummy, PixelOrder::Rgba8); }
        catch (const std::invalid_argument&) { rejected = true; }
        require(rejected && !fs::exists(invalid), "buffer mismatch was not rejected");
        noStaging(directory);
        std::cout << "PASS oversize dimensions and buffer mismatch rejected before output\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
}
