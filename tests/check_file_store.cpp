#include "vcslite/file_store.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;
using vcslite::FileStore;
using vcslite::FileEntry;

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <class Function>
void rejects(Function action, const char* message) {
    try { action(); } catch (const std::exception&) { return; }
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
    ~TempDirectory() { std::error_code ec; fs::remove_all(path, ec); }
};

void write(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    require(static_cast<bool>(out), "Cannot write test file");
}

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(static_cast<bool>(in), "Cannot read test file");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void testFileStore() {
    TempDirectory temp;
    const auto root = temp.path / "work";
    const auto storage = root / ".vcslite";
    const auto first = storage / "tmp" / "first" / "files";
    fs::create_directories(first.parent_path());
    fs::create_directories(storage / "backups");
    fs::create_directories(storage / "commits");
    write(storage / "state.json", "internal");
    FileStore store(root);
    require(store.scan().empty(), "Storage must be excluded");
    require(store.compare(std::nullopt).empty(), "Empty status");

    const auto unicode = fs::u8path(u8"данные/файл с пробелом.bin");
    const std::string bytes("\x00\xFF\r\nA", 5);
    write(root / unicode, bytes);
    write(root / "note.txt", "abc");
    write(root / "file-to-dir", "file");
    write(root / "dir-to-file" / "child.txt", "child");
    write(root / "empty.txt", "");
    const auto manifest = store.scan();
    require(manifest.size() == 5, "Scan file count");
    require(store.compare(std::nullopt).added.size() == 5, "Initial status");
    store.saveSnapshot(first, manifest);
    store.validateSnapshot(first, manifest);
    require(read(first / unicode) == bytes, "Binary/Unicode snapshot");
    require(store.compare(first).empty(), "Clean snapshot");
    const auto stale = storage / "tmp" / "stale" / "files";
    fs::create_directories(stale.parent_path());
    write(root / "late.txt", "late");
    rejects([&] { store.saveSnapshot(stale, manifest); }, "Stale manifest accepted");
    require(!fs::exists(stale), "Stale snapshot created");
    fs::remove(root / "late.txt");
    rejects([&] { store.saveSnapshot(first, manifest); }, "Snapshot overwrite allowed");
    rejects([&] { store.saveSnapshot(temp.path / "outside", manifest); }, "Outside write allowed");
    require(!fs::exists(temp.path / "outside"), "Unexpected outside write");
    auto bad = manifest;
    bad.push_back({"../escape", 0});
    rejects([&] { store.validateSnapshot(first, bad); }, "Traversal manifest allowed");
    bad = manifest;
    bad.push_back(manifest.front());
    rejects([&] { store.validateSnapshot(first, bad); }, "Duplicate manifest allowed");
    bad = {{temp.path / "external.txt", 0}};
    rejects([&] { store.validateSnapshot(first, bad); }, "Absolute manifest path allowed");
    bad = {{"parent", 0}, {"parent/child", 0}};
    rejects([&] { store.validateSnapshot(first, bad); }, "File/directory manifest conflict allowed");
    bad = manifest;
    ++bad.front().size;
    rejects([&] { store.validateSnapshot(first, bad); }, "Wrong file size allowed");
    write(first / "extra.txt", "extra");
    rejects([&] { store.validateSnapshot(first, manifest); }, "Extra file allowed");
    fs::remove(first / "extra.txt");
    fs::remove(first / "empty.txt");
    rejects([&] { store.validateSnapshot(first, manifest); }, "Missing file allowed");
    write(first / "empty.txt", "");

    const auto oldTime = fs::last_write_time(root / "note.txt");
    write(root / "note.txt", "xyz"); // same size, different bytes
    fs::last_write_time(root / "note.txt", oldTime);
    fs::remove(root / "empty.txt");
    write(root / "new.txt", "new");
    const auto status = store.compare(first);
    require(status.added == std::vector<fs::path>{"new.txt"}, "Added files");
    require(status.modified == std::vector<fs::path>{"note.txt"}, "Byte comparison");
    require(status.deleted == std::vector<fs::path>{"empty.txt"}, "Deleted files");

    fs::remove(root / "file-to-dir");
    write(root / "file-to-dir" / "child.txt", "directory");
    fs::remove_all(root / "dir-to-file");
    write(root / "dir-to-file", "now a file");
    const auto backup = store.backup();
    require(read(backup / "files" / "new.txt") == "new", "Backup bytes");
    store.restore(first);
    require(store.compare(first).empty(), "Restore exact file set");
    require(read(root / "file-to-dir") == "file", "Directory to file");
    require(read(root / "dir-to-file" / "child.txt") == "child", "File to directory");
    require(read(storage / "state.json") == "internal", "Storage changed");
    store.rollback(backup);
    require(store.compare(backup / "files").empty(), "Recovery from backup");
    require(read(root / "note.txt") == "xyz", "Recovery bytes");
    require(fs::exists(backup / "files" / "new.txt"), "Backup removed by FileStore");

    // Empty snapshots must also restore correctly.
    const auto empty = storage / "tmp" / "empty" / "files";
    fs::create_directories(empty);
    store.validateSnapshot(empty, {});
    store.restore(empty);
    require(store.scan().empty(), "Empty restore");
    const auto savedEmpty = storage / "tmp" / "saved-empty" / "files";
    fs::create_directories(savedEmpty.parent_path());
    store.saveSnapshot(savedEmpty, {});
    store.validateSnapshot(savedEmpty, {});
    store.rollback(backup);
    require(store.compare(backup / "files").empty(), "Recovery after empty restore");

    // The test may not have permission to create symbolic links on Windows.
    write(temp.path / "external.txt", "external");
    std::error_code ec;
    fs::create_symlink(temp.path / "external.txt", root / "link", ec);
    if (!ec) {
        rejects([&] { (void)store.scan(); }, "Symbolic link accepted");
        rejects([&] { store.restore(first); }, "Restore followed symbolic link");
        require(read(temp.path / "external.txt") == "external", "External file changed");
        fs::remove(root / "link");
        fs::create_symlink(temp.path / "external.txt", first / "link");
        rejects([&] { store.validateSnapshot(first, manifest); }, "Snapshot link accepted");
        fs::remove(first / "link");
    } else {
        std::cout << "SKIP: file symbolic links unavailable: " << ec.message() << '\n';
    }
    ec.clear();
    fs::create_directory_symlink(first.parent_path(), storage / "tmp" / "alias", ec);
    if (!ec) {
        rejects([&] { store.validateSnapshot(storage / "tmp" / "alias" / "files", manifest); },
                "Redirected storage path accepted");
        fs::remove(storage / "tmp" / "alias");
    } else {
        std::cout << "SKIP: directory symbolic links unavailable: " << ec.message() << '\n';
    }

#ifdef _WIN32
    bad = {{"ABC.txt", 0}, {"abc.txt", 0}};
    rejects([&] { store.validateSnapshot(empty, bad); }, "Case collision accepted");
    bad = {{"NUL.txt", 0}};
    rejects([&] { store.validateSnapshot(empty, bad); }, "Device name accepted");

    // Deny deletion of one file while permitting reads. A partial restore must
    // not destroy the backup; after releasing the handle it can be recovered.
    const auto lockedBackup = store.backup();
    struct FileHandle {
        HANDLE value;
        ~FileHandle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    };
    {
        const auto locked = root / "note.txt";
        FileHandle handle{CreateFileW(locked.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr)};
        require(handle.value != INVALID_HANDLE_VALUE, "Cannot prepare locked-file test");
        rejects([&] { store.restore(first); }, "Locked file deletion unexpectedly succeeded");
        require(read(lockedBackup / "files" / "note.txt") == "xyz", "Backup lost after restore error");
    }
    store.rollback(lockedBackup);
    require(store.compare(lockedBackup / "files").empty(), "Recovery after locked file");
#endif

    store.restore(empty);
    for (std::uintmax_t i = 0; i < vcslite::maxFileCount; ++i)
        write(root / ("item-" + std::to_string(i)), "");
    require(store.scan().size() == vcslite::maxFileCount, "Exact file count limit rejected");
    write(root / ("item-" + std::to_string(vcslite::maxFileCount)), "");
    rejects([&] { (void)store.scan(); }, "File count limit not enforced");
    for (std::uintmax_t i = 0; i <= vcslite::maxFileCount; ++i)
        fs::remove(root / ("item-" + std::to_string(i)));
    write(root / "large.bin", "");
    fs::resize_file(root / "large.bin", vcslite::maxTotalBytes);
    require(store.scan().front().size == vcslite::maxTotalBytes, "Exact size limit rejected");
    fs::resize_file(root / "large.bin", vcslite::maxTotalBytes + 1);
    rejects([&] { (void)store.scan(); }, "File size limit not enforced");
    fs::remove(root / "large.bin");
}
} // namespace

int main() {
    try { testFileStore(); }
    catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "FileStore checks passed\n";
    return 0;
}
