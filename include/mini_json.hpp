#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace zonafilme {

class JsonValue {
public:
    enum class Type {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object
    };

    JsonValue() : type_(Type::Null) {}
    explicit JsonValue(std::nullptr_t) : type_(Type::Null) {}
    explicit JsonValue(bool b) : type_(Type::Bool), boolVal_(b) {}
    explicit JsonValue(int v) : type_(Type::Number), numVal_(static_cast<double>(v)) {}
    explicit JsonValue(int64_t v) : type_(Type::Number), numVal_(static_cast<double>(v)) {}
    explicit JsonValue(double v) : type_(Type::Number), numVal_(v) {}
    explicit JsonValue(const char* s) : type_(Type::String), strVal_(s ? s : "") {}
    explicit JsonValue(std::string s) : type_(Type::String), strVal_(std::move(s)) {}

    static JsonValue makeArray();
    static JsonValue makeObject();

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool fallback = false) const;
    int asInt(int fallback = 0) const;
    int64_t asInt64(int64_t fallback = 0) const;
    double asDouble(double fallback = 0.0) const;
    std::string asString(const std::string& fallback = "") const;

    const std::vector<JsonValue>& asArray() const { return arrVal_; }
    std::vector<JsonValue>& asArrayMut() { return arrVal_; }
    const std::map<std::string, JsonValue>& asObject() const { return objVal_; }
    std::map<std::string, JsonValue>& asObjectMut() { return objVal_; }

    void push(JsonValue v);
    void set(const std::string& key, JsonValue v);

    bool has(const std::string& key) const;
    const JsonValue& get(const std::string& key) const;
    size_t size() const;
    const JsonValue& at(size_t index) const;

    std::string stringify(bool pretty = false) const;

private:
    void stringifyImpl(std::string& out, bool pretty, int indent) const;

    Type type_ = Type::Null;
    bool boolVal_ = false;
    double numVal_ = 0.0;
    std::string strVal_;
    std::vector<JsonValue> arrVal_;
    std::map<std::string, JsonValue> objVal_;
};

bool parseJson(const std::string& input, JsonValue& out, std::string* errorOut = nullptr);

} // namespace zonafilme
