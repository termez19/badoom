#include "core/json.h"

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#if defined(__APPLE__)
#include <xlocale.h>
#else
#include <locale.h>
#endif

namespace bd::json {

namespace {
const std::string kEmptyString;
const Value::Array kEmptyArray;
const Value::Object kEmptyObject;
const Value kNull;

// ---- Numbers without floating-point <charconv>.
// std::from_chars/std::to_chars for double need macOS 26.0/13.3 at run time, the deployment target is 12.0.
// strtod_l/snprintf_l with the "C" locale give the same correctly rounded results and ignore the host's
// locale (a plugin host may set a comma decimal point).

locale_t cLocale() {
    static const locale_t loc = newlocale(LC_ALL_MASK, "C", static_cast<locale_t>(nullptr));
    return loc;
}

enum class NumParse { Ok, Invalid, OutOfRange };

// token must already match the JSON number grammar.
NumParse parseDouble(std::string_view token, double& out) {
    const std::string tmp(token);  // strtod needs a terminated string
    char* end = nullptr;
    errno = 0;
    const double d = strtod_l(tmp.c_str(), &end, cLocale());
    if (end != tmp.c_str() + tmp.size()) return NumParse::Invalid;
    // Overflow, or a non-zero literal that underflowed to zero. Subnormals (ERANGE, d != 0) are kept.
    if (std::isinf(d) || (errno == ERANGE && d == 0.0)) return NumParse::OutOfRange;
    out = d;
    return NumParse::Ok;
}

// Decimal d1.d2d3... * 10^exp, digits without sign.
struct Decimal {
    std::string digits;
    int exp = 0;
};

bool roundTrips(bool neg, const Decimal& x, double d) {
    std::string s = neg ? "-" : "";
    s += x.digits[0];
    if (x.digits.size() > 1) {
        s += '.';
        s.append(x.digits, 1, std::string::npos);
    }
    s += 'e';
    s += std::to_string(x.exp);
    return strtod_l(s.c_str(), nullptr, cLocale()) == d;
}

// One unit up or down in the last digit. False if the result is not a valid candidate.
bool stepLastDigit(Decimal& x, int dir) {
    std::string& g = x.digits;
    int i = static_cast<int>(g.size()) - 1;
    if (dir > 0) {
        while (i >= 0 && g[i] == '9') g[i--] = '0';
        if (i < 0) {
            g.insert(g.begin(), '1');
            g.pop_back();
            ++x.exp;
        } else {
            ++g[i];
        }
    } else {
        while (i >= 0 && g[i] == '0') g[i--] = '9';
        if (i < 0) return false;
        --g[i];
        if (g[0] == '0') {
            if (g.size() == 1) return false;
            g.erase(g.begin());
            --x.exp;
        }
    }
    return true;
}

// Same text as std::to_chars(double) without precision: the fewest significant digits that read back to d
// (the nearest such decimal), then fixed or scientific notation, whichever is shorter, fixed on a tie.
// Scientific has a sign and at least two exponent digits: 1e-07, 1.5e+300.
std::string shortestDouble(double d) {
    const bool neg = std::signbit(d);
    Decimal best;
    char buf[48];
    for (int prec = 1; prec <= 17; ++prec) {
        snprintf_l(buf, sizeof buf, cLocale(), "%.*e", prec - 1, std::fabs(d));
        Decimal x;
        const char* p = buf;
        for (; *p != 'e'; ++p)
            if (*p != '.') x.digits += *p;
        x.exp = std::atoi(p + 1);
        if (roundTrips(neg, x, d)) {
            best = x;
            break;
        }
        // Next to a power of two the gap below d is half the gap above, so the nearest decimal with
        // prec digits can miss while its neighbour still reads back to d.
        Decimal up = x, down = x;
        if (stepLastDigit(up, +1) && roundTrips(neg, up, d)) {
            best = up;
            break;
        }
        if (stepLastDigit(down, -1) && roundTrips(neg, down, d)) {
            best = down;
            break;
        }
    }
    if (best.digits.empty()) {  // 17 digits always round-trip, kept as a guard
        snprintf_l(buf, sizeof buf, cLocale(), "%.16e", std::fabs(d));
        const char* p = buf;
        for (; *p != 'e'; ++p)
            if (*p != '.') best.digits += *p;
        best.exp = std::atoi(p + 1);
    }
    while (best.digits.size() > 1 && best.digits.back() == '0') best.digits.pop_back();

    const std::string& g = best.digits;
    const int n = static_cast<int>(g.size());
    const int e = best.exp;
    std::string sign = neg ? "-" : "";

    std::string sci = sign;
    sci += g[0];
    if (n > 1) {
        sci += '.';
        sci.append(g, 1, std::string::npos);
    }
    sci += 'e';
    sci += e < 0 ? '-' : '+';
    const int ae = e < 0 ? -e : e;
    if (ae < 10) sci += '0';
    sci += std::to_string(ae);

    std::string fixed = sign;
    if (e >= 0) {
        if (n <= e + 1) {
            // Only integers past 2^53 land here. Like std::to_chars, write their exact digits (as long as
            // the shortest digits padded with zeros), but only when fixed wins: buf holds up to 47 digits.
            if (sign.size() + static_cast<std::size_t>(e + 1) > sci.size()) return sci;
            snprintf_l(buf, sizeof buf, cLocale(), "%.0f", std::fabs(d));
            fixed += buf;
        } else {
            fixed.append(g, 0, static_cast<std::size_t>(e + 1));
            fixed += '.';
            fixed.append(g, static_cast<std::size_t>(e + 1), std::string::npos);
        }
    } else {
        fixed += "0.";
        fixed.append(static_cast<std::size_t>(-e - 1), '0');
        fixed += g;
    }
    return fixed.size() <= sci.size() ? fixed : sci;
}

}  // namespace

const std::string& Value::asStr() const { return type_ == Type::String ? str_ : kEmptyString; }
const Value::Array& Value::items() const { return type_ == Type::Array ? arr_ : kEmptyArray; }
const Value::Object& Value::members() const { return type_ == Type::Object ? obj_ : kEmptyObject; }

const Value* Value::find(std::string_view key) const {
    if (type_ != Type::Object) return nullptr;
    for (const auto& m : obj_)
        if (m.first == key) return &m.second;
    return nullptr;
}

double Value::num(std::string_view key, double def) const {
    const Value* v = find(key);
    return v ? v->asNum(def) : def;
}

bool Value::boolean(std::string_view key, bool def) const {
    const Value* v = find(key);
    return v ? v->asBool(def) : def;
}

const std::string& Value::str(std::string_view key) const {
    const Value* v = find(key);
    return v ? v->asStr() : kEmptyString;
}

std::string Value::str(std::string_view key, std::string_view def) const {
    const Value* v = find(key);
    return (v && v->isString()) ? v->str_ : std::string(def);
}

const Value::Array& Value::arr(std::string_view key) const {
    const Value* v = find(key);
    return v ? v->items() : kEmptyArray;
}

const Value& Value::obj(std::string_view key) const {
    const Value* v = find(key);
    return (v && v->isObject()) ? *v : kNull;
}

Value& Value::set(std::string key, Value v) {
    if (type_ != Type::Object) {
        *this = object();
    }
    for (auto& m : obj_) {
        if (m.first == key) {
            m.second = std::move(v);
            return *this;
        }
    }
    obj_.emplace_back(std::move(key), std::move(v));
    return *this;
}

Value& Value::push(Value v) {
    if (type_ != Type::Array) {
        *this = array();
    }
    arr_.push_back(std::move(v));
    return *this;
}

std::size_t Value::size() const {
    if (type_ == Type::Array) return arr_.size();
    if (type_ == Type::Object) return obj_.size();
    return 0;
}

// ---------------------------------------------------------------- parse

namespace {

class Parser {
public:
    explicit Parser(std::string_view t) : s_(t) {}

