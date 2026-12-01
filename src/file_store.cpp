#include "vcslite/file_store.hpp"
#include "vcslite/error.hpp"
#include "storage_utils.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iterator>
#include <map>
#include <system_error>
#include <utility>

namespace vcslite {
namespace fs = std::filesystem;
namespace {
using Entries = std::vector<FileEntry>;

std::string key(const fs::path& path) { return path.generic_u8string(); }

// On Windows names must be distinct even on a case-insensitive volume.
struct NameLess {
    bool operator()(const fs::path& a, const fs::path& b) const {
#ifdef _WIN32
        const auto x = a.generic_wstring();
        const auto y = b.generic_wstring();
        const int result = CompareStringOrdinal(x.c_str(), -1, y.c_str(), -1, TRUE);
        if (!result) throw Error("Cannot compare file names");
        return result == CSTR_LESS_THAN;
#else
        return key(a) < key(b);
#endif
    }
};

#ifdef _WIN32
bool sameName(const fs::path& a, const fs::path& b) {
    const NameLess less;
    return !less(a, b) && !less(b, a);
}
#endif

void checkRelative(const fs::path& path) {
    detail::requireSafeRelative(path);
    for (const auto& part : path) {
        const auto name = part.u8string();
        auto folded = name;
        for (auto& ch : folded)
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        if (folded == ".vcslite" || name.find('\\') != std::string::npos ||
            name.find('\0') != std::string::npos)
            throw Error("Unsafe relative path: " + key(path));
#ifdef _WIN32
        if (name.find_first_of("<>:\"|?*") != std::string::npos ||
            name.back() == '.' || name.back() == ' ' ||
            std::any_of(name.begin(), name.end(), [](unsigned char ch) { return ch < 32; }))
            throw Error("Invalid Windows name: " + key(path));
        auto stem = name.substr(0, name.find('.'));
        while (!stem.empty() && stem.back() == ' ') stem.pop_back();
        const auto device = fs::u8path(stem);
        for (const char* reserved : {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"})
            if (sameName(device, reserved)) throw Error("Reserved Windows name: " + key(path));
        for (const char* prefix : {"COM", "LPT"})
            for (const char* suffix : {"1", "2", "3", "4", "5", "6", "7", "8", "9", "\xC2\xB9", "\xC2\xB2", "\xC2\xB3"})
                if (sameName(device, fs::u8path(std::string(prefix) + suffix)))
                    throw Error("Reserved Windows name: " + key(path));
#endif
    }
}

bool entryExists(const fs::path& path) {
    return fs::symlink_status(path).type() != fs::file_type::not_found;
}

// Check the original path component by component, not only its resolved target.
fs::path storagePath(const fs::path& root, const fs::path& target,
                     const char* area, bool mustExist) {
    for (const auto& part : target)
        if (part == "..") throw Error("Unsafe storage path");
    const auto absolute = fs::absolute(target).lexically_normal();
    const auto base = detail::storage(root);
    const auto rel = absolute.lexically_relative(base);
    checkRelative(rel);
    auto part = rel.begin();
    if (*part != area || ++part == rel.end()) throw Error("Invalid storage location");
    detail::requireRegularDirectory(root);
    detail::requireRegularDirectory(base);
    auto current = base;
    for (const auto& component : rel) {
        current /= component;
        detail::rejectReparsePoint(current);
        if (current == absolute && !mustExist) {
            if (entryExists(current)) throw Error("Destination already exists: " + key(current));
        } else {
            detail::requireRegularDirectory(current);
        }
    }
    return absolute;
}

fs::path snapshotPath(const fs::path& root, const fs::path& target) {
    const auto rel = fs::absolute(target).lexically_normal().lexically_relative(detail::storage(root));
    if (rel.empty() || rel.begin() == rel.end() || rel.filename() != "files")
        throw Error("Invalid snapshot path");
    const auto area = *rel.begin();
    if (area != "commits" && area != "backups" && area != "tmp")
        throw Error("Invalid snapshot location");
    if (std::distance(rel.begin(), rel.end()) != 3) throw Error("Invalid snapshot path");
    return storagePath(root, target, area == "commits" ? "commits" :
                       area == "backups" ? "backups" : "tmp", true);
}

void addSize(std::uintmax_t& total, std::uintmax_t size) {
    if (size > maxTotalBytes - total) throw Error("Total file size limit exceeded");
    total += size;
}

void sortEntries(Entries& files) {
    std::sort(files.begin(), files.end(), [](const FileEntry& a, const FileEntry& b) {
        return key(a.relativePath) < key(b.relativePath);
    });
}

// Register both directory prefixes and file names to detect file/directory conflicts.
void checkManifest(const Entries& files) {
    if (files.size() > maxFileCount) throw Error("File count limit exceeded");
    std::uintmax_t total = 0;
    struct Node { fs::path path; bool file; };
    std::map<fs::path, Node, NameLess> seen;
    for (const auto& file : files) {
        checkRelative(file.relativePath);
        addSize(total, file.size);
        fs::path prefix;
        for (auto it = file.relativePath.begin(); it != file.relativePath.end(); ++it) {
            prefix /= *it;
            const bool last = std::next(it) == file.relativePath.end();
            const auto result = seen.emplace(prefix, Node{prefix, last});
            if (!result.second && (last || result.first->second.file ||
                                    key(result.first->second.path) != key(prefix)))
                throw Error("Conflicting manifest path: " + key(prefix));
        }
    }
}

struct Tree {
    Entries files;
    std::vector<fs::path> directories;
};

Tree readTree(const fs::path& base, bool working) {
    detail::requireRegularDirectory(base);
    Tree tree;
    std::uintmax_t total = 0;
    std::map<fs::path, fs::path, NameLess> names;
    for (auto it = fs::recursive_directory_iterator(base); it != fs::recursive_directory_iterator(); ++it) {
        const auto path = it->path();
        const auto rel = path.lexically_relative(base);
        detail::rejectReparsePoint(path);
        if (working && rel == ".vcslite") {
            detail::requireRegularDirectory(path);
            it.disable_recursion_pending();
            continue;
        }
        checkRelative(rel);
        if (!names.emplace(rel, rel).second) throw Error("Conflicting file name: " + key(rel));
        const auto status = it->symlink_status();
        if (fs::is_directory(status)) {
            tree.directories.push_back(rel);
        } else if (fs::is_regular_file(status)) {
            if (tree.files.size() >= maxFileCount) throw Error("File count limit exceeded");
            const auto size = fs::file_size(path);
            addSize(total, size);
            tree.files.push_back({rel, size});
        } else {
            throw Error("Unsupported file type: " + key(rel));
        }
    }
    sortEntries(tree.files);
    checkManifest(tree.files);
    return tree;
}

void requireSameManifest(Entries expected, const Entries& actual) {
    checkManifest(expected);
    sortEntries(expected);
    if (expected.size() != actual.size()) throw Error("Snapshot file count mismatch");
    for (std::size_t i = 0; i < expected.size(); ++i)
        if (key(expected[i].relativePath) != key(actual[i].relativePath) ||
            expected[i].size != actual[i].size)
            throw Error("Snapshot manifest mismatch: " + key(expected[i].relativePath));
}

bool equalBytes(const fs::path& a, const fs::path& b) {
    std::ifstream left(a, std::ios::binary), right(b, std::ios::binary);
    if (!left || !right) throw Error("Cannot open files for comparison");
    std::array<char, 8192> x{}, y{};
    for (;;) {
        left.read(x.data(), static_cast<std::streamsize>(x.size()));
        right.read(y.data(), static_cast<std::streamsize>(y.size()));
        if (left.bad() || right.bad() || (left.fail() && !left.eof()) || (right.fail() && !right.eof()))
            throw Error("Cannot read files for comparison");
        if (left.gcount() != right.gcount() || !std::equal(x.data(), x.data() + left.gcount(), y.data()))
            return false;
        if (left.eof() || right.eof()) return left.eof() && right.eof();
    }
}

void copyFiles(const fs::path& source, const fs::path& destination, const Entries& entries) {
    for (const auto& file : entries) {
        const auto from = source / file.relativePath;
        const auto to = destination / file.relativePath;
        detail::rejectReparsePoint(from);
        if (!fs::is_regular_file(from) || fs::file_size(from) != file.size)
            throw Error("Source file changed: " + key(file.relativePath));
        // Create directories one at a time; refuse links in the destination chain.
        auto current = destination;
        for (const auto& part : file.relativePath.parent_path()) {
            current /= part;
            if (!fs::create_directory(current)) detail::requireRegularDirectory(current);
        }
        detail::rejectReparsePoint(to);
        if (entryExists(to)) throw Error("Destination file already exists: " + key(file.relativePath));
        // Binary streams preserve contents and do not inherit read-only attributes.
        std::ifstream input(from, std::ios::binary);
        if (!input) throw Error("Cannot read file: " + key(file.relativePath));
        std::ofstream output(to, std::ios::binary | std::ios::trunc);
        if (!output) throw Error("Cannot create file: " + key(file.relativePath));
        std::array<char, 8192> buffer{};
        std::uintmax_t copied = 0;
        while (input) {
            input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const auto count = input.gcount();
            if (static_cast<std::uintmax_t>(count) > file.size - copied)
                throw Error("Source file grew during copying");
            output.write(buffer.data(), count);
            if (!output) throw Error("Cannot write file: " + key(file.relativePath));
            copied += static_cast<std::uintmax_t>(count);
        }
        if (input.bad() || !input.eof() || copied != file.size)
            throw Error("Cannot read complete file: " + key(file.relativePath));
        output.close();
        if (!output) throw Error("Cannot finish file: " + key(file.relativePath));
    }
}

void createCopy(const fs::path& source, const fs::path& destination, const Entries& files) {
    if (!fs::create_directory(destination)) throw Error("Snapshot already exists");
    try {
        copyFiles(source, destination, files);
        requireSameManifest(files, readTree(destination, false).files);
        for (const auto& file : files)
            if (!equalBytes(source / file.relativePath, destination / file.relativePath))
                throw Error("Source file changed during copying");
        requireSameManifest(files, readTree(source, true).files);
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(destination, ignored);
        throw;
    }
}

void replaceWorking(const fs::path& root, const fs::path& snapshot) {
    const auto target = readTree(snapshot, false);
    auto current = readTree(root, true);
    // Do not change working data until all target files are readable.
    for (const auto& file : target.files) {
        std::ifstream input(snapshot / file.relativePath, std::ios::binary);
        if (!input) throw Error("Cannot read snapshot file: " + key(file.relativePath));
    }
    for (const auto& file : current.files) {
        const auto path = root / file.relativePath;
        detail::rejectReparsePoint(path);
        if (!fs::remove(path)) throw Error("Working file disappeared: " + key(file.relativePath));
    }
    // Reverse traversal removes children before parents. Empty directories are not versioned.
    for (auto it = current.directories.rbegin(); it != current.directories.rend(); ++it) {
        const auto path = root / *it;
        detail::rejectReparsePoint(path);
        if (!fs::remove(path)) throw Error("Cannot remove directory: " + key(*it));
    }
    copyFiles(snapshot, root, target.files);
    requireSameManifest(target.files, readTree(root, true).files);
}
} // namespace

FileStore::FileStore(fs::path workingRoot)
    : workingRoot_(fs::absolute(workingRoot).lexically_normal()) {
    if (workingRoot_.has_relative_path() && workingRoot_.filename().empty())
        workingRoot_ = workingRoot_.parent_path();
}

std::vector<FileEntry> FileStore::scan() const {
    return readTree(workingRoot_, true).files;
}

StatusResult FileStore::compare(const std::optional<fs::path>& snapshotFilesDirectory) const {
    const auto working = scan();
    StatusResult result;
    if (!snapshotFilesDirectory) {
        for (const auto& file : working) result.added.push_back(file.relativePath);
        return result;
    }
    const auto snapshot = snapshotPath(workingRoot_, *snapshotFilesDirectory);
    const auto previous = readTree(snapshot, false).files;
    std::size_t i = 0, j = 0;
    while (i < working.size() || j < previous.size()) {
        if (j == previous.size() || (i < working.size() && key(working[i].relativePath) < key(previous[j].relativePath))) {
            result.added.push_back(working[i++].relativePath);
        } else if (i == working.size() || key(previous[j].relativePath) < key(working[i].relativePath)) {
            result.deleted.push_back(previous[j++].relativePath);
        } else {
            const auto& a = working[i++];
            const auto& b = previous[j++];
            if (a.size != b.size || !equalBytes(workingRoot_ / a.relativePath, snapshot / b.relativePath))
                result.modified.push_back(a.relativePath);
        }
    }
    return result;
}

void FileStore::saveSnapshot(const fs::path& destinationFilesDirectory, const Entries& files) const {
    const auto destination = storagePath(workingRoot_, destinationFilesDirectory, "tmp", false);
    const auto relative = destination.lexically_relative(detail::storage(workingRoot_));
    if (destination.filename() != "files" || std::distance(relative.begin(), relative.end()) != 3)
        throw Error("Invalid snapshot destination");
    requireSameManifest(files, scan());
    createCopy(workingRoot_, destination, files);
}

void FileStore::validateSnapshot(const fs::path& snapshotFilesDirectory, const Entries& manifest) const {
    const auto snapshot = snapshotPath(workingRoot_, snapshotFilesDirectory);
    requireSameManifest(manifest, readTree(snapshot, false).files);
}

fs::path FileStore::backup() const {
    const auto files = scan();
    const auto parent = detail::storage(workingRoot_) / "backups";
    detail::requireRegularDirectory(detail::storage(workingRoot_));
    detail::requireRegularDirectory(parent);
    const auto destination = detail::uniquePath(parent, "backup-");
    storagePath(workingRoot_, destination, "backups", false);
    if (!fs::create_directory(destination)) throw Error("Backup already exists");
    try {
        createCopy(workingRoot_, destination / "files", files);
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(destination, ignored);
        throw;
    }
    return destination;
}

void FileStore::restore(const fs::path& snapshotFilesDirectory) const {
    replaceWorking(workingRoot_, snapshotPath(workingRoot_, snapshotFilesDirectory));
}

void FileStore::rollback(const fs::path& backupDirectory) const {
    const auto backup = storagePath(workingRoot_, backupDirectory, "backups", true);
    const auto relative = backup.lexically_relative(detail::storage(workingRoot_));
    if (std::distance(relative.begin(), relative.end()) != 2) throw Error("Invalid backup location");
    replaceWorking(workingRoot_, snapshotPath(workingRoot_, backup / "files"));
}
} // namespace vcslite
