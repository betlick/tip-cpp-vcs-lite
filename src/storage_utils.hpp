#pragma once

#include "vcslite/error.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vcslite::detail {
namespace fs = std::filesystem;

inline fs::path storage(const fs::path& root) { return root / ".vcslite"; }

inline void rejectReparsePoint(const fs::path& path) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        throw Error("Reparse point is not supported: " + path.u8string());
#else
    if (fs::is_symlink(fs::symlink_status(path)))
        throw Error("Symbolic link is not supported: " + path.u8string());
#endif
}

inline void requireRegularDirectory(const fs::path& path) {
    rejectReparsePoint(path);
    if (!fs::is_directory(path))
        throw Error("Not a regular directory: " + path.u8string());
}

inline void requireSafeRelative(const fs::path& path) {
    if (path.empty() || path.is_absolute() || path.has_root_path())
        throw Error("Invalid relative path");
    for (const auto& part : path)
        if (part == "." || part == ".." || part.empty() || part == ".vcslite")
            throw Error("Unsafe relative path: " + path.u8string());
}

inline void requireInsideStorage(const fs::path& root, const fs::path& target) {
    const auto base = fs::weakly_canonical(storage(root));
    const auto resolved = fs::weakly_canonical(target);
    const auto relative = resolved.lexically_relative(base);
    if (relative.empty() || relative == "." || relative.is_absolute())
        throw Error("Path is outside storage");
    for (const auto& part : relative)
        if (part == "..") throw Error("Path is outside storage");
    fs::path current = storage(root);
    if (fs::exists(current) || fs::is_symlink(fs::symlink_status(current)))
        requireRegularDirectory(current);
    for (const auto& part : relative.parent_path()) {
        current /= part;
        if (fs::exists(current) || fs::is_symlink(fs::symlink_status(current)))
            requireRegularDirectory(current);
    }
}

inline fs::path uniquePath(const fs::path& parent, const std::string& prefix) {
    const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
    for (unsigned i = 0; i < 1000; ++i) {
        auto candidate = parent / (prefix + std::to_string(seed) + "-" + std::to_string(i));
        if (!fs::exists(candidate) && !fs::is_symlink(fs::symlink_status(candidate)))
            return candidate;
    }
    throw Error("Could not allocate temporary path");
}

inline std::string readText(const fs::path& path) {
    rejectReparsePoint(path);
    if (!fs::is_regular_file(path))
        throw Error("Missing or unsafe metadata: " + path.u8string());
    if (fs::file_size(path) > 2'000'000) throw Error("Metadata is too large");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw Error("Cannot read metadata");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

inline void writeText(const fs::path& path, const std::string& content) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output || !(output << content) || !(output.flush()))
        throw Error("Cannot write metadata: " + path.u8string());
}
} // namespace vcslite::detail