    bool run(Value& out, std::string& error) {
        skipWs();
        if (!value(out, 0)) {
            error = err_;
            return false;
        }
        skipWs();
        if (pos_ != s_.size()) {
            fail("unexpected data after the value");
            error = err_;
            return false;
        }
        error.clear();
        return true;
    }

private:
    std::string_view s_;
    std::size_t pos_ = 0;
    std::string err_;

    bool fail(const char* msg) {
        if (err_.empty()) err_ = std::string(msg) + " at offset " + std::to_string(pos_);
        return false;
    }

    void skipWs() {
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++pos_;
            else break;
        }
    }

    bool literal(std::string_view word) {
        if (s_.substr(pos_, word.size()) == word) {
            pos_ += word.size();
            return true;
        }
        return fail("invalid literal");
    }

    bool value(Value& out, int depth) {
        if (pos_ >= s_.size()) return fail("unexpected end of input");
        char c = s_[pos_];
        switch (c) {
            case '{': return object(out, depth + 1);
            case '[': return array(out, depth + 1);
            case '"': {
                std::string str;
                if (!string(str)) return false;
                out = Value(std::move(str));
                return true;
            }
            case 't':
                if (!literal("true")) return false;
                out = Value(true);
                return true;
            case 'f':
                if (!literal("false")) return false;
                out = Value(false);
                return true;
            case 'n':
                if (!literal("null")) return false;
                out = Value();
                return true;
            default:
                if (c == '-' || (c >= '0' && c <= '9')) return number(out);
                return fail("unexpected character");
        }
    }

