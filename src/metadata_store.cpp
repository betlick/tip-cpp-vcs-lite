#include "vcslite/metadata_store.hpp"
#include "vcslite/error.hpp"
#include "json.hpp"
#include "storage_utils.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <limits>
#include <set>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

namespace vcslite {
namespace fs = std::filesystem;
namespace {

bool validId(const std::string& id) {
    if (id.size() < 6 || id.size() > 18 ||
        (id.front() == '0' && id.find_first_not_of('0') == std::string::npos)) return false;
    if (!std::all_of(id.begin(), id.end(), [](unsigned char ch) { return std::isdigit(ch); }))
        return false;
    if (id.size() > 6 && id.front() == '0') return false;
    if (id.size() == 6 && id == "000000") return false;
    return true;
}

std::uintmax_t numericId(const std::string& id) {
    if (!validId(id)) throw Error("Invalid commit ID: " + id);
    std::uintmax_t n = 0;
    for (char ch : id) {
        unsigned digit = static_cast<unsigned>(ch - '0');
        if (n > (std::numeric_limits<std::uintmax_t>::max() - digit) / 10)
            throw Error("Commit ID overflow");
        n = n * 10 + digit;
    }
    if (n < 1 || (n < 1'000'000 && id.size() != 6)) throw Error("Invalid commit ID");
    return n;
}

std::optional<std::string> optionalId(const detail::Json& json) {
    if (json.kind == detail::Json::Kind::null) return std::nullopt;
    auto value = json.asString();
    numericId(value);
    return value;
}

void exactFields(const detail::Json& value, std::initializer_list<const char*> fields) {
    if (value.kind != detail::Json::Kind::object || value.object.size() != fields.size())
        throw Error("Invalid JSON object fields");
    for (const auto* field : fields) value.at(field);
}

std::string serializeState(const RepositoryState& state) {
    return "{\"head\":" + (state.head ? detail::escapeJson(*state.head) : "null") +
           ",\"latest\":" + (state.latest ? detail::escapeJson(*state.latest) : "null") + "}\n";
}

std::string serializeCommit(const Commit& commit) {
    std::string result = "{\"id\":" + detail::escapeJson(commit.id) +
        ",\"parentId\":" + (commit.parentId ? detail::escapeJson(*commit.parentId) : "null") +
        ",\"createdAt\":" + detail::escapeJson(commit.createdAt) +
        ",\"message\":" + detail::escapeJson(commit.message) + ",\"files\":[";
    bool first = true;
    for (const auto& file : commit.files) {
        if (!first) result += ',';
        first = false;
        result += "{\"path\":" + detail::escapeJson(file.relativePath.generic_u8string()) +
                  ",\"size\":" + std::to_string(file.size) + "}";
    }
    return result + "]}\n";
}

bool validTime(const std::string& time) {
    if (time.size() != 20 || time[4] != '-' || time[7] != '-' || time[10] != 'T' ||
        time[13] != ':' || time[16] != ':' || time[19] != 'Z') return false;
    for (std::size_t i = 0; i < 19; ++i)
        if (i != 4 && i != 7 && i != 10 && i != 13 && i != 16 &&
            !std::isdigit(static_cast<unsigned char>(time[i]))) return false;
    const auto number = [&](std::size_t pos) {
        return (time[pos] - '0') * 10 + (time[pos + 1] - '0');
    };
    const int year = 100 * number(0) + number(2);
    const int month = number(5), day = number(8);
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const int days[] = {0, 31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return year > 0 && month >= 1 && month <= 12 && day >= 1 && day <= days[month] &&
           number(11) < 24 && number(14) < 60 && number(17) < 60;
}

void validateState(const RepositoryState& state) {
    if (state.head.has_value() != state.latest.has_value())
        throw Error("Inconsistent repository state");
    if (state.head && numericId(*state.head) > numericId(*state.latest))
        throw Error("HEAD exceeds latest");
}

} // namespace

MetadataStore::MetadataStore(fs::path workingRoot) : workingRoot_(std::move(workingRoot)) {}

RepositoryState MetadataStore::readState() const {
    return loadState(nullptr);
}

RepositoryState MetadataStore::loadState(std::vector<Commit>* history) const {
    const auto file = detail::storage(workingRoot_) / "state.json";
    detail::requireInsideStorage(workingRoot_, file);
    auto root = detail::JsonParser(detail::readText(file)).parse();
    exactFields(root, {"head", "latest"});
    RepositoryState state{optionalId(root.at("head")), optionalId(root.at("latest"))};
    validateState(state);

    // Gaps in the numbering are legal. Each parent must be the preceding published ID.
    const auto parent = detail::storage(workingRoot_) / "commits";
    detail::requireRegularDirectory(parent);
    std::vector<std::string> ids;
    for (const auto& entry : fs::directory_iterator(parent)) {
        const auto id = entry.path().filename().u8string();
        numericId(id);
        ids.push_back(id);
    }
    std::sort(ids.begin(), ids.end(), [](const auto& a, const auto& b) {
        return a.size() == b.size() ? a < b : a.size() < b.size();
    });
    std::optional<std::string> previous;
    bool foundHead = !state.head;
    for (const auto& id : ids) {
        auto commit = readCommit(id);
        if (commit.parentId != previous) throw Error("Broken parent chain at commit " + id);
        if (state.head == id) foundHead = true;
        previous = id;
        if (history) history->push_back(std::move(commit));
    }
    if (!foundHead || previous != state.latest)
        throw Error("Repository state does not match published commits");
    return state;
}

void MetadataStore::writeState(const RepositoryState& state) const {
    validateState(state);
    const auto base = detail::storage(workingRoot_);
    detail::requireInsideStorage(workingRoot_, base / "state.json");
    detail::requireRegularDirectory(base);
    const auto target = base / "state.json";
    detail::rejectReparsePoint(target);
    const auto temporary = detail::uniquePath(base, "state-");
    try {
        detail::writeText(temporary, serializeState(state));
#ifdef _WIN32
        if (!MoveFileExW(temporary.c_str(), target.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw Error("Cannot replace state.json");
#else
        fs::rename(temporary, target);
#endif
    } catch (...) { fs::remove(temporary); throw; }
}

Commit MetadataStore::readCommit(const std::string& id) const {
    numericId(id);
    const auto base = detail::storage(workingRoot_) / "commits" / id;
    detail::requireInsideStorage(workingRoot_, base / "meta.json");
    detail::requireRegularDirectory(base);
    auto root = detail::JsonParser(detail::readText(base / "meta.json")).parse();
    exactFields(root, {"id", "parentId", "createdAt", "message", "files"});
    Commit commit;
    commit.id = root.at("id").asString();
    if (commit.id != id) throw Error("Commit metadata ID mismatch");
    commit.parentId = optionalId(root.at("parentId"));
    if (commit.parentId && numericId(*commit.parentId) >= numericId(id))
        throw Error("Invalid commit parent");
    commit.createdAt = root.at("createdAt").asString();
    if (!validTime(commit.createdAt)) throw Error("Invalid commit timestamp");
    commit.message = root.at("message").asString();
    if (commit.message.find_first_not_of(" \t\n\r\v\f") == std::string::npos)
        throw Error("Empty commit message");
    const auto& files = root.at("files");
    if (files.kind != detail::Json::Kind::array || files.array.size() > maxFileCount)
        throw Error("Invalid commit manifest");
    std::uintmax_t total = 0;
    std::set<std::string> paths;
    for (const auto& item : files.array) {
        exactFields(item, {"path", "size"});
        const auto name = item.at("path").asString();
        if (name.empty() || name.find('\0') != std::string::npos ||
            name.find('\\') != std::string::npos ||
            !paths.insert(name).second) throw Error("Invalid manifest path");
        auto path = fs::u8path(name);
        detail::requireSafeRelative(path);
        if (path.generic_u8string() != name) throw Error("Noncanonical manifest path");
        const auto size = item.at("size").asNumber();
        if (size > maxTotalBytes - total) throw Error("Commit size limit exceeded");
        total += size;
        commit.files.push_back({path, size});
    }
    return commit;
}

void MetadataStore::writeCommit(const Commit& commit, const fs::path& temporaryDirectory) const {
    numericId(commit.id);
    detail::requireInsideStorage(workingRoot_, temporaryDirectory / "meta.json");
    detail::requireRegularDirectory(temporaryDirectory);
    if (fs::exists(temporaryDirectory / "meta.json")) throw Error("Metadata already exists");
    detail::writeText(temporaryDirectory / "meta.json", serializeCommit(commit));
}

std::vector<Commit> MetadataStore::readHistory() const {
    return readLog().commits;
}

HistoryResult MetadataStore::readLog() const {
    HistoryResult result;
    result.head = loadState(&result.commits).head;
    std::reverse(result.commits.begin(), result.commits.end());
    return result;
}
} // namespace vcslite
