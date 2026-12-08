#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

void checkedWrite(const std::filesystem::path& path, const std::string& name) {
    std::ofstream out(path, std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot store selected profile");
    out << name << '\n';
    out.close();
    if (!out) throw std::runtime_error("Cannot store selected profile");
}

int main(int argc, char** argv) {
    if (argc != 2) return 10;
    const std::filesystem::path dir(argv[1]);
    checkedWrite(dir / "selection.txt", "example");
    std::ifstream in(dir / "selection.txt");
    std::string value;
    if (!std::getline(in, value) || value != "example") return 11;
    std::cout << "PASS normal write and read back\n";
    try {
        checkedWrite(dir / "missing" / "selection.txt", "example");
        return 12;
    } catch (const std::runtime_error&) {
        std::cout << "PASS open error surfaced\n";
    }
    {
        std::ofstream old("/dev/full", std::ios::trunc);
        if (!old) return 13;
        old << "example\n";
        if (!old) return 14;
        old.close();
        if (old) return 15;
        std::cout << "PASS control: open and insert succeeded, close failed\n";
    }
    try {
        checkedWrite("/dev/full", "example");
        return 16;
    } catch (const std::runtime_error&) {
        std::cout << "PASS buffered write failure surfaced\n";
    }
}