    bool number(Value& out) {
        std::size_t start = pos_;
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size()) return fail("invalid number");
        if (s_[pos_] == '0') {
            ++pos_;
        } else if (s_[pos_] >= '1' && s_[pos_] <= '9') {
            while (pos_ < s_.size() && isDigit(s_[pos_])) ++pos_;
        } else {
            return fail("invalid number");
        }
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (pos_ >= s_.size() || !isDigit(s_[pos_])) return fail("invalid number");
            while (pos_ < s_.size() && isDigit(s_[pos_])) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || !isDigit(s_[pos_])) return fail("invalid number");
            while (pos_ < s_.size() && isDigit(s_[pos_])) ++pos_;
        }
        double d = 0.0;
        switch (parseDouble(s_.substr(start, pos_ - start), d)) {
            case NumParse::Ok:
                out = Value(d);
                return true;
            case NumParse::OutOfRange:
                pos_ = start;
                return fail("number out of range");
            case NumParse::Invalid:
                break;
        }
        pos_ = start;
        return fail("invalid number");
    }

    static bool isDigit(char c) { return c >= '0' && c <= '9'; }

    bool hex4(unsigned& cp) {
        if (pos_ + 4 > s_.size()) return fail("bad \\u escape");
        cp = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_ + static_cast<std::size_t>(i)];
            unsigned d;
            if (c >= '0' && c <= '9') d = static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = static_cast<unsigned>(c - 'A' + 10);
            else return fail("bad \\u escape");
            cp = cp * 16 + d;
        }
        pos_ += 4;
        return true;
    }

    static void appendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    bool string(std::string& out) {
        ++pos_;  // opening quote
        for (;;) {
            if (pos_ >= s_.size()) return fail("unterminated string");
            unsigned char c = static_cast<unsigned char>(s_[pos_]);
            if (c == '"') {
                ++pos_;
                return true;
            }
            if (c < 0x20) return fail("control character in string");
            if (c != '\\') {
                out += static_cast<char>(c);
                ++pos_;
                continue;
            }
            ++pos_;
            if (pos_ >= s_.size()) return fail("unterminated string");
            char e = s_[pos_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned cp;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (pos_ + 2 > s_.size() || s_[pos_] != '\\' || s_[pos_ + 1] != 'u')
                            return fail("lone high surrogate");
                        pos_ += 2;
                        unsigned lo;
                        if (!hex4(lo)) return false;
                        if (lo < 0xDC00 || lo > 0xDFFF) return fail("bad low surrogate");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return fail("lone low surrogate");
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default:
                    --pos_;
                    return fail("bad escape");
            }
        }
    }

    bool array(Value& out, int depth) {
        if (depth > kMaxDepth) return fail("nesting too deep");
        ++pos_;  // [
        out = Value::array();
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        for (;;) {
            skipWs();
            Value item;
            if (!value(item, depth)) return false;
            out.push(std::move(item));
            skipWs();
            if (pos_ >= s_.size()) return fail("unterminated array");
            if (s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            return fail("expected ',' or ']'");
        }
    }

    bool object(Value& out, int depth) {
        if (depth > kMaxDepth) return fail("nesting too deep");
        ++pos_;  // {
        out = Value::object();
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        for (;;) {
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != '"') return fail("expected a string key");
            std::string key;
            if (!string(key)) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return fail("expected ':'");
            ++pos_;
            skipWs();
            Value item;
            if (!value(item, depth)) return false;
            out.set(std::move(key), std::move(item));  // a duplicate key: the last one wins
            skipWs();
            if (pos_ >= s_.size()) return fail("unterminated object");
            if (s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            return fail("expected ',' or '}'");
        }
    }
};

}  // namespace

