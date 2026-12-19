#pragma once

#include "vcslite/error.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace test {
namespace fs = std::filesystem;

inline void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

template <class Exception = vcslite::Error, class Function>
void rejects(Function action, const std::string& message) {
    try { action(); } catch (const Exception&) { return; }
    throw std::runtime_error(message);
}

struct TempDirectory {
    fs::path path;
    TempDirectory() {
        const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
        for (int i = 0; i < 1000; ++i) {
            auto candidate = fs::temp_directory_path() /
                ("vcslite-test-" + std::to_string(seed) + "-" + std::to_string(i));
            if (fs::create_directory(candidate)) { path = candidate; return; }
        }
        throw std::runtime_error("Cannot create test directory");
    }
    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;
    ~TempDirectory() { std::error_code ec; fs::remove_all(path, ec); }
};

inline void write(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    require(static_cast<bool>(out), "Cannot write " + path.u8string());
}

inline std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(static_cast<bool>(in), "Cannot read " + path.u8string());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
} // namespace test
