// Minimal, strict JSON value + parser/serializer for the local MCP control plane.
// No locale-dependent behavior; UTF-8 only. Numbers are kept as double/int64.
#pragma once
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace scanner {
namespace mcp {

struct Json {
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool boolean = false;
    bool integral = false;
    long long integer = 0;
    double number = 0;
    std::string text;
    std::vector<Json> items;
    // Parallel vectors avoid std::pair<std::string, Json> with an incomplete type (MSVC C2079).
    std::vector<std::string> keys;
    std::vector<Json> values;

    static Json null() { return Json(); }
    static Json makeBool(bool value) { Json j; j.kind = Kind::Bool; j.boolean = value; return j; }
    static Json makeInt(long long value) { Json j; j.kind = Kind::Number; j.integral = true; j.integer = value; j.number = static_cast<double>(value); return j; }
    static Json makeNumber(double value) { Json j; j.kind = Kind::Number; j.number = value; return j; }
    static Json makeString(std::string value) { Json j; j.kind = Kind::String; j.text = std::move(value); return j; }
    static Json makeArray() { Json j; j.kind = Kind::Array; return j; }
    static Json makeObject() { Json j; j.kind = Kind::Object; return j; }

    bool isObject() const { return kind == Kind::Object; }
    bool isArray() const { return kind == Kind::Array; }
    bool isString() const { return kind == Kind::String; }
    bool isNumber() const { return kind == Kind::Number; }
    bool isBool() const { return kind == Kind::Bool; }
    bool isNull() const { return kind == Kind::Null; }

    void set(const std::string& key, Json value) {
        for (size_t i = 0; i < keys.size(); ++i) if (keys[i] == key) { values[i] = std::move(value); return; }
        keys.push_back(key); values.push_back(std::move(value));
    }
    void push(Json value) { items.push_back(std::move(value)); }
    const Json* find(const std::string& key) const {
        if (kind != Kind::Object) return nullptr;
        for (size_t i = 0; i < keys.size(); ++i) if (keys[i] == key) return &values[i];
        return nullptr;
    }
    bool has(const std::string& key) const { return find(key) != nullptr; }
    size_t size() const { return keys.size(); }
    const std::string& keyAt(size_t i) const { return keys[i]; }
    const Json& valueAt(size_t i) const { return values[i]; }
};

inline void appendUtf8(std::string& out, std::uint32_t code) {
    if (code <= 0x7f) out.push_back(static_cast<char>(code));
    else if (code <= 0x7ff) {
        out.push_back(static_cast<char>(0xc0 | (code >> 6)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
    } else if (code <= 0xffff) {
        out.push_back(static_cast<char>(0xe0 | (code >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | (code >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
    }
}

inline void appendEscaped(std::string& out, const std::string& text) {
    out.push_back('"');
    for (const char raw : text) {
        const unsigned char ch = static_cast<unsigned char>(raw);
        switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (ch < 0x20) {
                static const char* digits = "0123456789abcdef";
                out += "\\u00";
                out.push_back(digits[(ch >> 4) & 0xf]);
                out.push_back(digits[ch & 0xf]);
            } else out.push_back(static_cast<char>(ch));
        }
    }
    out.push_back('"');
}

inline void serialize(const Json& value, std::string& out) {
    switch (value.kind) {
    case Json::Kind::Null: out += "null"; break;
    case Json::Kind::Bool: out += value.boolean ? "true" : "false"; break;
    case Json::Kind::Number:
        if (value.integral) out += std::to_string(value.integer);
        else {
            if (!std::isfinite(value.number)) { out += "null"; break; }
            char buffer[64]{}; snprintf(buffer, sizeof(buffer), "%.17g", value.number); out += buffer;
        }
        break;
    case Json::Kind::String: appendEscaped(out, value.text); break;
    case Json::Kind::Array: {
        out.push_back('[');
        for (size_t i = 0; i < value.items.size(); ++i) { if (i) out.push_back(','); serialize(value.items[i], out); }
        out.push_back(']');
        break;
    }
    case Json::Kind::Object: {
        out.push_back('{');
        for (size_t i = 0; i < value.keys.size(); ++i) {
            if (i) out.push_back(',');
            appendEscaped(out, value.keys[i]);
            out.push_back(':');
            serialize(value.values[i], out);
        }
        out.push_back('}');
        break;
    }
    }
}

class Parser {
public:
    explicit Parser(const std::string& source) : source_(source) {}
    bool parse(Json& result, std::string& error) {
        skipWhitespace();
        if (!parseValue(result, 0)) { error = error_; return false; }
        skipWhitespace();
        if (position_ != source_.size()) { error = "trailing data"; return false; }
        return true;
    }
private:
    const std::string& source_;
    size_t position_ = 0;
    std::string error_;

    void skipWhitespace() {
        while (position_ < source_.size()) {
            const char ch = source_[position_];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') ++position_;
            else break;
        }
    }
    bool fail(const char* message) { if (error_.empty()) error_ = message; return false; }
    bool parseValue(Json& result, int depth) {
        if (depth > 64) return fail("nesting too deep");
        skipWhitespace();
        if (position_ >= source_.size()) return fail("unexpected end");
        const char ch = source_[position_];
        if (ch == '{') return parseObject(result, depth);
        if (ch == '[') return parseArray(result, depth);
        if (ch == '"') { result = Json::makeString(std::string()); return parseString(result.text); }
        if (ch == 't' && source_.compare(position_, 4, "true") == 0) { position_ += 4; result = Json::makeBool(true); return true; }
        if (ch == 'f' && source_.compare(position_, 5, "false") == 0) { position_ += 5; result = Json::makeBool(false); return true; }
        if (ch == 'n' && source_.compare(position_, 4, "null") == 0) { position_ += 4; result = Json::null(); return true; }
        if (ch == '-' || (ch >= '0' && ch <= '9')) return parseNumber(result);
        return fail("unexpected character");
    }
    bool parseObject(Json& result, int depth) {
        result = Json::makeObject();
        ++position_;
        skipWhitespace();
        if (position_ < source_.size() && source_[position_] == '}') { ++position_; return true; }
        while (true) {
            skipWhitespace();
            if (position_ >= source_.size() || source_[position_] != '"') return fail("expected object key");
            std::string key;
            if (!parseString(key)) return false;
            if (result.find(key)) return fail("duplicate object key");
            skipWhitespace();
            if (position_ >= source_.size() || source_[position_] != ':') return fail("expected colon");
            ++position_;
            Json value;
            if (!parseValue(value, depth + 1)) return false;
            result.keys.push_back(std::move(key));
            result.values.push_back(std::move(value));
            skipWhitespace();
            if (position_ >= source_.size()) return fail("unterminated object");
            if (source_[position_] == ',') { ++position_; continue; }
            if (source_[position_] == '}') { ++position_; return true; }
            return fail("expected comma or brace");
        }
    }
    bool parseArray(Json& result, int depth) {
        result = Json::makeArray();
        ++position_;
        skipWhitespace();
        if (position_ < source_.size() && source_[position_] == ']') { ++position_; return true; }
        while (true) {
            Json value;
            if (!parseValue(value, depth + 1)) return false;
            result.items.push_back(std::move(value));
            skipWhitespace();
            if (position_ >= source_.size()) return fail("unterminated array");
            if (source_[position_] == ',') { ++position_; continue; }
            if (source_[position_] == ']') { ++position_; return true; }
            return fail("expected comma or bracket");
        }
    }
    bool parseHex4(std::uint32_t& value) {
        if (position_ + 4 > source_.size()) return fail("bad unicode escape");
        value = 0;
        for (int i = 0; i < 4; ++i) {
            const char ch = source_[position_++];
            value <<= 4;
            if (ch >= '0' && ch <= '9') value |= static_cast<std::uint32_t>(ch - '0');
            else if (ch >= 'a' && ch <= 'f') value |= static_cast<std::uint32_t>(ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'F') value |= static_cast<std::uint32_t>(ch - 'A' + 10);
            else return fail("bad unicode escape");
        }
        return true;
    }
    bool parseString(std::string& result) {
        result.clear();
        if (position_ >= source_.size() || source_[position_] != '"') return fail("expected string");
        ++position_;
        while (true) {
            if (position_ >= source_.size()) return fail("unterminated string");
            const unsigned char ch = static_cast<unsigned char>(source_[position_++]);
            if (ch == '"') return true;
            if (ch == '\\') {
                if (position_ >= source_.size()) return fail("unterminated escape");
                const char escape = source_[position_++];
                switch (escape) {
                case '"': result.push_back('"'); break;
                case '\\': result.push_back('\\'); break;
                case '/': result.push_back('/'); break;
                case 'b': result.push_back('\b'); break;
                case 'f': result.push_back('\f'); break;
                case 'n': result.push_back('\n'); break;
                case 'r': result.push_back('\r'); break;
                case 't': result.push_back('\t'); break;
                case 'u': {
                    std::uint32_t code = 0;
                    if (!parseHex4(code)) return false;
                    if (code >= 0xd800 && code <= 0xdbff) {
                        if (position_ + 2 > source_.size() || source_[position_] != '\\' || source_[position_ + 1] != 'u')
                            return fail("unpaired surrogate");
                        position_ += 2;
                        std::uint32_t low = 0;
                        if (!parseHex4(low)) return false;
                        if (low < 0xdc00 || low > 0xdfff) return fail("bad surrogate pair");
                        code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
                    } else if (code >= 0xdc00 && code <= 0xdfff) return fail("unpaired surrogate");
                    appendUtf8(result, code);
                    break;
                }
                default: return fail("bad escape");
                }
            } else if (ch < 0x20) return fail("control character in string");
            else result.push_back(static_cast<char>(ch));
        }
    }
    bool parseNumber(Json& result) {
        const size_t start = position_;
        if (source_[position_] == '-') ++position_;
        if (position_ >= source_.size()) return fail("bad number");
        if (source_[position_] == '0') ++position_;
        else if (source_[position_] >= '1' && source_[position_] <= '9') { while (position_ < source_.size() && source_[position_] >= '0' && source_[position_] <= '9') ++position_; }
        else return fail("bad number");
        bool integral = true;
        if (position_ < source_.size() && source_[position_] == '.') {
            integral = false; ++position_;
            if (position_ >= source_.size() || source_[position_] < '0' || source_[position_] > '9') return fail("bad fraction");
            while (position_ < source_.size() && source_[position_] >= '0' && source_[position_] <= '9') ++position_;
        }
        if (position_ < source_.size() && (source_[position_] == 'e' || source_[position_] == 'E')) {
            integral = false; ++position_;
            if (position_ < source_.size() && (source_[position_] == '+' || source_[position_] == '-')) ++position_;
            if (position_ >= source_.size() || source_[position_] < '0' || source_[position_] > '9') return fail("bad exponent");
            while (position_ < source_.size() && source_[position_] >= '0' && source_[position_] <= '9') ++position_;
        }
        const std::string token = source_.substr(start, position_ - start);
        if (integral) {
            errno = 0;
            char* end = nullptr;
            const long long value = std::strtoll(token.c_str(), &end, 10);
            if (errno == 0 && end && *end == '\0') { result = Json::makeInt(value); return true; }
        }
        errno = 0;
        char* end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (!end || *end != '\0' || !std::isfinite(value)) return fail("bad number");
        result = Json::makeNumber(value);
        return true;
    }
};

inline bool parseJson(const std::string& source, Json& result, std::string& error) {
    Parser parser(source);
    return parser.parse(result, error);
}

} // namespace mcp
} // namespace scanner
