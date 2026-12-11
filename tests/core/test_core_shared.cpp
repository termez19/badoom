// core_shared_: the shared helpers of step 6 (dsp::evalRaw, readDots / finishDots, dotsJson, jsval::child / section / pick, envLevel)
// against the bodies they replaced. The old bodies are copied below as they were; every comparison is bit for bit (memcmp).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "core/dsp/curves.h"
#include "core/env_fit.h"
#include "core/jsmath.h"
#include "core/jsval.h"
#include "core/json.h"
#include "core/kick_params.h"
#include "core/sound_spec.h"

namespace {

using bd::Dot;
using bd::jsval::clamp;
using bd::jsval::num;

bool same(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

bool sameDots(const std::vector<Dot>& a, const std::vector<Dot>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (!same(a[i].t, b[i].t) || !same(a[i].v, b[i].v) || !same(a[i].c, b[i].c)) return false;
    return true;
}

// ---- old bodies -------------------------------------------------------------------------------------------------------------

// sound_spec.cpp:46-50 (before)
double oldCurveY(double x, double c) {
    const double k = c * 10;
    if (k > -1e-4 && k < 1e-4) return x;
    return (bd::jsm::exp(k * x) - 1) / (bd::jsm::exp(k) - 1);
}

// sound_spec.cpp:53-65 (before); sound.cpp:118-128 was the same with dsp::curveY
double oldEvalRaw(const std::vector<Dot>& pts, bool logDomain, double t) {
    const std::size_t n = pts.size();
    if (t <= pts[0].t) return pts[0].v;
    if (t >= pts[n - 1].t) return pts[n - 1].v;
    std::size_t s = 0;
    while (s < n - 2 && t >= pts[s + 1].t) ++s;
    const Dot& a = pts[s];
    const Dot& b = pts[s + 1];
    const double d = b.t - a.t;
    const double x = d > 0 ? (t - a.t) / d : 1;
    const double y = oldCurveY(x, a.c);
    return logDomain ? bd::jsm::exp(bd::jsm::log(a.v) + (bd::jsm::log(b.v) - bd::jsm::log(a.v)) * y) : a.v + (b.v - a.v) * y;
}

// env_fit.cpp:28-39 (before)
double oldEnvLevel(const std::vector<Dot>& amp, double t) {
    const std::size_t n = amp.size();
    if (n == 0) return 0;
    if (t <= amp[0].t) return amp[0].v;
    if (t >= amp[n - 1].t) return amp[n - 1].v;
    std::size_t s = 0;
    while (s < n - 2 && t >= amp[s + 1].t) s++;
    const Dot& a = amp[s];
    const Dot& b = amp[s + 1];
    const double d = b.t - a.t, x = d > 0 ? (t - a.t) / d : 1, y = bd::dsp::curveY(x, a.c);
    return a.v + (b.v - a.v) * y;
}

// voice/played_render.cpp:44-50 (before): the interpolating branch of sustainLevelOf
double oldPlayedInterp(const std::vector<Dot>& a, double thMs) {
    const std::size_t n = a.size();
    if (thMs <= a[0].t) return a[0].v;
    if (thMs >= a[n - 1].t) return a[n - 1].v;
    std::size_t s = 0;
    while (s < n - 2 && thMs >= a[s + 1].t) s++;
    const double d = a[s + 1].t - a[s].t, x = d > 0 ? (thMs - a[s].t) / d : 1.0;
    return a[s].v + (a[s + 1].v - a[s].v) * bd::dsp::curveY(x, a[s].c);
}

// sound_spec.cpp:34 and kick_params.cpp:16 (before)
const bd::json::Value* oldChildRef(const bd::json::Value& parent, std::string_view key) { return parent.find(key); }
const bd::json::Value* oldChildPtr(const bd::json::Value* parent, std::string_view key) {
    return parent != nullptr && parent->isObject() ? parent->find(key) : nullptr;
}
const bd::json::Value* oldSection(const bd::json::Value* parent, std::string_view key) {
    const bd::json::Value* v = oldChildPtr(parent, key);
    return v != nullptr && v->isObject() ? v : nullptr;
}

constexpr const char* kNames[] = {"off", "legato", "always"};
enum class E { off, legato, always };

// sound_spec.cpp:36-43 pickName and kick_params.cpp:52-58 pick (before; same body)
template <class T, std::size_t N>
T oldPick(const bd::json::Value* v, const char* const (&names)[N], T def) {
    const std::string* s = bd::jsval::strOf(v);
    if (s == nullptr) return def;
    for (std::size_t i = 0; i < N; ++i)
        if (*s == names[i]) return static_cast<T>(i);
    return def;
}

constexpr double kTMax = 3000;

// sound_spec.cpp:70-94 cleanDots (before)
std::vector<Dot> oldCleanDots(const bd::json::Value* pts, double lo, double hi, std::string_view key, const std::vector<Dot>& def,
                              int* holdOut = nullptr) {
    if (holdOut != nullptr) *holdOut = -1;
    if (pts == nullptr || !pts->isArray() || pts->items().size() < 2) return def;
    std::vector<std::pair<Dot, bool>> tmp;
    for (const bd::json::Value& p : pts->items()) {
        Dot d;
        d.t = clamp(num(oldChildRef(p, "t"), 0), 0, kTMax);
        d.v = clamp(num(oldChildRef(p, key), lo), lo, hi);
        d.c = clamp(num(oldChildRef(p, "c"), 0), -1, 1);
        const bd::json::Value* h = holdOut != nullptr ? oldChildRef(p, "hold") : nullptr;
        tmp.emplace_back(d, bd::jsval::isTrue(h));
    }
    std::stable_sort(tmp.begin(), tmp.end(), [](const auto& a, const auto& b) { return a.first.t < b.first.t; });
    if (tmp.size() > 8) tmp.resize(8);
    tmp[0].first.t = 0;
    std::vector<Dot> out;
    for (const auto& q : tmp) out.push_back(q.first);
    if (holdOut != nullptr)
        for (std::size_t i = 1; i < tmp.size(); ++i)
            if (tmp[i].second) {
                *holdOut = static_cast<int>(i);
                break;
            }
    return out;
}

// kick_params.cpp:25-50 cleanPoints (before)
std::vector<Dot> oldCleanPoints(const bd::json::Value* pts, std::string_view key, double lo, double hi, double len,
                                const std::vector<Dot>& def) {
    std::vector<Dot> out;
    if (pts == nullptr || !pts->isArray() || pts->items().size() < 2) {
        out = def;
        for (Dot& d : out) {
            d.t = clamp(d.t, 0, len);
            d.v = clamp(d.v, lo, hi);
            d.c = clamp(d.c, -1, 1);
        }
    } else {
        for (const bd::json::Value& p : pts->items()) {
            Dot d;
            d.t = clamp(num(oldChildPtr(&p, "t"), 0), 0, len);
            d.v = clamp(num(oldChildPtr(&p, key), lo), lo, hi);
            d.c = clamp(num(oldChildPtr(&p, "c"), 0), -1, 1);
            out.push_back(d);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Dot& a, const Dot& b) { return a.t < b.t; });
    if (out.size() > 8) out.resize(8);
    out[0].t = 0;
    return out;
}

// sound_spec.cpp:96-108 dotsJson with hold (before)
bd::json::Value oldDotsJsonHold(const std::vector<Dot>& dots, const char* key, int hold) {
    bd::json::Value a = bd::json::Value::array();
    for (std::size_t i = 0; i < dots.size(); ++i) {
        const Dot& d = dots[i];
        bd::json::Value o = bd::json::Value::object();
        o.set("t", d.t);
        o.set(key, d.v);
        o.set("c", d.c);
        if (static_cast<int>(i) == hold) o.set("hold", true);
        a.push(std::move(o));
    }
    return a;
}

// kick_params.cpp:69-79 dotsJson (before)
bd::json::Value oldDotsJson(const std::vector<Dot>& dots, const char* key) {
    bd::json::Value a = bd::json::Value::array();
    for (const Dot& d : dots) {
        bd::json::Value o = bd::json::Value::object();
        o.set("t", d.t);
        o.set(key, d.v);
        o.set("c", d.c);
        a.push(std::move(o));
    }
    return a;
}

// ---- inputs -----------------------------------------------------------------------------------------------------------------

bd::json::Value parseJson(const std::string& text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    REQUIRE(err.empty());
    return v;
}

// Raw dot lists (JSON text of the array): valid, unsorted, ties, more than 8, hold flags, out of range, wrong types.
const char* const kLists[] = {
    "[]",
    "[{\"t\":0,\"g\":1}]",
    "5",
    "\"x\"",
    "{\"t\":1}",
    "[{\"t\":0,\"g\":0,\"c\":0},{\"t\":80,\"g\":0.85,\"c\":-0.5},{\"t\":500,\"g\":0,\"c\":0}]",
    "[{\"t\":500,\"g\":0.1},{\"t\":0,\"g\":1},{\"t\":80,\"g\":0.5,\"c\":0.7}]",
    "[{\"t\":10,\"g\":0.3,\"hold\":true},{\"t\":10,\"g\":0.4},{\"t\":200,\"g\":0.9,\"hold\":true},{\"t\":900,\"g\":0}]",
    "[{\"t\":0,\"g\":0,\"hold\":true},{\"t\":100,\"g\":1},{\"t\":300,\"g\":0.5,\"hold\":true},{\"t\":900,\"g\":0}]",
    "[{\"t\":0,\"g\":1},{\"t\":1,\"g\":1},{\"t\":2,\"g\":1},{\"t\":3,\"g\":1},{\"t\":4,\"g\":1},{\"t\":5,\"g\":1},{\"t\":6,\"g\":1},"
    "{\"t\":7,\"g\":1},{\"t\":8,\"g\":1,\"hold\":true},{\"t\":9,\"g\":1}]",
    "[{\"t\":9,\"g\":1},{\"t\":8,\"g\":1,\"hold\":true},{\"t\":7,\"g\":1},{\"t\":6,\"g\":1},{\"t\":5,\"g\":1},{\"t\":4,\"g\":1},"
    "{\"t\":3,\"g\":1},{\"t\":2,\"g\":1},{\"t\":1,\"g\":1,\"hold\":true},{\"t\":0,\"g\":1}]",
    "[{\"t\":-5,\"g\":-3,\"c\":-9,\"hold\":1},{\"t\":99999,\"g\":9,\"c\":9,\"hold\":true}]",
    "[{\"t\":\"1\",\"g\":\"x\",\"c\":null,\"f\":null},{},{\"t\":7}]",
    "[1,2,3]",
    "[{\"t\":5,\"f\":50,\"c\":0.3},{\"t\":0,\"f\":9000},{\"t\":1500,\"f\":10}]",
};

std::vector<std::vector<Dot>> curveSets() {
    return {
        {{0, 320, -0.6}, {40, 62, -0.3}, {400, 52, 0}},
        {{0, 1, 0}, {80, 0.85, -0.5}, {500, 0, 0}},
        {{0, 0, 0.00001}, {0.5, 1, 1}, {200, 0.9, -1}, {200, 0.5, 0.2}, {1200, 0, 0.7}},
        {{0, 20, 0}, {10, 5000, 0.3}},
        {{0, 100, 0.5}, {0, 200, -0.5}, {50, 300, 0}},
        {{0, 440, 0}},
    };
}

}  // namespace

TEST_CASE("core_shared_curveY: the shared function equals the removed copy", "[core_shared]") {
    for (double c = -1.2; c <= 1.2; c += 0.05)
        for (double x = -0.1; x <= 1.1; x += 0.0125) REQUIRE(same(bd::dsp::curveY(x, c), oldCurveY(x, c)));
    for (double c : {0.0, 1e-5, -1e-5, 0.00999, 0.01, -0.01})
        for (double x : {0.0, 0.3, 1.0}) REQUIRE(same(bd::dsp::curveY(x, c), oldCurveY(x, c)));
}

TEST_CASE("core_shared_evalRaw: dsp::evalRaw equals the old bodies (spec, sound, env, played)", "[core_shared]") {
    for (const std::vector<Dot>& pts : curveSets()) {
        for (double t = -10; t <= 1400; t += 0.37) {
            for (bool lg : {false, true}) {
                if (lg && std::any_of(pts.begin(), pts.end(), [](const Dot& d) { return d.v <= 0; })) continue;
                REQUIRE(same(bd::dsp::evalRaw(pts, lg, t), oldEvalRaw(pts, lg, t)));
            }
            if (pts.size() >= 2) {
                REQUIRE(same(bd::envLevel(pts, t), oldEnvLevel(pts, t)));
                REQUIRE(same(bd::dsp::evalRaw(pts, false, t), oldPlayedInterp(pts, t)));
            }
        }
        for (const Dot& d : pts)  // exactly on the dots
            for (bool lg : {false, true}) {
                if (lg && std::any_of(pts.begin(), pts.end(), [](const Dot& e) { return e.v <= 0; })) continue;
                REQUIRE(same(bd::dsp::evalRaw(pts, lg, d.t), oldEvalRaw(pts, lg, d.t)));
            }
    }
    REQUIRE(bd::envLevel({}, 5) == 0);
}

TEST_CASE("core_shared_json: child, section and pick equal the old helpers", "[core_shared]") {
    const bd::json::Value objs[] = {
        parseJson("null"), parseJson("5"), parseJson("\"a\""), parseJson("[1]"), parseJson("{}"),
        parseJson("{\"a\":{\"b\":1},\"m\":\"legato\",\"n\":\"zzz\",\"k\":3,\"s\":[2]}"),
    };
    for (const bd::json::Value& o : objs) {
        for (const char* key : {"a", "m", "n", "k", "s", "zz"}) {
            REQUIRE(bd::jsval::child(o, key) == oldChildRef(o, key));
            REQUIRE(bd::jsval::child(&o, key) == oldChildPtr(&o, key));
            REQUIRE(bd::jsval::section(&o, key) == oldSection(&o, key));
            REQUIRE(bd::jsval::section(o, key) == oldSection(&o, key));
            const bd::json::Value* v = bd::jsval::child(o, key);
            REQUIRE(bd::jsval::pick(v, kNames, E::always) == oldPick(v, kNames, E::always));
            REQUIRE(bd::jsval::pick(v, kNames, E::off) == oldPick(v, kNames, E::off));
        }
    }
    REQUIRE(bd::jsval::child(static_cast<const bd::json::Value*>(nullptr), "a") == nullptr);
    REQUIRE(bd::jsval::section(static_cast<const bd::json::Value*>(nullptr), "a") == nullptr);
    REQUIRE(bd::jsval::pick(nullptr, kNames, E::legato) == E::legato);
}

TEST_CASE("core_shared_dots: readDots / finishDots equal cleanDots and cleanPoints", "[core_shared]") {
    const std::vector<Dot> legacyDef = bd::legacy808().amp;
    for (const char* text : kLists) {
        const bd::json::Value list = parseJson(text);

        // SoundSpec: fromJson(amp / pitch) against the old cleanDots, hold flag included
        bd::json::Value raw = bd::json::Value::object();
        raw.set("amp", list);
        raw.set("pitch", list);
        const bd::SoundSpec spec = bd::fromJson(raw);
        int holdOld = -2;
        const std::vector<Dot> ampOld = oldCleanDots(&list, 0, 1, "g", legacyDef, &holdOld);
        REQUIRE(sameDots(spec.amp, ampOld));
        REQUIRE(spec.ampHold == holdOld);
        REQUIRE(sameDots(spec.pitch, oldCleanDots(&list, 20, 5000, "f", bd::legacy808().pitch)));

        // KickParams: normalize(body.pitch / body.amp) against the old cleanPoints, several lengths
        for (double len : {30.0, 500.0, 2000.0, 3000.0}) {
            bd::json::Value body = bd::json::Value::object();
            body.set("pitch", list);
            body.set("amp", list);
            bd::json::Value kraw = bd::json::Value::object();
            kraw.set("length", len);
            kraw.set("body", body);
            const bd::KickParams k = bd::normalize(kraw);
            const bd::KickParams d = bd::defaults();
            REQUIRE(sameDots(k.body.pitch, oldCleanPoints(&list, "f", 20, 5000, k.length, d.body.pitch)));
            REQUIRE(sameDots(k.body.amp, oldCleanPoints(&list, "g", 0, 1, k.length, d.body.amp)));
        }
    }
    // the default branches with no list at all
    const bd::KickParams k0 = bd::normalize(parseJson("{}"));
    const bd::KickParams d = bd::defaults();
    REQUIRE(sameDots(k0.body.pitch, oldCleanPoints(nullptr, "f", 20, 5000, k0.length, d.body.pitch)));
    REQUIRE(sameDots(bd::fromJson(parseJson("{}")).amp, bd::legacy808().amp));
}

TEST_CASE("core_shared_dotsJson: one function equals both old ones", "[core_shared]") {
    for (const std::vector<Dot>& pts : curveSets()) {
        for (int hold : {-1, 0, 1, 2, 7}) {
            REQUIRE(bd::json::write(bd::dotsJson(pts, "g", hold)) == bd::json::write(oldDotsJsonHold(pts, "g", hold)));
        }
        REQUIRE(bd::json::write(bd::dotsJson(pts, "f")) == bd::json::write(oldDotsJson(pts, "f")));
        REQUIRE(bd::json::write(bd::dotsJson(pts, "f", -1)) == bd::json::write(oldDotsJson(pts, "f")));
    }
}
