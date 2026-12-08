#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
namespace fs = std::filesystem;

// Same filesystem predicate and exception as the UI guard. This neutral
// probe intentionally does not link or exercise the launcher.
void requireUnusedPath(const fs::path& path) {
    if (fs::symlink_status(path).type() != fs::file_type::not_found) {
        throw std::runtime_error("Профиль с таким именем уже существует");
    }
}
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const fs::path dir(argv[1]);
    if (!fs::is_empty(dir)) return 3;
    requireUnusedPath(dir / "new.json");
    requireUnusedPath(dir / "missing" / "new.json");
    std::cout << "PASS unused path and missing parent\n";
    const auto existing = dir / "existing.json";
    std::ofstream(existing) << "unchanged\n";
    fs::create_directory(dir / "directory.json");
    fs::create_symlink(dir / "missing-target", dir / "dangling.json");
    for (const auto& p : {existing, dir / "directory.json", dir / "dangling.json"}) {
        try {
            requireUnusedPath(p);
            std::cerr << "FAIL occupied path was allowed\n";
            return 4;
        } catch (const std::runtime_error&) {}
    }
    std::ifstream in(existing);
    std::string value;
    std::getline(in, value);
    if (value != "unchanged" || !fs::is_symlink(dir / "dangling.json")) return 5;
    std::cout << "PASS occupied file, directory, dangling symlink; original data intact\n";
}
