#include "core/preset.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/dirt_params.h"
#include "core/jsmath.h"
#include "core/jsval.h"
#include "core/voice/glide_sync.h"

namespace bd {

namespace {

using json::Value;
using jsval::clamp;

constexpr const char* kFormat = "badoom-preset";   // S:2104 PFMT
constexpr const char* kBankFormat = "badoom-presets";  // S:2104 PBANK
constexpr std::size_t kMaxBankPresets = 1000;           // a bank with more is refused whole (each preset becomes a file)
constexpr double kLMin = 30, kLMax = 3000;         // S:311
constexpr double kFMin = 20, kFMax = 5000;         // the plugin's pitch range (the page: 20..2000, S:309)
constexpr std::size_t kMaxPts = 8;                 // S:310
constexpr std::size_t kNameMax = 32;               // S:2104 PNAME
constexpr double kSubMin = -36, kSubDef = -6;      // S:320
constexpr double kGlideDef = 90, kGlideMax = 1000, kSyncMax = 8000;  // S:843, S:1261
constexpr const char* kFine[] = {"tone", "bite", "bias", "breakup", "sub"};  // S:343

struct Fail {
    std::string msg;
};

[[noreturn]] void fail(std::string m) { throw Fail{std::move(m)}; }

bool isNum(const Value* v) { return v != nullptr && v->isNumber() && std::isfinite(v->asNum()); }
bool present(const Value* v) { return v != nullptr && !v->isNull(); }  // JS: v != null

// S:2118-2123 pCurve. A dot is {t, key, c}; strict refuses, not strict clamps (the dots are sorted and cut later by fromJson).
Value curve(const Value* a, const char* key, double lo, double hi, const char* what, bool strict, bool withHold) {
    if (a == nullptr || !a->isArray() || a->size() < 2 || (strict && a->size() > kMaxPts))
        fail(std::string(what) + ": 2 to 8 dots needed");
    Value out = Value::array();
    double t0 = -1;
    std::size_t i = 0;
    for (const Value& q : a->items()) {
        ++i;
        const std::string at = std::string(what) + " dot " + std::to_string(i);
        const Value* t = q.find("t");
        const Value* v = q.find(key);
        const Value* cv = q.find("c");
        if (!q.isObject() || !isNum(t) || !isNum(v) || (present(cv) && !isNum(cv))) {
            if (strict) fail(at + ": not a number");
            continue;  // not strict: a dot that is no dot is dropped, fromJson needs 2 of the rest
        }
        const double c = isNum(cv) ? cv->asNum() : 0;
        if (strict && ((i == 1 && t->asNum() != 0) || t->asNum() <= t0 || t->asNum() > kLMax || v->asNum() < lo ||
                       v->asNum() > hi || std::fabs(c) > 1))
            fail(at + ": out of range");
        t0 = t->asNum();
        Value d = Value::object();
        d.set("t", t->asNum());
        d.set(key, strict ? v->asNum() : clamp(v->asNum(), lo, hi));
        d.set("c", strict ? c : clamp(c, -1, 1));
        if (withHold && jsval::isTrue(q.find("hold"))) d.set("hold", true);
        out.push(std::move(d));
    }
    if (out.size() < 2) fail(std::string(what) + ": 2 to 8 dots needed");
    return out;
}

// S:2124-2127 pFine: null or the touched controls, clamped.
Value fineOf(const Value* f, bool strict) {
    if (!present(f)) return Value();
    if (!f->isObject()) {
        if (strict) fail("dirt fine: not readable");
        return Value();
    }
    Value o = Value::object();
    for (const char* k : kFine) {
        const Value* v = f->find(k);
        if (!present(v)) continue;
        if (!isNum(v)) {
            if (strict) fail(std::string("dirt ") + k + ": not a number");
            continue;
        }
        const bool tone = std::string_view(k) == "tone";
        o.set(k, clamp(v->asNum(), tone ? -1 : 0, 1));
    }
    return o.size() != 0 ? std::move(o) : Value();
}

// S:2128 pVal: missing = default, text = refused (strict), out of range = clamped.
double scalar(const Value* v, double def, double lo, double hi, const char* what, bool strict) {
    if (!present(v)) return def;
    if (!isNum(v)) {
        if (strict) fail(std::string(what) + ": not a number");
        return def;
    }
    return clamp(v->asNum(), lo, hi);
}

std::string shown(const Value* v) {
    std::string s = v->isString() ? v->asStr() : std::string("?");
    return s.substr(0, 20);
}

// S:2129 pPick for names: strict refuses what is not in the list; returns the name (or def when missing or not strict-known).
std::string pickName(const Value* v, const std::vector<std::string_view>& list, std::string_view def, const char* what,
                     bool strict) {
    if (!present(v)) return std::string(def);
    const bool ok = v->isString() && std::find(list.begin(), list.end(), v->asStr()) != list.end();
    if (!ok) {
        if (strict) fail(std::string(what) + ": \"" + shown(v) + "\" is not known here");
        return std::string(def);
    }
    return v->asStr();
}

const Value* objectOrNull(const Value* v, const char* what, bool strict) {
    if (!present(v)) return nullptr;
    if (!v->isObject()) {
        if (strict) fail(std::string(what) + ": not readable");
        return nullptr;
    }
    return v;
}

std::string numberText(double d) {
    Value v(d);
    std::string s;
    return json::tryWrite(v, s) ? s : std::string();
}

std::string baseName(std::string_view file) {
    const std::size_t slash = file.find_last_of('/');
    if (slash != std::string_view::npos) file.remove_prefix(slash + 1);
    std::string s(file);
    // S:2263 area: .replace(/\.[a-z0-9]+$/i, '').replace(/^badoom-/, '')
    const std::size_t dot = s.find_last_of('.');
    if (dot != std::string::npos && dot + 1 < s.size()) {
        bool ext = true;
        for (std::size_t i = dot + 1; i < s.size(); ++i) {
            const char c = s[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) ext = false;
        }
        if (ext) s.resize(dot);
    }
    if (s.rfind("badoom-", 0) == 0) s.erase(0, 7);
    return s;
}

void checkVersion(const Value& o, bool strict, bool bank) {
    if (!strict) return;
    const Value* v = o.find("version");
    if (!isNum(v))
        fail(bank ? "no version in it: too old, or not a preset file" : "no version in it: too old, or not a preset");
    const double n = v->asNum();
    if (n > 1) fail("made by a newer badoom (format " + numberText(n) + ", this page reads 1)");
    if (n < 1 || n != std::floor(n)) fail("old format " + numberText(n) + ": cannot be read");
}

// S:2133-2163 pCanon: the page object in, the Preset out. Throws Fail with the reason.
Preset canon(const Value& o, std::string_view fallbackName, bool strict) {
    if (!o.isObject()) fail("not a badoom preset");
    const Value* fmt = o.find("format");
    if (present(fmt) && !(fmt->isString() && fmt->asStr() == kFormat)) fail("not a badoom preset");
    checkVersion(o, strict, false);
    if (!present(o.find("pitch")) || !present(o.find("amp"))) fail("no curves in it");

    std::string name;
    if (const Value* n = o.find("name")) {
        if (n->isString()) name = cleanPresetName(n->asStr());
        else if (isNum(n)) name = cleanPresetName(numberText(n->asNum()));
    }
    if (name.empty()) name = cleanPresetName(fallbackName);
    if (name.empty()) name = "preset";

    Value r = Value::object();
    r.set("version", 1);
    r.set("pitch", curve(o.find("pitch"), "f", kFMin, kFMax, "pitch", strict, false));
    r.set("amp", curve(o.find("amp"), "g", 0, 1, "loudness", strict, true));
    Value tail;  // null: none
    if (present(o.find("tail"))) {
        if (strict) {
            tail = curve(o.find("tail"), "g", 0, 1, "tail", true, false);
        } else {
            try {
                tail = curve(o.find("tail"), "g", 0, 1, "tail", false, false);
            } catch (const Fail&) {
            }
        }
    }
    if (const Value* rel = o.find("release"); rel != nullptr && rel->isObject()) r.set("release", *rel);
    if (const Value* ly = o.find("layer"); ly != nullptr && ly->isObject()) r.set("layer", *ly);
    // the plugin path keys (PLAN v3.1 C1, C2, C7): mix (object), bend and env (numbers); a wrong type is an error in strict
    // reading, else the key is skipped
    if (const Value* mx = o.find("mix"); present(mx)) {
        if (mx->isObject()) r.set("mix", *mx);
        else if (strict) fail("mix: not readable");
    }
    if (const Value* bv = o.find("bend"); present(bv)) {
        if (isNum(bv)) r.set("bend", *bv);
        else if (strict) fail("bend: \"" + shown(bv) + "\" is not a number");
    }
    if (const Value* ev = o.find("env"); present(ev)) {
        if (isNum(ev)) r.set("env", *ev);
        else if (strict) fail("env: \"" + shown(ev) + "\" is not a number");
    }

    const Value* sbv = objectOrNull(o.find("sub"), "sub, dirt or glide", strict);
    const Value* dtv = objectOrNull(o.find("dirt"), "sub, dirt or glide", strict);
    const Value* glv = objectOrNull(o.find("glide"), "sub, dirt or glide", strict);
    const Value none = Value::object();
    const Value& sb = sbv != nullptr ? *sbv : none;
    const Value& dt = dtv != nullptr ? *dtv : none;
    const Value& gl = glv != nullptr ? *glv : none;

    r.set("wave", pickName(o.find("wave"), {"sine", "triangle", "saw", "square"}, "sine", "wave", strict));
    {
        Value s = Value::object();
        const Value* on = sb.find("on");
        s.set("on", present(on) ? jsval::truthy(on, true) : true);  // S:2152: missing or null = on
        s.set("db", jsRound(scalar(sb.find("db"), kSubDef, kSubMin, 0, "sub level", strict) * 10) / 10);
        const Value* oc = sb.find("octave");
        double octave = 0;
        if (present(oc)) {
            const bool ok = isNum(oc) && (oc->asNum() == 0 || oc->asNum() == -1 || oc->asNum() == -2);
            if (ok) octave = oc->asNum();
            else if (strict) fail("sub octave: \"" + shown(oc) + "\" is not known here");
        }
        s.set("octave", octave);
        r.set("sub", std::move(s));
    }

    std::vector<std::string_view> characters;
    for (int i = 0; i < 6; ++i) characters.push_back(dirt::characterId(static_cast<dirt::Character>(i)));
    const std::string character = pickName(dt.find("character"), characters, "torn", "dirt character", strict);
    Value fineOther = Value::object();
    if (present(dt.find("fineOther"))) {
        const Value* fo = dt.find("fineOther");
        if (!fo->isObject()) {
            if (strict) fail("dirt fine: not readable");
        } else {
            for (std::string_view c : characters) {
                if (c == character) continue;
                Value f = fineOf(fo->find(c), strict);
                if (!f.isNull()) fineOther.set(std::string(c), std::move(f));
            }
        }
    }
    {
        Value d = Value::object();
        d.set("amount", scalar(dt.find("amount"), 0, 0, 1, "dirt amount", strict));
        d.set("character", character);
        Value fine = fineOf(dt.find("fine"), strict);
        if (!fine.isNull()) d.set("fine", std::move(fine));
        r.set("dirt", std::move(d));
    }

    double bpm = 0;
    {
        const std::string mode = pickName(gl.find("mode"), {"off", "legato", "always"}, "legato", "glide mode", strict);
        const bool sync = jsval::truthy(gl.find("sync"), false);
        std::vector<std::string_view> notes;
        for (int i = 0; i < kGlideNoteCount; ++i) notes.push_back(glideNoteLabel(i));
        const std::string note = pickName(gl.find("note"), notes, "1/16", "glide note", strict);
        bpm = jsRound(scalar(gl.find("bpm"), 120, 40, 240, "bpm", strict));
        double ms;
        if (sync) ms = clamp(jsRound(glideNoteMs(glideNoteFromLabel(note), bpm)), 0, kSyncMax);
        else ms = jsRound(scalar(gl.find("ms"), kGlideDef, 0, kGlideMax, "glide time", strict));
        Value g = Value::object();
        g.set("mode", mode);
        g.set("ms", ms);
        g.set("sync", sync);
        g.set("note", note);
        r.set("glide", std::move(g));
    }
    r.set("playStyle", pickName(o.find("playStyle"), {"note", "trigger"}, "note", "play style", strict));

    // master: a 'master' block first, then the page keys at the root (filter, wide, clip -> out)
    {
        Value m = Value::object();
        if (const Value* mv = o.find("master"); mv != nullptr && mv->isObject()) m = *mv;
        if (const Value* f = o.find("filter"); f != nullptr && f->isObject()) m.set("filter", *f);
        if (const Value* w = o.find("wide"); w != nullptr && w->isObject()) m.set("wide", *w);
        if (const Value* c = o.find("clip"); c != nullptr && c->isObject()) m.set("out", *c);
        if (m.size() != 0) r.set("master", std::move(m));
    }
    if (const Value* od = o.find("outDb"); isNum(od)) r.set("outDb", od->asNum());

    Preset p;
    p.name = std::move(name);
    p.spec = fromJson(r);

    // length (S:2146-2150): missing = the last loudness dot; never beyond it
    const double eo = p.spec.amp.back().t;
    // the new envelope (env mark): the last dot is the sustain time (from 1.5 ms), not the end of the sound
    const bool newEnv = p.spec.env != 0;
    if (strict && !newEnv && eo < kLMin) fail("shorter than 30 ms");
    double length = eo;
    if (const Value* lv = o.find("length"); present(lv)) {
        if (!isNum(lv)) {
            if (strict) fail("length: out of range");
        } else {
            length = lv->asNum();
            if (strict && (length < kLMin || length > kLMax)) fail("length: out of range");
        }
    }
    if (length > eo && !newEnv) length = eo;  // the new envelope: length = sustain + 10 ms is longer than the last dot (PLAN C2)
    p.spec.length = clamp(length, kLMin, kLMax);

    p.extras = Value::object();
    if (!tail.isNull()) p.extras.set("tail", std::move(tail));
    if (fineOther.size() != 0) p.extras.set("fineOther", std::move(fineOther));
    p.extras.set("bpm", bpm);
    return p;
}

Value presetValue(const Preset& p) {
    const SoundSpec& s = p.spec;
    const Value j = toJson(s);
    const Value* ex = p.extras.isObject() ? &p.extras : nullptr;
    Value o = Value::object();
    o.set("format", kFormat);
    o.set("version", 1);
    o.set("name", p.name);
    o.set("pitch", *j.find("pitch"));
    o.set("amp", *j.find("amp"));
    o.set("length", s.length);
    o.set("wave", toString(s.wave));
    Value sub = Value::object();
    sub.set("on", s.sub.on);
    sub.set("db", s.sub.db);
    sub.set("octave", s.sub.octave);
    o.set("sub", std::move(sub));
    Value dirtV = Value::object();
    dirtV.set("amount", s.dirt.amount);
    dirtV.set("character", dirt::characterId(s.dirt.character));
    Value fine;  // null
    if (s.dirt.fine.has_value()) {
        const DirtFineSpec& f = *s.dirt.fine;
        const std::optional<double>* vals[] = {&f.tone, &f.bite, &f.bias, &f.breakup, &f.sub};
        Value fo = Value::object();
        for (int i = 0; i < 5; ++i)
            if (vals[i]->has_value()) fo.set(kFine[i], **vals[i]);
        if (fo.size() != 0) fine = std::move(fo);
    }
    dirtV.set("fine", std::move(fine));
    if (ex != nullptr)
        if (const Value* fo = ex->find("fineOther"); fo != nullptr && fo->isObject() && fo->size() != 0) dirtV.set("fineOther", *fo);
    o.set("dirt", std::move(dirtV));
    const double bpm = ex != nullptr && isNum(ex->find("bpm")) ? clamp(jsRound(ex->find("bpm")->asNum()), 40, 240) : 120;
    Value gl = Value::object();
    gl.set("mode", toString(s.glide.mode));
    gl.set("ms", s.glide.sync ? clamp(jsRound(glideNoteMs(s.glide.note, bpm)), 0, kSyncMax) : s.glide.ms);
    gl.set("sync", s.glide.sync);
    gl.set("note", glideNoteLabel(s.glide.note));
    gl.set("bpm", bpm);
    o.set("glide", std::move(gl));
    o.set("playStyle", toString(s.playStyle));
    const auto& m = s.master;
    Value fl = Value::object();
    fl.set("amount", m.filter.amount);
    fl.set("slope", m.filter.slope);
    fl.set("res", m.filter.res);
    fl.set("keepSub", m.filter.keepSub);
    o.set("filter", std::move(fl));
    Value wd = Value::object();
    wd.set("amount", m.wide.amount);
    wd.set("xover", m.wide.xover);
    o.set("wide", std::move(wd));
    Value cl = Value::object();
    cl.set("push", m.out.push);
    cl.set("mode", master::modeName(m.out.mode));
    cl.set("knee", m.out.knee);
    cl.set("release", m.out.release);
    cl.set("ceiling", m.out.ceiling);
    o.set("clip", std::move(cl));
    o.set("outDb", s.outDb);
    if (ex != nullptr)
        if (const Value* t = ex->find("tail"); t != nullptr && t->isArray() && t->size() >= 2) o.set("tail", *t);
    o.set("release", *j.find("release"));
    o.set("layer", *j.find("layer"));
    // the plugin path keys, only when the spec has them (the text of the page presets and the factory ones stays as it is)
    if (const Value* mx = j.find("mix"); mx != nullptr) o.set("mix", *mx);
    if (s.bend != 0) o.set("bend", s.bend);
    if (s.env != 0) o.set("env", s.env);
    return o;
}

}  // namespace

std::string cleanPresetName(std::string_view in) {
    // control characters (0..31, 127) and runs of white space become one space; trim
    std::string s;
    bool space = true;  // leading spaces are dropped
    for (const char ch : in) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7f || c == ' ') {
            if (!space) s.push_back(' ');
            space = true;
        } else {
            s.push_back(ch);
            space = false;
        }
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    // cut to 32 code points
    std::size_t count = 0, cut = s.size();
    for (std::size_t i = 0; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) continue;  // a continuation byte
        if (count == kNameMax) {
            cut = i;
            break;
        }
        ++count;
    }
    s.resize(cut);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

