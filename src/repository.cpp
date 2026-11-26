#include "vcslite/repository.hpp"
#include "vcslite/error.hpp"
#include "storage_utils.hpp"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <utility>

namespace vcslite {
namespace fs = std::filesystem;
namespace {

std::string nextId(const fs::path& root, const std::optional<std::string>& latest) {
    std::uintmax_t maximum = latest ? std::stoull(*latest) : 0;
    const auto commits = detail::storage(root) / "commits";
    detail::requireRegularDirectory(commits);
    for (const auto& entry : fs::directory_iterator(commits)) {
        const auto name = entry.path().filename().string();
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos)
            throw Error("Invalid commit directory");
        maximum = std::max(maximum, static_cast<std::uintmax_t>(std::stoull(name)));
    }
    if (maximum >= 999'999'999'999'999'999ULL) throw Error("Commit IDs exhausted");
    std::ostringstream out;
    out << std::setw(6) << std::setfill('0') << (maximum + 1);
    return out.str();
}

std::string utcNow() {
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    if (gmtime_s(&utc, &now) != 0) throw Error("Cannot read UTC time");
#else
    if (!gmtime_r(&now, &utc)) throw Error("Cannot read UTC time");
#endif
    char result[32];
    if (!std::strftime(result, sizeof(result), "%Y-%m-%dT%H:%M:%SZ", &utc))
        throw Error("Cannot format UTC time");
    return result;
}

} // namespace

Repository::Repository(fs::path root)
    : root_(std::move(root)), metadata_(root_), files_(root_) {}

bool Repository::init() {
    detail::requireRegularDirectory(root_);
    const auto base = detail::storage(root_);
    if (fs::exists(base) || fs::is_symlink(fs::symlink_status(base))) {
        detail::requireRegularDirectory(base);
        const auto existing = metadata_.readState();
        (void)existing;
        return false;
    }
    try {
        fs::create_directory(base);
        fs::create_directory(base / "commits");
        fs::create_directory(base / "tmp");
        fs::create_directory(base / "backups");
        metadata_.writeState({std::nullopt, std::nullopt});
    } catch (...) { fs::remove_all(base); throw; }
    return true;
}

Commit Repository::commit(const std::string& message) {
    if (message.find_first_not_of(" \t\n\r\v\f") == std::string::npos)
        throw Error("Commit message cannot be empty");
    auto state = metadata_.readState();
    if (state.head != state.latest)
        throw Error("Cannot commit from an older HEAD; checkout the latest commit first");
    if (state.head) {
        const auto previous = metadata_.readCommit(*state.head);
        const auto snapshot = detail::storage(root_) / "commits" / previous.id / "files";
        files_.validateSnapshot(snapshot, previous.files);
        if (files_.compare(snapshot).empty()) throw Error("No changes to commit");
    }
    const auto entries = files_.scan();
    const auto id = nextId(root_, state.latest);
    const auto tempParent = detail::storage(root_) / "tmp";
    detail::requireRegularDirectory(tempParent);
    const auto temporary = detail::uniquePath(tempParent, "commit-");
    const auto published = detail::storage(root_) / "commits" / id;
    Commit commit{id, state.head, utcNow(), message, entries};
    bool isPublished = false;
    try {
        fs::create_directory(temporary);
        files_.saveSnapshot(temporary / "files", entries);
        metadata_.writeCommit(commit, temporary);
        fs::rename(temporary, published);
        isPublished = true;
        metadata_.writeState({id, id});
    } catch (...) {
        if (isPublished) fs::remove_all(published);
        else fs::remove_all(temporary);
        throw;
    }
    return commit;
}

HistoryResult Repository::log() const {
    const auto state = metadata_.readState();
    return {metadata_.readHistory(), state.head};
}

StatusResult Repository::status() const {
    const auto state = metadata_.readState();
    if (!state.head) return files_.compare(std::nullopt);
    const auto current = metadata_.readCommit(*state.head);
    const auto snapshot = detail::storage(root_) / "commits" / current.id / "files";
    files_.validateSnapshot(snapshot, current.files);
    return files_.compare(snapshot);
}

CheckoutResult Repository::checkout(const std::string& id, bool force) {
    auto state = metadata_.readState();
    const auto target = metadata_.readCommit(id);
    const auto targetFiles = detail::storage(root_) / "commits" / id / "files";
    files_.validateSnapshot(targetFiles, target.files);
    std::optional<fs::path> headFiles;
    if (state.head) {
        const auto head = metadata_.readCommit(*state.head);
        headFiles = detail::storage(root_) / "commits" / head.id / "files";
        files_.validateSnapshot(*headFiles, head.files);
    }
    const auto changes = files_.compare(headFiles);
    if (!changes.empty() && !force)
        throw Error("Unsaved changes; use --force to preserve a backup");
    const auto backup = files_.backup();
    try {
        files_.restore(targetFiles);
        state.head = id;
        metadata_.writeState(state);
    } catch (const std::exception& error) {
        const auto reason = std::string(error.what());
        try {
            files_.rollback(backup);
            fs::remove_all(backup);
        } catch (const std::exception& rollbackError) {
            throw Error("Checkout failed: " + reason + "; rollback failed: " +
                        rollbackError.what() + "; backup: " + backup.u8string());
        }
        throw Error("Checkout failed: " + reason);
    }
    if (force) return {backup};
    fs::remove_all(backup);
    return {};
}
} // namespace vcslite
