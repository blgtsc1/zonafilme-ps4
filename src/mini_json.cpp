#include "mini_json.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace zonafilme {

namespace {

const JsonValue kNullValue{};

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

void escapeJsonString(const std::string& s, std::string& out) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

class Parser {
public:
    explicit Parser(const std::string& src) : src_(src), pos_(0) {}

    bool parse(JsonValue& out, std::string& err) {
        skipWs();
        // Strip UTF-8 BOM if present
        if (src_.size() >= 3 &&
            static_cast<unsigned char>(src_[0]) == 0xEF &&
            static_cast<unsigned char>(src_[1]) == 0xBB &&
            static_cast<unsigned char>(src_[2]) == 0xBF) {
            pos_ = 3;
            skipWs();
        }
        if (!parseValue(out, err)) {
            return false;
        }
        skipWs();
        if (pos_ != src_.size()) {
            err = "Unexpected trailing characters in JSON";
            return false;
        }
        return true;
    }

private:
    const std::string& src_;
    size_t pos_;

    void skipWs() {
        while (pos_ < src_.size()) {
            unsigned char c = static_cast<unsigned char>(src_[pos_]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool parseValue(JsonValue& out, std::string& err) {
        skipWs();
        if (pos_ >= src_.size()) {
            err = "Unexpected end of JSON input";
            return false;
        }
        char c = src_[pos_];
        if (c == '{') return parseObject(out, err);
        if (c == '[') return parseArray(out, err);
        if (c == '"') {
            std::string s;
            if (!parseString(s, err)) return false;
            out = JsonValue(std::move(s));
            return true;
        }
        if (c == 't') return parseLiteral("true", JsonValue(true), out, err);
        if (c == 'f') return parseLiteral("false", JsonValue(false), out, err);
        if (c == 'n') return parseLiteral("null", JsonValue(nullptr), out, err);
        if (c == '-' || (c >= '0' && c <= '9')) return parseNumber(out, err);

        err = std::string("Unexpected token '") + c + "' in JSON";
        return false;
    }

    bool parseLiteral(const char* lit, JsonValue val, JsonValue& out, std::string& err) {
        size_t len = 0;
        while (lit[len] != '\0') ++len;
        if (pos_ + len > src_.size() || src_.compare(pos_, len, lit) != 0) {
            err = std::string("Invalid JSON literal, expected ") + lit;
            return false;
        }
        pos_ += len;
        out = std::move(val);
        return true;
    }

    bool parseHex4(uint32_t& code) {
        if (pos_ + 4 > src_.size()) return false;
        code = 0;
        for (int i = 0; i < 4; ++i) {
            char c = src_[pos_++];
            code <<= 4;
            if (c >= '0' && c <= '9') code |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') code |= static_cast<uint32_t>(10 + (c - 'a'));
            else if (c >= 'A' && c <= 'F') code |= static_cast<uint32_t>(10 + (c - 'A'));
            else return false;
        }
        return true;
    }

    bool parseString(std::string& out, std::string& err) {
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            err = "Expected '\"' to start JSON string";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) {
                    err = "Unterminated escape sequence in JSON string";
                    return false;
                }
                char esc = src_[pos_++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parseHex4(cp)) {
                            err = "Invalid \\uXXXX escape in JSON string";
                            return false;
                        }
                        // Handle UTF-16 surrogate pairs
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (pos_ + 2 <= src_.size() && src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                                pos_ += 2;
                                uint32_t low = 0;
                                if (parseHex4(low) && low >= 0xDC00 && low <= 0xDFFF) {
                                    cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                                }
                            }
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default:
                        out.push_back(esc);
                        break;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "Unterminated JSON string";
        return false;
    }

    bool parseNumber(JsonValue& out, std::string& err) {
        size_t start = pos_;
        if (src_[pos_] == '-') ++pos_;
        if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            err = "Invalid number in JSON";
            return false;
        }
        while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        std::string numStr = src_.substr(start, pos_ - start);
        char* endPtr = nullptr;
        double val = std::strtod(numStr.c_str(), &endPtr);
        if (!endPtr || endPtr == numStr.c_str()) {
            err = "Failed to parse JSON number";
            return false;
        }
        out = JsonValue(val);
        return true;
    }

    bool parseArray(JsonValue& out, std::string& err) {
        ++pos_; // skip '['
        out = JsonValue::makeArray();
        skipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            JsonValue elem;
            if (!parseValue(elem, err)) return false;
            out.push(std::move(elem));
            skipWs();
            if (pos_ >= src_.size()) {
                err = "Unterminated JSON array";
                return false;
            }
            if (src_[pos_] == ']') {
                ++pos_;
                return true;
            }
            if (src_[pos_] != ',') {
                err = "Expected ',' or ']' in JSON array";
                return false;
            }
            ++pos_;
        }
        err = "Unterminated JSON array";
        return false;
    }