PresetResult parsePresets(std::string_view text, bool strict, std::string_view fileName) {
    PresetResult res;
    if (text.size() > kMaxPresetBytes) {
        res.err = "too big for a preset file";
        return res;
    }
    std::string perr;
    const Value root = json::parse(text, perr);
    if (!perr.empty()) {
        res.err = "not a preset file";
        return res;
    }
    try {
        const Value* fmt = root.isObject() ? root.find("format") : nullptr;
        const bool isBank = root.isObject() &&
                            ((fmt != nullptr && fmt->isString() && fmt->asStr() == kBankFormat) || (!present(fmt) && present(root.find("presets"))));
        if (isBank) {
            checkVersion(root, strict, true);
            const Value* list = root.find("presets");
            if (list == nullptr || !list->isArray() || list->size() == 0) fail("no presets in it");
            if (list->size() > kMaxBankPresets) fail("too many presets in it (1000 at most)");
            std::size_t i = 0;
            for (const Value& q : list->items()) {
                ++i;
                try {
                    res.presets.push_back(canon(q, {}, strict));
                } catch (const Fail& e) {
                    fail("preset " + std::to_string(i) + ": " + e.msg);
                }
            }
            res.bank = true;
        } else {
            res.presets.push_back(canon(root, fileName.empty() ? std::string() : baseName(fileName), strict));
        }
    } catch (const Fail& e) {
        res.presets.clear();
        res.bank = false;
        res.err = e.msg;
    }
    return res;
}

std::string presetToJson(const Preset& p) { return json::write(presetValue(p)); }

std::string bankToJson(const std::vector<Preset>& list) {
    Value o = Value::object();
    o.set("format", kBankFormat);
    o.set("version", 1);
    Value arr = Value::array();
    for (const Preset& p : list) arr.push(presetValue(p));
    o.set("presets", std::move(arr));
    return json::write(o);
}

bool sameSound(const Preset& a, const Preset& b) {
    Preset x = a, y = b;
    x.name.clear();
    y.name.clear();
    return presetToJson(x) == presetToJson(y);
}

}  // namespace bd