Value parse(std::string_view text, std::string& error) {
    Value out;
    Parser p(text);
    if (!p.run(out, error)) return Value();
    return out;
}

// ---------------------------------------------------------------- write

namespace {

bool writeNumber(double d, std::string& out) {
    if (!std::isfinite(d)) return false;
    constexpr double kTwo53 = 9007199254740992.0;
    if (d == std::floor(d) && std::fabs(d) <= kTwo53) {
        char buf[32];
        auto r = std::to_chars(buf, buf + sizeof buf, static_cast<std::int64_t>(d));  // -0 becomes 0
        out.append(buf, r.ptr);
    } else {
        out += shortestDouble(d);
    }
    return true;
}

void writeString(const std::string& s, std::string& out) {
    static const char* hex = "0123456789abcdef";
    out += '"';
    for (char ch : s) {
        unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out += hex[c >> 4];
                    out += hex[c & 15];
                } else {
                    out += ch;
                }
        }
    }
    out += '"';
}

bool writeValue(const Value& v, std::string& out) {
    switch (v.type()) {
        case Value::Type::Null: out += "null"; return true;
        case Value::Type::Bool: out += v.asBool() ? "true" : "false"; return true;
        case Value::Type::Number: return writeNumber(v.asNum(), out);
        case Value::Type::String: writeString(v.asStr(), out); return true;
        case Value::Type::Array: {
            out += '[';
            bool first = true;
            for (const auto& item : v.items()) {
                if (!first) out += ',';
                first = false;
                if (!writeValue(item, out)) return false;
            }
            out += ']';
            return true;
        }
        case Value::Type::Object: {
            out += '{';
            bool first = true;
            for (const auto& m : v.members()) {
                if (!first) out += ',';
                first = false;
                writeString(m.first, out);
                out += ':';
                if (!writeValue(m.second, out)) return false;
            }
            out += '}';
            return true;
        }
    }
    return false;
}

}  // namespace

bool tryWrite(const Value& v, std::string& out) {
    std::string tmp;
    if (!writeValue(v, tmp)) return false;
    out = std::move(tmp);
    return true;
}

std::string write(const Value& v) {
    std::string out;
    if (!tryWrite(v, out)) throw std::domain_error("json::write: NaN or infinity is not representable");
    return out;
}

}  // namespace bd::json