    bool parseObject(JsonValue& out, std::string& err) {
        ++pos_; // skip '{'
        out = JsonValue::makeObject();
        skipWs();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < src_.size()) {
            skipWs();
            std::string key;
            if (!parseString(key, err)) return false;
            skipWs();
            if (pos_ >= src_.size() || src_[pos_] != ':') {
                err = "Expected ':' after JSON object key";
                return false;
            }
            ++pos_;
            JsonValue val;
            if (!parseValue(val, err)) return false;
            out.set(key, std::move(val));
            skipWs();
            if (pos_ >= src_.size()) {
                err = "Unterminated JSON object";
                return false;
            }
            if (src_[pos_] == '}') {
                ++pos_;
                return true;
            }
            if (src_[pos_] != ',') {
                err = "Expected ',' or '}' in JSON object";
                return false;
            }
            ++pos_;
        }
        err = "Unterminated JSON object";
        return false;
    }
};

} // namespace

JsonValue JsonValue::makeArray() {
    JsonValue v;
    v.type_ = Type::Array;
    return v;
}

JsonValue JsonValue::makeObject() {
    JsonValue v;
    v.type_ = Type::Object;
    return v;
}

bool JsonValue::asBool(bool fallback) const {
    if (type_ == Type::Bool) return boolVal_;
    if (type_ == Type::Number) return numVal_ != 0.0;
    if (type_ == Type::String) {
        if (strVal_ == "true" || strVal_ == "1") return true;
        if (strVal_ == "false" || strVal_ == "0") return false;
    }
    return fallback;
}

int JsonValue::asInt(int fallback) const {
    if (type_ == Type::Number) return static_cast<int>(std::llround(numVal_));
    if (type_ == Type::String && !strVal_.empty()) {
        char* end = nullptr;
        long v = std::strtol(strVal_.c_str(), &end, 10);
        if (end != strVal_.c_str()) return static_cast<int>(v);
    }
    return fallback;
}

int64_t JsonValue::asInt64(int64_t fallback) const {
    if (type_ == Type::Number) return static_cast<int64_t>(std::llround(numVal_));
    if (type_ == Type::String && !strVal_.empty()) {
        char* end = nullptr;
        long long v = std::strtoll(strVal_.c_str(), &end, 10);
        if (end != strVal_.c_str()) return static_cast<int64_t>(v);
    }
    return fallback;
}

double JsonValue::asDouble(double fallback) const {
    if (type_ == Type::Number) return numVal_;
    if (type_ == Type::String && !strVal_.empty()) {
        char* end = nullptr;
        double v = std::strtod(strVal_.c_str(), &end);
        if (end != strVal_.c_str()) return v;
    }
    return fallback;
}

std::string JsonValue::asString(const std::string& fallback) const {
    if (type_ == Type::String) return strVal_;
    if (type_ == Type::Number) {
        char buf[64];
        if (std::floor(numVal_) == numVal_ && std::fabs(numVal_) < 1e15) {
            std::snprintf(buf, sizeof(buf), "%.0f", numVal_);
        } else {
            std::snprintf(buf, sizeof(buf), "%.6g", numVal_);
        }
        return std::string(buf);
    }
    if (type_ == Type::Bool) return boolVal_ ? "true" : "false";
    return fallback;
}

