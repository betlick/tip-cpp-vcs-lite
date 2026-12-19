#include "test_support.hpp"
#include "vcslite/repository.hpp"
#include "vcslite/cli.hpp"
#include "json.hpp"

#include <iostream>
#include <sstream>

namespace fs = std::filesystem;
using namespace vcslite;
using namespace test;

namespace {
struct Fixture {
    TempDirectory temp;
    const fs::path root = temp.path / "work";
    const fs::path base = root / ".vcslite";
    const fs::path state = base / "state.json";
    const fs::path file = root / "app.ini";
    Repository repo{root};
    MetadataStore meta{root};

    Fixture() {
        fs::create_directory(root);
        require(repo.init(), "init");
        write(file, "one");
        (void)repo.commit("first");
        write(file, "two");
        (void)repo.commit("second");
    }
};

void jsonStrings() {
    using namespace detail;
    const std::string bytes("a\0\b\f\n\r\t\"\\", 9);
    require(JsonParser(escapeJson(bytes)).parse().asString() == bytes, "control bytes");
    const auto object = JsonParser(R"({"s":"\u0410\u20ac\ud83d\ude80","esc":"\/\b\f\n\r\t"})").parse();
    require(object.at("s").asString() == u8"А€🚀", "Unicode escapes");
    require(object.at("esc").asString() == "/\b\f\n\r\t", "short escapes");
    require(JsonParser("  [null, {}, 42] ").parse().array.at(2).asNumber() == 42, "array");
}

void jsonErrors() {
    for (const std::string input : {"", "null null", "01", "-2", "18446744073709551616",
            R"({"a":1,"a":2})", R"({"a":{})", "[1,]", R"("\q")", R"("\u12")",
            R"("\uD800")", R"("\uD800\u1234")", R"("\uDC00")", R"("\uX000")", "\"a\nb\""}) {
        rejects([&] { (void)detail::JsonParser(input).parse(); }, "Accepted JSON: " + input);
    }
    rejects([] { (void)detail::JsonParser(std::string(200, '[') + std::string(200, ']')).parse(); },
            "Excessive nesting accepted");
}

void stateErrors() {
    Fixture f;
    const auto before = read(f.state);
    for (const std::string state : {
            R"({"head":null})", R"({"head":1,"latest":"000002"})",
            R"({"head":"000001","latest":null})", R"({"head":"000002","latest":"000001"})",
            R"({"head":"000001","latest":"000003"})", R"({"head":null,"latest":null})",
            R"({"head":"000001","latest":"000001"})"}) {
        write(f.state, state);
        rejects([&] { (void)f.repo.commit("blocked"); }, "Accepted state: " + state);
        rejects([&] { (void)f.repo.checkout("000001", true); }, "Checkout accepted " + state);
        require(read(f.state) == state && read(f.file) == "two", "State error changed data");
    }
    write(f.state, before);
    rejects([&] { f.meta.writeState({"000002", "000001"}); }, "Wrote head above latest");
    require(read(f.state) == before, "Invalid write replaced state");
}

void metadataErrors() {
    Fixture f;
    const auto path = f.base / "commits/000002/meta.json";
    const auto state = read(f.state);
    const auto original = read(path);
    const auto time = f.meta.readCommit("000002").createdAt;
    const std::pair<std::string, std::string> errors[] = {
        {"000002", "000003"}, {"\"000001\"", "null"}, {"000001", "000002"},
        {time, "2025-02-29T01:00:00Z"}, {time, "2026-01-01T24:00:00Z"},
        {"second", " "}, {"\"message\"", "\"unknown\""}, {"\"size\":3", "\"size\":100000001"},
        {"\"size\":3", "\"size\":\"3\""}, {"app.ini", "a/../b"}, {"app.ini", ".vcslite/state.json"},
        {"app.ini", "app.ini\\u0000extra"}, {"app.ini", "/absolute"},
        {"\"files\":[", "\"files\":[{\"path\":\"app.ini\",\"size\":3},"}
    };
    for (const auto& item : errors) {
        auto bad = original;
        bad.replace(bad.find(item.first), item.first.size(), item.second);
        write(path, bad);
        rejects([&] { (void)f.repo.log(); }, "Accepted metadata: " + bad);
        rejects([&] { (void)f.repo.checkout("000001", true); }, "Checkout accepted " + bad);
        require(read(f.file) == "two" && read(f.state) == state && fs::is_empty(f.base / "backups"),
                "Corruption changed data or created a backup");
    }
}

void history() {
    Fixture f;
    const auto before = read(f.state);
    for (const auto* id : {"0", "000000", "0000001", "-00001", "1e0001", "../foo", "999999",
                           "1234567890123456789"}) {
        rejects([&] { (void)f.repo.checkout(id, true); }, std::string("Accepted ID ") + id);
        require(read(f.state) == before && read(f.file) == "two", "Invalid ID changed data");
    }
    (void)f.repo.checkout("000001");
    write(f.file, "changed");
    rejects([&] { (void)f.repo.commit("branch"); }, "Branch created");
    const auto old = f.repo.log();
    require(old.head == "000001" && old.commits.size() == 2 && old.commits[0].id == "000002" &&
            old.commits[1].id == "000001" && !old.commits[1].parentId, "History after checkout");
    const auto result = f.repo.checkout("000002", true);
    require(result.preservedBackup && read(*result.preservedBackup / "files/app.ini") == "changed",
            "Lost unsaved version");
    write(f.file, "three");
    const std::string message = u8"Настройки \"test\" \\ \n v3";
    auto third = f.repo.commit(message);
    require(third.id == "000003" && third.parentId == "000002", "Incorrect parent");
    require(f.repo.log().commits.at(0).message == message, "Message did not round-trip");
    fs::remove_all(f.base / "commits/000002");
    rejects([&] { (void)f.repo.log(); }, "Broken chain accepted");
}

void cliOutput() {
    Fixture f;
    const auto cwd = fs::current_path();
    fs::current_path(f.root);
    struct Restore { fs::path path; ~Restore() { fs::current_path(path); } } restore{cwd};
    auto run = [](const std::vector<std::string>& args, int expected) {
        std::ostringstream out, err;
        require(CLI{}.run(args, out, err) == expected, "Wrong exit code for " + args[0]);
        return std::make_pair(out.str(), err.str());
    };
    const auto help = run({"--help"}, 0);
    for (auto token : {"init", "commit -m", "status", "log", "checkout <id>", "--force", "backup"})
        require(help.first.find(token) != std::string::npos && help.second.empty(), "Incomplete help");
    write(f.file, "edit");
    const auto rejected = run({"checkout", "000001"}, 1);
    require(rejected.first.empty() && rejected.second.find("Unsaved changes") != std::string::npos,
            "Expected diagnostic on stderr");
    const auto forced = run({"checkout", "000001", "--force"}, 0);
    const auto backup = fs::directory_iterator(f.base / "backups")->path();
    require(forced.second.find("Warning:") == 0 && forced.first.find(backup.u8string()) != std::string::npos,
            "Missing warning or real backup path");
    const auto log = run({"log"}, 0);
    require(log.first == "000002  " + f.meta.readCommit("000002").createdAt + "  second\n000001 (HEAD)  "
                         + f.meta.readCommit("000001").createdAt + "  first\n", "Incorrect log or HEAD");
}

#ifndef _WIN32
void rollback() {
    Fixture f;
    const auto before = read(f.state);
    write(f.file, "unsaved");
    fs::permissions(f.base, fs::perms::owner_read | fs::perms::owner_exec);
    struct Unlock {
        fs::path base;
        ~Unlock() { std::error_code ec; fs::permissions(base, fs::perms::owner_all, ec); }
    } unlock{f.base};
    if (std::ofstream(f.base / "probe")) {
        std::cout << "SKIP: process bypasses file permissions\n";
        return;
    }
    rejects([&] { (void)f.repo.commit("blocked"); }, "Unexpected publication");
    require(!fs::exists(f.base / "commits/000003") && fs::is_empty(f.base / "tmp"),
            "Failed publication leaked files");
    try {
        (void)f.repo.checkout("000001", true);
        throw std::runtime_error("Unexpected checkout success");
    } catch (const Error& error) {
        require(std::string(error.what()).find("Checkout failed: Cannot write metadata") == 0,
                error.what());
    }
    require(read(f.file) == "unsaved" && read(f.state) == before && fs::is_empty(f.base / "backups"),
            "Rollback failed to restore original files and HEAD");
}
#endif
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    const std::string name = argv[1];
    try {
        if (name == "json_strings") jsonStrings();
        else if (name == "json_errors") jsonErrors();
        else if (name == "state_errors") stateErrors();
        else if (name == "metadata_errors") metadataErrors();
        else if (name == "history") history();
        else if (name == "cli_output") cliOutput();
#ifndef _WIN32
        else if (name == "rollback") rollback();
#endif
        else return 2;
    } catch (const std::exception& e) {
        std::cerr << name << ": " << e.what() << '\n';
        return 1;
    }
    return 0;
}
