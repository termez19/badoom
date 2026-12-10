// Minimal strict JSON layer (std only). Used by params, plugin state, CLI and the golden manifest.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bd::json {

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Array = std::vector<Value>;
    using Member = std::pair<std::string, Value>;
    using Object = std::vector<Member>;  // insertion order is kept

    Value() = default;
    Value(bool b) : type_(Type::Bool), num_(b ? 1.0 : 0.0) {}
    Value(double d) : type_(Type::Number), num_(d) {}
    Value(int i) : type_(Type::Number), num_(static_cast<double>(i)) {}
    Value(const char* s) : type_(Type::String), str_(s) {}
    Value(std::string s) : type_(Type::String), str_(std::move(s)) {}

    static Value array() { Value v; v.type_ = Type::Array; return v; }
    static Value object() { Value v; v.type_ = Type::Object; return v; }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    // Direct access with a default when the type does not match.
    bool asBool(bool def = false) const { return type_ == Type::Bool ? num_ != 0.0 : def; }
    double asNum(double def = 0.0) const { return type_ == Type::Number ? num_ : def; }
    const std::string& asStr() const;                  // empty string when not a string
    const Array& items() const;                        // empty when not an array
    const Object& members() const;                     // empty when not an object

    // Object accessors (a missing key or a wrong type gives the default / empty / null value).
    bool has(std::string_view key) const { return find(key) != nullptr; }
    const Value* find(std::string_view key) const;     // nullptr when not an object or no such key
    double num(std::string_view key, double def = 0.0) const;
    bool boolean(std::string_view key, bool def = false) const;
    const std::string& str(std::string_view key) const;                 // empty string by default
    std::string str(std::string_view key, std::string_view def) const;
    const Array& arr(std::string_view key) const;      // empty array by default
    const Value& obj(std::string_view key) const;      // null Value by default

    // Builders. set() replaces the value of an existing key (keeps its position), else appends.
    Value& set(std::string key, Value v);
    Value& push(Value v);
    std::size_t size() const;                          // array/object element count, else 0

private:
    Type type_ = Type::Null;
    double num_ = 0.0;
    std::string str_;
    Array arr_;
    Object obj_;
};

inline constexpr int kMaxDepth = 64;

// Strict RFC 8259 parse: no trailing commas, no NaN/Infinity, no comments, \u escapes with surrogate
// pairs, nesting depth <= kMaxDepth. On success error is cleared; on failure returns null and sets
// error to a message with the byte offset.
Value parse(std::string_view text, std::string& error);

// Canonical text: no spaces, insertion order, shortest round-trip numbers (same text as std::to_chars), integral values
// within 2^53 without ".0" or exponent, -0 written as 0. Returns false (out unchanged) on NaN/infinity.
bool tryWrite(const Value& v, std::string& out);
// Same, but throws std::domain_error on NaN/infinity.
std::string write(const Value& v);

}  // namespace bd::json