void JsonValue::push(JsonValue v) {
    if (type_ != Type::Array) {
        type_ = Type::Array;
        arrVal_.clear();
    }
    arrVal_.push_back(std::move(v));
}

void JsonValue::set(const std::string& key, JsonValue v) {
    if (type_ != Type::Object) {
        type_ = Type::Object;
        objVal_.clear();
    }
    objVal_[key] = std::move(v);
}

bool JsonValue::has(const std::string& key) const {
    if (type_ != Type::Object) return false;
    return objVal_.find(key) != objVal_.end();
}

const JsonValue& JsonValue::get(const std::string& key) const {
    if (type_ != Type::Object) return kNullValue;
    auto it = objVal_.find(key);
    return it != objVal_.end() ? it->second : kNullValue;
}

size_t JsonValue::size() const {
    if (type_ == Type::Array) return arrVal_.size();
    if (type_ == Type::Object) return objVal_.size();
    return 0;
}

const JsonValue& JsonValue::at(size_t index) const {
    if (type_ != Type::Array || index >= arrVal_.size()) return kNullValue;
    return arrVal_[index];
}

std::string JsonValue::stringify(bool pretty) const {
    std::string out;
    out.reserve(256);
    stringifyImpl(out, pretty, 0);
    return out;
}

void JsonValue::stringifyImpl(std::string& out, bool pretty, int indent) const {
    auto addIndent = [&](int lvl) {
        if (!pretty) return;
        out.append(static_cast<size_t>(lvl * 2), ' ');
    };

    switch (type_) {
        case Type::Null:
            out += "null";
            break;
        case Type::Bool:
            out += boolVal_ ? "true" : "false";
            break;
        case Type::Number: {
            char buf[64];
            if (std::isnan(numVal_) || std::isinf(numVal_)) {
                out += "0";
            } else if (std::floor(numVal_) == numVal_ && std::fabs(numVal_) < 1e15) {
                std::snprintf(buf, sizeof(buf), "%.0f", numVal_);
                out += buf;
            } else {
                std::snprintf(buf, sizeof(buf), "%.6g", numVal_);
                out += buf;
            }
            break;
        }
        case Type::String:
            escapeJsonString(strVal_, out);
            break;
        case Type::Array: {
            out.push_back('[');
            if (!arrVal_.empty()) {
                if (pretty) out.push_back('\n');
                for (size_t i = 0; i < arrVal_.size(); ++i) {
                    if (pretty) addIndent(indent + 1);
                    arrVal_[i].stringifyImpl(out, pretty, indent + 1);
                    if (i + 1 < arrVal_.size()) out.push_back(',');
                    if (pretty) out.push_back('\n');
                }
                if (pretty) addIndent(indent);
            }
            out.push_back(']');
            break;
        }
        case Type::Object: {
            out.push_back('{');
            if (!objVal_.empty()) {
                if (pretty) out.push_back('\n');
                size_t idx = 0;
                for (const auto& kv : objVal_) {
                    if (pretty) addIndent(indent + 1);
                    escapeJsonString(kv.first, out);
                    out += pretty ? ": " : ":";
                    kv.second.stringifyImpl(out, pretty, indent + 1);
                    if (++idx < objVal_.size()) out.push_back(',');
                    if (pretty) out.push_back('\n');
                }
                if (pretty) addIndent(indent);
            }
            out.push_back('}');
            break;
        }
    }
}

bool parseJson(const std::string& input, JsonValue& out, std::string* errorOut) {
    Parser parser(input);
    std::string err;
    if (!parser.parse(out, err)) {
        if (errorOut) *errorOut = err;
        return false;
    }
    return true;
}

} // namespace zonafilme
