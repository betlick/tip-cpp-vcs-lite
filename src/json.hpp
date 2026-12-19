#pragma once

#include "vcslite/error.hpp"

#include <cctype>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace vcslite::detail {
struct Json {
    enum class Kind { null, string, number, object, array } kind = Kind::null;
    std::string text;
    std::uintmax_t number = 0;
    std::map<std::string, Json> object;
    std::vector<Json> array;

    const Json& at(const std::string& key) const {
        if (kind != Kind::object || object.count(key) == 0)
            throw Error("Missing JSON field: " + key);
        return object.at(key);
    }
    std::string asString() const {
        if (kind != Kind::string) throw Error("Expected JSON string");
        return text;
    }
    std::uintmax_t asNumber() const {
        if (kind != Kind::number) throw Error("Expected JSON integer");
        return number;
    }
    std::string optionalString() const {
        if (kind != Kind::null) return asString();
        return {};
    }
};

inline std::string escapeJson(const std::string& input) {
    const char* hex = "0123456789abcdef";
    std::string result = "\"";
    for (unsigned char ch : input) {
        if (ch == '"' || ch == '\\') { result += '\\'; result += static_cast<char>(ch); }
        else if (ch < 0x20) {
            result += "\\u00"; result += hex[ch >> 4]; result += hex[ch & 15];
        } else result += static_cast<char>(ch);
    }
    return result + '"';
}

class JsonParser {
public:
    explicit JsonParser(const std::string& source) : source_(source) {}
    Json parse() {
        auto result = value();
        space();
        if (pos_ != source_.size()) throw Error("Trailing data in JSON");
        return result;
    }
private:
    const std::string& source_;
    std::size_t pos_ = 0;

    void space() {
        while (pos_ < source_.size() && (source_[pos_] == ' ' || source_[pos_] == '\t' ||
               source_[pos_] == '\r' || source_[pos_] == '\n')) ++pos_;
    }
    bool take(char ch) {
        space();
        if (pos_ < source_.size() && source_[pos_] == ch) { ++pos_; return true; }
        return false;
    }
    void expect(char ch) { if (!take(ch)) throw Error("Malformed JSON"); }
    static unsigned digit(char ch) {
        if (ch >= '0' && ch <= '9') return static_cast<unsigned>(ch - '0');
        if (ch >= 'a' && ch <= 'f') return static_cast<unsigned>(ch - 'a' + 10);
        if (ch >= 'A' && ch <= 'F') return static_cast<unsigned>(ch - 'A' + 10);
        throw Error("Invalid JSON Unicode escape");
    }
    void appendUtf8(std::string& out, unsigned code) {
        if (code <= 0x7f) out += static_cast<char>(code);
        else if (code <= 0x7ff) {
            out += static_cast<char>(0xc0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 63));
        } else if (code <= 0xffff) {
            out += static_cast<char>(0xe0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 63));
            out += static_cast<char>(0x80 | (code & 63));
        } else {
            out += static_cast<char>(0xf0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 63));
            out += static_cast<char>(0x80 | ((code >> 6) & 63));
            out += static_cast<char>(0x80 | (code & 63));
        }
    }
    unsigned unicode() {
        if (pos_ + 4 > source_.size()) throw Error("Incomplete Unicode escape");
        unsigned code = 0;
        for (int i = 0; i < 4; ++i) code = code * 16 + digit(source_[pos_++]);
        return code;
    }
    std::string string() {
        expect('"');
        std::string out;
        while (pos_ < source_.size()) {
            unsigned char ch = static_cast<unsigned char>(source_[pos_++]);
            if (ch == '"') return out;
            if (ch < 0x20) throw Error("Control character in JSON string");
            if (ch != '\\') { out += static_cast<char>(ch); continue; }
            if (pos_ == source_.size()) throw Error("Incomplete JSON escape");
            switch (source_[pos_++]) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned code = unicode();
                    if (code >= 0xd800 && code <= 0xdbff) {
                        if (pos_ + 2 > source_.size() || source_.substr(pos_, 2) != "\\u")
                            throw Error("Missing low surrogate");
                        pos_ += 2;
                        unsigned low = unicode();
                        if (low < 0xdc00 || low > 0xdfff) throw Error("Invalid low surrogate");
                        code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
                    } else if (code >= 0xdc00 && code <= 0xdfff) throw Error("Unexpected low surrogate");
                    appendUtf8(out, code);
                    break;
                }
                default: throw Error("Invalid JSON escape");
            }
        }
        throw Error("Unterminated JSON string");
    }
    Json value(unsigned depth = 0) {
        if (depth > 32) throw Error("JSON nesting limit exceeded");
        space();
        if (pos_ >= source_.size()) throw Error("Missing JSON value");
        Json result;
        char ch = source_[pos_];
        if (ch == '"') { result.kind = Json::Kind::string; result.text = string(); }
        else if (ch == '{') {
            result.kind = Json::Kind::object; ++pos_;
            if (!take('}')) {
                do {
                    auto key = string(); expect(':');
                    if (!result.object.emplace(std::move(key), value(depth + 1)).second)
                        throw Error("Duplicate JSON field");
                } while (take(','));
                expect('}');
            }
        } else if (ch == '[') {
            result.kind = Json::Kind::array; ++pos_;
            if (!take(']')) {
                do { result.array.push_back(value(depth + 1)); } while (take(','));
                expect(']');
            }
        } else if (source_.compare(pos_, 4, "null") == 0) pos_ += 4;
        else if (std::isdigit(static_cast<unsigned char>(ch))) {
            result.kind = Json::Kind::number;
            if (ch == '0' && pos_ + 1 < source_.size() &&
                std::isdigit(static_cast<unsigned char>(source_[pos_ + 1])))
                throw Error("Leading zero in JSON integer");
            do {
                unsigned d = static_cast<unsigned>(source_[pos_++] - '0');
                if (result.number > (std::numeric_limits<std::uintmax_t>::max() - d) / 10)
                    throw Error("JSON integer overflow");
                result.number = result.number * 10 + d;
            } while (pos_ < source_.size() &&
                     std::isdigit(static_cast<unsigned char>(source_[pos_])));
        } else throw Error("Unsupported JSON value");
        return result;
    }
};
} // namespace vcslite::detail
