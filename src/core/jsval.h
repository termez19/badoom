// Helpers with the JS semantics that the params normalizers share (kick.js:161, dirt.js:25, kick.js:33 parseNote).
// Std only; the raw input is a bd::json::Value.
#pragma once

#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "core/json.h"
#include "core/jsmath.h"

namespace bd::jsval {

// (v < lo ? lo : v > hi ? hi : v)  kick.js:30, dirt.js:23
inline double clamp(double v, double lo, double hi) noexcept { return v < lo ? lo : v > hi ? hi : v; }

// num(v, d) = typeof v === 'number' && isFinite(v) ? v : d   kick.js:161, dirt.js:25. v may be nullptr (missing key).
inline double num(const json::Value* v, double d) noexcept {
    return v != nullptr && v->isNumber() && std::isfinite(v->asNum()) ? v->asNum() : d;
}

// num(v, d) for a plain double (master.js:22): a finite number or the default.
inline double num(double v, double d) noexcept { return std::isfinite(v) ? v : d; }

// v === true
inline bool isTrue(const json::Value* v) noexcept { return v != nullptr && v->isBool() && v->asBool(); }
// v !== false (a missing key counts as the default, which the callers pass: true)
inline bool notFalse(const json::Value* v) noexcept { return !(v != nullptr && v->isBool() && !v->asBool()); }

// !!v for a present value; a missing key gives `def`.
inline bool truthy(const json::Value* v, bool def) noexcept {
    if (v == nullptr) return def;
    switch (v->type()) {
        case json::Value::Type::Null: return false;
        case json::Value::Type::Bool: return v->asBool();
        case json::Value::Type::Number: return v->asNum() != 0.0 && !std::isnan(v->asNum());
        case json::Value::Type::String: return !v->asStr().empty();
        default: return true;
    }
}

// String value of a key when it is a string, else nullptr.
inline const std::string* strOf(const json::Value* v) noexcept { return v != nullptr && v->isString() ? &v->asStr() : nullptr; }

// The member `key` of a raw object. A missing or non-object parent gives nullptr (Value::find already does that).
inline const json::Value* child(const json::Value* parent, std::string_view key) noexcept {
    return parent != nullptr ? parent->find(key) : nullptr;
}
inline const json::Value* child(const json::Value& parent, std::string_view key) noexcept { return parent.find(key); }

// An object section of the raw input (a non-object counts as missing).
inline const json::Value* section(const json::Value* parent, std::string_view key) noexcept {
    const json::Value* v = child(parent, key);
    return v != nullptr && v->isObject() ? v : nullptr;
}
inline const json::Value* section(const json::Value& parent, std::string_view key) noexcept { return section(&parent, key); }

// A string value that names one of `names` gives that index as E; anything else (missing, wrong type, unknown) gives `def`.
template <class E, std::size_t N>
E pick(const json::Value* v, const char* const (&names)[N], E def) {
    const std::string* s = strOf(v);
    if (s == nullptr) return def;
    for (std::size_t i = 0; i < N; ++i)
        if (*s == names[i]) return static_cast<E>(i);
    return def;
}

// parseNote (kick.js:33-41): a number stays, 'C1' / 'c#2' / 'Eb-1' becomes a MIDI number (C-1 = 0), else nothing.
inline std::optional<double> parseNote(const json::Value* v) {
    if (v == nullptr) return std::nullopt;
    if (v->isNumber()) return v->asNum();
    if (!v->isString()) return std::nullopt;
    std::string_view s = v->asStr();
    auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; };
    while (!s.empty() && ws(s.front())) s.remove_prefix(1);
    while (!s.empty() && ws(s.back())) s.remove_suffix(1);
    std::size_t i = 0;
    if (i >= s.size()) return std::nullopt;
    const char l = s[i++];
    int n;
    switch (l) {
        case 'C': case 'c': n = 0; break;
        case 'D': case 'd': n = 2; break;
        case 'E': case 'e': n = 4; break;
        case 'F': case 'f': n = 5; break;
        case 'G': case 'g': n = 7; break;
        case 'A': case 'a': n = 9; break;
        case 'B': case 'b': n = 11; break;
        default: return std::nullopt;
    }
    if (i < s.size() && (s[i] == '#' || s[i] == 'b')) {
        n += s[i] == '#' ? 1 : -1;
        ++i;
    }
    bool neg = false;
    if (i < s.size() && s[i] == '-') {
        neg = true;
        ++i;
    }
    if (i + 1 != s.size() || s[i] < '0' || s[i] > '9') return std::nullopt;
    const int oct = (neg ? -1 : 1) * (s[i] - '0');
    return static_cast<double>(n + (oct + 1) * 12);
}

}  // namespace bd::jsval
