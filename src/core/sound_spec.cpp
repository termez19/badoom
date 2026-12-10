#include "core/sound_spec.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/jsmath.h"
#include "core/jsval.h"
#include "core/voice/glide_sync.h"

namespace bd {

namespace {

using jsval::clamp;
using jsval::num;

constexpr double kLMin = 30, kLMax = 3000;  // synth-dirt.html:151
constexpr double kGap = 0.5;                // synth-dirt.html:151
constexpr double kOutDb = -1.2;             // synth-dirt.html:153
constexpr double kSat = 0.2;                // synth-dirt.html:158
constexpr double kSubMin = -36;             // synth-dirt.html:160
constexpr double kTMax = 3000;              // no dot is later than the longest sound

constexpr const char* kGlideModes[] = {"off", "legato", "always"};
constexpr const char* kPlayStyles[] = {"trigger", "note"};
constexpr const char* kReleaseModes[] = {"curve", "time"};
constexpr const char* kNoiseTypes[] = {"lp", "bp", "hp"};
constexpr const char* kHitSources[] = {"off", "click", "sample"};
constexpr const char* kNoiseLens[] = {"short", "note"};
constexpr double kDbMin = -60, kDbMax = 12;  // mix lanes (PLAN v3.1 C1)
constexpr const char* kWaveNames[] = {"sine", "triangle", "saw", "square"};

const json::Value* child(const json::Value& parent, std::string_view key) { return parent.find(key); }

template <class E, std::size_t N>
E pickName(const json::Value* v, const char* const (&names)[N], E def) {
    const std::string* s = jsval::strOf(v);
    if (s == nullptr) return def;
    for (std::size_t i = 0; i < N; ++i)
        if (*s == names[i]) return static_cast<E>(i);
    return def;
}

// kick.js:216-220
double curveY(double x, double c) {
    const double k = c * 10;
    if (k > -1e-4 && k < 1e-4) return x;
    return (jsm::exp(k * x) - 1) / (jsm::exp(k) - 1);
}

// synth-dirt.html:262-269 (ref/js/takes.js evalRaw); pts has at least 2 dots
double evalRaw(const std::vector<Dot>& pts, bool logDomain, double t) {
    const std::size_t n = pts.size();
    if (t <= pts[0].t) return pts[0].v;
    if (t >= pts[n - 1].t) return pts[n - 1].v;
    std::size_t s = 0;
    while (s < n - 2 && t >= pts[s + 1].t) ++s;
    const Dot& a = pts[s];
    const Dot& b = pts[s + 1];
    const double d = b.t - a.t;
    const double x = d > 0 ? (t - a.t) / d : 1;
    const double y = curveY(x, a.c);
    return logDomain ? jsm::exp(jsm::log(a.v) + (jsm::log(b.v) - jsm::log(a.v)) * y) : a.v + (b.v - a.v) * y;
}

// holdOut (amp only): the index of the first dot flagged "hold": true that is not the first dot after the clean (the last one
// may be the sustain, PLAN v3.1 C2; the flag travels with its dot through the sort and the cut); -1 when there is none.
std::vector<Dot> cleanDots(const json::Value* pts, double lo, double hi, std::string_view key,
                           const std::vector<Dot>& def, int* holdOut = nullptr) {
    if (holdOut != nullptr) *holdOut = -1;
    if (pts == nullptr || !pts->isArray() || pts->items().size() < 2) return def;
    std::vector<std::pair<Dot, bool>> tmp;
    for (const json::Value& p : pts->items()) {
        Dot d;
        d.t = clamp(num(child(p, "t"), 0), 0, kTMax);
        d.v = clamp(num(child(p, key), lo), lo, hi);
        d.c = clamp(num(child(p, "c"), 0), -1, 1);
        const json::Value* h = holdOut != nullptr ? child(p, "hold") : nullptr;
        tmp.emplace_back(d, jsval::isTrue(h));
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

json::Value dotsJson(const std::vector<Dot>& dots, const char* key, int hold = -1) {
    json::Value a = json::Value::array();
    for (std::size_t i = 0; i < dots.size(); ++i) {
        const Dot& d = dots[i];
        json::Value o = json::Value::object();
        o.set("t", d.t);
        o.set(key, d.v);
        o.set("c", d.c);
        if (static_cast<int>(i) == hold) o.set("hold", true);
        a.push(std::move(o));
    }
    return a;
}

std::optional<double> fineKey(const json::Value* fine, std::string_view key, double lo, double hi) {
    const json::Value* v = fine->find(key);
    if (v == nullptr || !v->isNumber() || !std::isfinite(v->asNum())) return std::nullopt;
    return clamp(v->asNum(), lo, hi);
}

// kick.js:83-116 ranges; a missing or wrong-typed key takes the default, an unknown type or source too
void readLayer(const json::Value& in, SoundSpec::Layer& out) {
    const SoundSpec::Layer def;
    if (const json::Value* n = in.find("noise"); n != nullptr && n->isObject()) {
        auto& o = out.noise;
        o.level = clamp(num(n->find("level"), def.noise.level), 0, 3);
        const std::string* ty = jsval::strOf(n->find("type"));
        o.type = def.noise.type;
        if (ty != nullptr)
            for (std::size_t i = 0; i < 3; ++i)
                if (*ty == kNoiseTypes[i]) o.type = static_cast<NoiseType>(i);
        o.freq = clamp(num(n->find("freq"), def.noise.freq), 20, 20000);
        o.freqEnd = clamp(num(n->find("freqEnd"), def.noise.freqEnd), 20, 20000);
        o.sweep = clamp(num(n->find("sweep"), def.noise.sweep), 0, 2000);
        o.q = clamp(num(n->find("q"), def.noise.q), 0.3, 12);
        o.attack = clamp(num(n->find("attack"), def.noise.attack), 0, 200);
        o.hold = clamp(num(n->find("hold"), def.noise.hold), 0, 2000);
        o.decay = clamp(num(n->find("decay"), def.noise.decay), 1, 3000);
        o.len = pickName(n->find("len"), kNoiseLens, def.noise.len);
    }
    if (const json::Value* h = in.find("hit"); h != nullptr && h->isObject()) {
        auto& o = out.hit;
        o.source = pickName(h->find("source"), kHitSources, SoundSpec::Layer::Hit::Source::off);
        o.level = clamp(num(h->find("level"), def.hit.level), 0, 1.5);
        o.offset = clamp(num(h->find("offset"), def.hit.offset), 0, 20);
        o.hp = clamp(num(h->find("hp"), def.hit.hp), 20, 5000);
        o.lp = clamp(num(h->find("lp"), def.hit.lp), 200, 20000);
        if (const json::Value* f = h->find("follow"); f != nullptr && f->isBool()) o.follow = f->asBool();
        if (const json::Value* c = h->find("click"); c != nullptr && c->isObject()) {
            o.click.noise = clamp(num(c->find("noise"), def.hit.click.noise), 0, 1);
            o.click.blip = clamp(num(c->find("blip"), def.hit.click.blip), 0, 1);
            o.click.decay = clamp(num(c->find("decay"), def.hit.click.decay), 0.5, 60);
            o.click.tone = clamp(num(c->find("tone"), def.hit.click.tone), 200, 16000);
            o.click.pitch = clamp(num(c->find("pitch"), def.hit.click.pitch), 100, 5000);
        }
        o.sample = nullptr;
        if (const json::Value* sm = h->find("sample"); sm != nullptr && sm->isObject()) {
            const std::string* b64 = jsval::strOf(sm->find("b64"));
            const json::Value* srV = sm->find("sr");
            // sr must be a number in the plan range 8000..384000 (not clamped: a wrong rate is not a usable sample)
            if (b64 != nullptr && srV != nullptr && srV->isNumber() && std::isfinite(srV->asNum()) && srV->asNum() >= 8000 &&
                srV->asNum() <= 384000) {
                const std::string* nm = jsval::strOf(sm->find("name"));
                o.sample = makeSample(static_cast<int>(jsRound(srV->asNum())), *b64, nm != nullptr ? *nm : std::string(),
                                      kMaxSampleFrames);
            }
        }
    }
}

json::Value layerJson(const SoundSpec::Layer& l, bool sampleAsHash) {
    using json::Value;
    Value n = Value::object();
    n.set("level", l.noise.level);
    n.set("type", kNoiseTypes[static_cast<int>(l.noise.type)]);
    n.set("freq", l.noise.freq);
    n.set("freqEnd", l.noise.freqEnd);
    n.set("sweep", l.noise.sweep);
    n.set("q", l.noise.q);
    n.set("attack", l.noise.attack);
    n.set("hold", l.noise.hold);
    n.set("decay", l.noise.decay);
    if (l.noise.len != SoundSpec::Layer::Noise::Len::short_) n.set("len", kNoiseLens[static_cast<int>(l.noise.len)]);
    Value c = Value::object();
    c.set("noise", l.hit.click.noise);
    c.set("blip", l.hit.click.blip);
    c.set("decay", l.hit.click.decay);
    c.set("tone", l.hit.click.tone);
    c.set("pitch", l.hit.click.pitch);
    Value sm;  // null
    if (l.hit.sample != nullptr) {
        const LayerSample& ls = *l.hit.sample;
        sm = Value::object();
        sm.set("name", ls.name);
        if (sampleAsHash) {
            char hex[17];
            std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(ls.hash));
            sm.set("hash", std::string(hex));
            sm.set("n", static_cast<double>(ls.pcm.size()));
        } else {
            sm.set("sr", ls.srcSr);
            sm.set("b64", ls.b64);
        }
    }
    Value h = Value::object();
    h.set("source", toString(l.hit.source));
    h.set("level", l.hit.level);
    h.set("offset", l.hit.offset);
    h.set("hp", l.hit.hp);
    if (l.hit.lp != 20000) h.set("lp", l.hit.lp);
    h.set("follow", l.hit.follow);
    h.set("click", std::move(c));
    h.set("sample", std::move(sm));
    Value o = Value::object();
    o.set("noise", std::move(n));
    o.set("hit", std::move(h));
    return o;
}

// a lane of "mix": a missing key keeps the default of the lane (db clamped -60..12, on a bool)
void readLane(const json::Value* v, SoundSpec::Mix::Lane& lane) {
    if (v == nullptr || !v->isObject()) return;
    lane.db = clamp(num(v->find("db"), lane.db), kDbMin, kDbMax);
    if (const json::Value* on = v->find("on"); on != nullptr && on->isBool()) lane.on = on->asBool();
}

SoundSpec::Mix readMix(const json::Value& in) {
    SoundSpec::Mix m;
    m.present = true;
    readLane(in.find("body"), m.body);
    readLane(in.find("hit"), m.hit);
    readLane(in.find("noise"), m.noise);
    readLane(in.find("sub"), m.sub);
    if (const json::Value* sm = in.find("sample"); sm != nullptr && sm->isObject()) {
        readLane(sm, m.sample);
        m.sample.offset = clamp(num(sm->find("offset"), m.sample.offset), 0, 20);
        m.sample.hp = clamp(num(sm->find("hp"), m.sample.hp), 20, 5000);
        m.sample.lp = clamp(num(sm->find("lp"), m.sample.lp), 200, 20000);
    }
    return m;
}

json::Value laneJson(const SoundSpec::Mix::Lane& lane) {
    json::Value o = json::Value::object();
    o.set("db", lane.db);
    o.set("on", lane.on);
    return o;
}

json::Value mixJson(const SoundSpec::Mix& m) {
    json::Value o = json::Value::object();
    o.set("body", laneJson(m.body));
    o.set("hit", laneJson(m.hit));
    json::Value sm = laneJson(m.sample);
    sm.set("offset", m.sample.offset);
    sm.set("hp", m.sample.hp);
    sm.set("lp", m.sample.lp);
    o.set("sample", std::move(sm));
    o.set("noise", laneJson(m.noise));
    o.set("sub", laneJson(m.sub));
    return o;
}

// The pcm the note plays (PLAN 4.1): with follow and semi != 0 a private copy of the sample resampled by 2^(semi/12), cut to
// the sound length lengthMs; else the shared sample. Allocates (worker only).
std::shared_ptr<const LayerSample> notePcm(const std::shared_ptr<const LayerSample>& smp, bool follow, int semi, double lengthMs) {
    if (!follow || semi == 0) return smp;
    // PLAN 4.1: play the sample as if it were recorded at srIn = 48000 * 2^(semi/12) and bring it back to 48 kHz: pitch up
    // = shorter. Whole rates, so +12 is exactly 96000 -> 48000 (half) and -12 is 24000 -> 48000 (double). Only the head
    // that the render can use (the sound length) is computed: each resampled sample is independent of the others.
    constexpr int kSr = 48000;
    const int srIn = static_cast<int>(jsRound(kSr * jsm::pow(2, semi / 12.0)));
    const std::size_t cap = static_cast<std::size_t>(std::max(1.0, jsRound(lengthMs * 48)));
    // The render takes the pcm as it is (renderK does not encode the sample): the copy holds only the resampled pcm (finite
    // float32 at 48 kHz); b64 stays empty, nothing serializes this copy.
    std::vector<float> pcm = resampleJs(smp->pcm, srIn, kSr, cap);
    if (pcm.empty()) return smp;
    auto f = std::make_shared<LayerSample>();
    f->name = smp->name;
    f->srcSr = kSr;
    f->hash = hashPcm(pcm);
    f->pcm = std::move(pcm);
    return f;
}

// 20 log10(level) for a level > 0, else def; clamped to the lane range
double dbOfLevel(double level, double def) { return level > 0 ? clamp(20 * jsm::log10(level), kDbMin, kDbMax) : def; }

}  // namespace

const char* toString(GlideMode m) noexcept { return kGlideModes[static_cast<int>(m)]; }
const char* toString(PlayStyle s) noexcept { return kPlayStyles[static_cast<int>(s)]; }
const char* toString(SoundSpec::Release::Mode m) noexcept { return kReleaseModes[static_cast<int>(m)]; }
const char* toString(SoundSpec::Layer::Hit::Source s) noexcept { return kHitSources[static_cast<int>(s)]; }
const char* toString(SoundSpec::Layer::Noise::Len l) noexcept { return kNoiseLens[static_cast<int>(l)]; }

double laneGain(const SoundSpec::Mix::Lane& lane) { return lane.on && lane.db > kDbMin ? jsm::pow(10, lane.db / 20) : 0; }

SoundSpec::Mix mixFromLegacy(const SoundSpec& spec) {
    using HitSource = SoundSpec::Layer::Hit::Source;
    const SoundSpec::Layer& L = spec.layer;
    SoundSpec::Mix m;
    m.present = true;
    m.body = {0, true};
    const double hitDb = dbOfLevel(L.hit.level, -8);
    m.hit = {hitDb, L.hit.source == HitSource::click && L.hit.level > 0};
    m.sample.db = hitDb;
    m.sample.on = L.hit.source == HitSource::sample && L.hit.level > 0;
    m.sample.offset = L.hit.offset;
    m.sample.hp = L.hit.hp;
    m.sample.lp = 20000;
    m.noise = {dbOfLevel(L.noise.level, -6), L.noise.level > 0};
    m.sub = {clamp(spec.sub.db, kDbMin, kDbMax), spec.sub.on};
    return m;
}

SoundSpec legacy808() {
    SoundSpec s;
    s.version = 1;  // the step-2 spec; a JSON without "version" is a v1 text
    // synth-dirt.html:156-157
    s.pitch = {Dot{0, 110, -0.55}, Dot{60, 60, -0.35}, Dot{200, 55, 0}};
    s.amp = {Dot{0, 1, 0}, Dot{200, 0.9, -0.2}, Dot{820, 0.32, -0.3}, Dot{1200, 0, 0}};
    return s;  // length 1200, sine, sub on -6 dB octave 0, dirt 0 torn, glide legato 90, outDb 0, note, no hold mark, release curve
}

SoundSpec factory808() {
    SoundSpec s = legacy808();
    s.version = 2;
    s.ampHold = 1;  // the dot at t 200, g 0.9
    s.release.mode = SoundSpec::Release::Mode::time;  // ms 100, c -0.3 as in the struct
    return s;
}

SoundSpec fromJson(const json::Value& rawIn) {
    const SoundSpec f = legacy808();  // a legacy value, not the factory: old specs and page presets play as in step 2
    SoundSpec s = f;
    if (!rawIn.isObject()) return s;
    const json::Value& r = rawIn;

    s.version = static_cast<int>(clamp(jsRound(num(child(r, "version"), f.version)), 1, 1000000));
    s.pitch = cleanDots(child(r, "pitch"), 20, 5000, "f", f.pitch);
    s.amp = cleanDots(child(r, "amp"), 0, 1, "g", f.amp, &s.ampHold);
    s.env = static_cast<int>(clamp(jsRound(num(child(r, "env"), 0)), 0, 1000000));
    const json::Value* rel = child(r, "release");
    if (rel != nullptr && rel->isObject()) {
        s.release.mode = pickName(rel->find("mode"), kReleaseModes, SoundSpec::Release::Mode::curve);
        // v4 (env >= 1) releases run 0.5..4000 ms (envReleaseMs); the page path (env 0) keeps 0..2000 exactly
        s.release.ms = s.env >= 1 ? clamp(num(rel->find("ms"), f.release.ms), 0.5, 4000) : clamp(num(rel->find("ms"), f.release.ms), 0, 2000);
        s.release.c = clamp(num(rel->find("c"), f.release.c), -1, 1);
        const json::Value* pts = rel->find("pts");
        if (pts != nullptr && pts->isArray()) {
            for (const json::Value& it : pts->items()) {
                if (!it.isArray() || it.size() < 2) continue;
                const json::Value::Array& a = it.items();
                const double nan = std::nan("");
                s.release.pts.push_back(RelPt{num(&a[0], nan), num(&a[1], nan), a.size() > 2 ? num(&a[2], 0) : 0.0});
            }
            relNormalize(s.release.pts);
        }
    }
    const json::Value* layer = child(r, "layer");
    if (layer != nullptr && layer->isObject()) readLayer(*layer, s.layer);
    if (const json::Value* mix = child(r, "mix"); mix != nullptr && mix->isObject()) s.mix = readMix(*mix);
    s.length = clamp(num(child(r, "length"), f.length), kLMin, kLMax);
    s.wave = pickName(child(r, "wave"), kWaveNames, Wave::Sine);
    s.bend = clamp(num(child(r, "bend"), 0), -1, 1);

    const json::Value* sub = child(r, "sub");
    if (sub != nullptr && sub->isObject()) {
        s.sub.on = jsval::truthy(sub->find("on"), true);
        s.sub.db = clamp(num(sub->find("db"), -6), kSubMin, 0);
        s.sub.octave = static_cast<int>(clamp(jsRound(num(sub->find("octave"), 0)), -2, 0) + 0.0);
    }
    const json::Value* dirtV = child(r, "dirt");
    if (dirtV != nullptr && dirtV->isObject()) {
        s.dirt.amount = clamp(num(dirtV->find("amount"), 0), 0, 1);
        if (const std::string* id = jsval::strOf(dirtV->find("character"))) dirt::parseCharacter(*id, s.dirt.character);
        const json::Value* fine = dirtV->find("fine");
        if (fine != nullptr && fine->isObject()) {
            DirtFineSpec fs;
            fs.tone = fineKey(fine, "tone", -1, 1);
            fs.bite = fineKey(fine, "bite", 0, 1);
            fs.bias = fineKey(fine, "bias", 0, 1);
            fs.breakup = fineKey(fine, "breakup", 0, 1);
            fs.sub = fineKey(fine, "sub", 0, 1);
            s.dirt.fine = fs;
        }
    }
    const json::Value* glide = child(r, "glide");
    if (glide != nullptr && glide->isObject()) {
        s.glide.mode = pickName(glide->find("mode"), kGlideModes, GlideMode::legato);
        s.glide.ms = clamp(num(glide->find("ms"), 90), 0, 1000);
        s.glide.sync = glide->find("sync") != nullptr ? glide->find("sync")->asBool(false) : false;
        if (const std::string* label = jsval::strOf(glide->find("note"))) s.glide.note = glideNoteFromLabel(*label);
    }
    const json::Value* mst = child(r, "master");
    if (mst != nullptr && mst->isObject()) {
        auto& m = s.master;
        const json::Value* fl = mst->find("filter");
        if (fl != nullptr && fl->isObject()) {
            m.filter.amount = num(fl->find("amount"), 0);
            m.filter.slope = static_cast<int>(clamp(jsRound(num(fl->find("slope"), 12)), -1000, 1000));
            m.filter.res = num(fl->find("res"), 0);
            m.filter.keepSub = fl->find("keepSub") != nullptr ? fl->find("keepSub")->asBool(false) : false;
        }
        const json::Value* wd = mst->find("wide");
        if (wd != nullptr && wd->isObject()) {
            m.wide.amount = num(wd->find("amount"), 0);
            m.wide.xover = num(wd->find("xover"), 1500);
            m.wide.monoCheck = wd->find("monoCheck") != nullptr ? wd->find("monoCheck")->asBool(false) : false;
        }
        const json::Value* ou = mst->find("out");
        if (ou != nullptr && ou->isObject()) {
            m.out.push = num(ou->find("push"), 0);
            if (const std::string* mode = jsval::strOf(ou->find("mode"))) {
                if (!master::modeFromName(*mode, m.out.mode)) m.out.mode = master::MasterSettings::Mode::limit;
            }
            m.out.knee = num(ou->find("knee"), 0.35);
            m.out.release = num(ou->find("release"), 60);
            m.out.ceiling = num(ou->find("ceiling"), -0.3);
        }
        s.master = master::normalize(s.master);
    }
    s.outDb = clamp(num(child(r, "outDb"), 0), -24, 6);
    s.playStyle = pickName(child(r, "playStyle"), kPlayStyles, PlayStyle::note);
    return s;
}

json::Value toJson(const SoundSpec& s, bool sampleAsHash) {
    using json::Value;
    Value o = Value::object();
    o.set("version", s.version);
    o.set("pitch", dotsJson(s.pitch, "f"));
    o.set("amp", dotsJson(s.amp, "g", s.ampHold));
    Value rel = Value::object();
    rel.set("mode", toString(s.release.mode));
    rel.set("ms", s.release.ms);
    rel.set("c", s.release.c);
    if (!s.release.pts.empty()) {
        Value pts = Value::array();
        for (const RelPt& q : s.release.pts) {
            Value t = Value::array();
            t.push(q.u);
            t.push(q.k);
            t.push(q.c);
            pts.push(std::move(t));
        }
        rel.set("pts", std::move(pts));
    }
    o.set("release", std::move(rel));
    if (s.env != 0) o.set("env", s.env);
    o.set("layer", layerJson(s.layer, sampleAsHash));
    if (s.mix.present) o.set("mix", mixJson(s.mix));
    o.set("length", s.length);
    o.set("wave", toString(s.wave));
    if (s.bend != 0) o.set("bend", s.bend);
    Value sub = Value::object();
    sub.set("on", s.sub.on);
    sub.set("db", s.sub.db);
    sub.set("octave", s.sub.octave);
    o.set("sub", std::move(sub));
    Value d = Value::object();
    d.set("amount", s.dirt.amount);
    d.set("character", dirt::characterId(s.dirt.character));
    if (s.dirt.fine) {
        Value f = Value::object();
        auto put = [&f](const char* k, const std::optional<double>& v) {
            if (v) f.set(k, *v);
        };
        put("tone", s.dirt.fine->tone);
        put("bite", s.dirt.fine->bite);
        put("bias", s.dirt.fine->bias);
        put("breakup", s.dirt.fine->breakup);
        put("sub", s.dirt.fine->sub);
        d.set("fine", std::move(f));
    } else {
        d.set("fine", Value());
    }
    o.set("dirt", std::move(d));
    Value g = Value::object();
    g.set("mode", toString(s.glide.mode));
    g.set("ms", s.glide.ms);
    g.set("sync", s.glide.sync);
    g.set("note", glideNoteLabel(s.glide.note));
    o.set("glide", std::move(g));
    Value mo = Value::object();
    Value mf = Value::object();
    mf.set("amount", s.master.filter.amount);
    mf.set("slope", s.master.filter.slope);
    mf.set("res", s.master.filter.res);
    mf.set("keepSub", s.master.filter.keepSub);
    mo.set("filter", std::move(mf));
    Value mw = Value::object();
    mw.set("amount", s.master.wide.amount);
    mw.set("xover", s.master.wide.xover);
    mw.set("monoCheck", s.master.wide.monoCheck);
    mo.set("wide", std::move(mw));
    Value mu = Value::object();
    mu.set("push", s.master.out.push);
    mu.set("mode", master::modeName(s.master.out.mode));
    mu.set("knee", s.master.out.knee);
    mu.set("release", s.master.out.release);
    mu.set("ceiling", s.master.out.ceiling);
    mo.set("out", std::move(mu));
    o.set("master", std::move(mo));
    o.set("outDb", s.outDb);
    o.set("playStyle", toString(s.playStyle));
    return o;
}

// ref/js/takes.js applyLength (U2)
LengthResult applyLength(const SoundSpec& spec, double L) {
    LengthResult r;
    r.pitch = spec.pitch;
    r.amp = spec.amp;
    r.ampHold = spec.ampHold;
    std::vector<Dot>& pitch = r.pitch;
    std::vector<Dot>& amp = r.amp;
    L = clamp(L, kLMin, kLMax);
    const double Eo = amp.back().t;  // the drawn end
    if (L >= Eo) {                   // as before: the last values hold to L
        r.length = L;
        return r;
    }
    double A = amp[0].t, gm = amp[0].v;  // the loudest dot, the first one if tied
    for (std::size_t i = 1; i < amp.size(); ++i)
        if (amp[i].v > gm) {
            gm = amp[i].v;
            A = amp[i].t;
        }
    double Lc = std::max(L, A + 10);
    if (Lc > Eo) Lc = Eo;  // a loudest dot less than 10 ms before the end: no stretch
    if (Eo > A) {
        const double f = (Lc - A) / (Eo - A);
        for (Dot& q : amp)
            if (q.t > A) q.t = A + (q.t - A) * f;  // curvatures kept
    }
    if (pitch.back().t > Lc + 1e-6) {  // pitch dots are not moved: the curve is cut at Lc, a dot is born there
        std::size_t s = 0;
        while (s + 2 < pitch.size() && Lc >= pitch[s + 1].t) ++s;
        const Dot a = pitch[s];
        const double u = (Lc - a.t) / (pitch[s + 1].t - a.t);
        const double v = evalRaw(pitch, true, Lc);
        pitch.resize(s + 1);
        if (Lc - a.t < kGap && s > 0) {
            pitch[s].t = Lc;
            pitch[s].v = v;
        } else {
            pitch[s].c = pitch[s].c * u;
            pitch.push_back(Dot{Lc, v, 0});
        }
    }
    r.length = Lc;
    return r;
}

double effectiveLength(const SoundSpec& spec) { return applyLength(spec, spec.length).length; }

// ref/js/takes.js baseKick + fromSpec + applySound (synth-dirt.html:161-177)
KickParams buildKick(const SoundSpec& spec) { return buildKick(spec, 0); }

KickParams buildKick(const SoundSpec& spec, int semi) {
    const LengthResult a = applyLength(spec, spec.length);
    KickParams p = defaults();
    p.name = "808";
    p.length = a.length;
    p.body.pitch = a.pitch;
    p.body.amp = a.amp;
    p.body.tune.mode = TuneMode::Free;
    p.body.shape = kSat;
    p.click.source = ClickSource::None;
    p.click.level = 0;
    p.sub.level = 0;
    p.drive.amount = 0;
    p.out.gain = kOutDb;
    // the layer (PLAN 3.6, takes.js applyLayer): the numbers go on p before normalize as in JS (same clamps); the sample does
    // not go through toJson (it would be base64-encoded per render): the click is Captured with the shared pointer after
    // normalize. A sample source without a sample is a silent hit (as off: click none, level 0).
    using HitSource = SoundSpec::Layer::Hit::Source;
    const SoundSpec::Layer& L = spec.layer;
    p.noise.level = L.noise.level;
    p.noise.type = L.noise.type;
    p.noise.freq = L.noise.freq;
    p.noise.freqEnd = L.noise.freqEnd;
    p.noise.sweep = L.noise.sweep;
    p.noise.q = L.noise.q;
    p.noise.attack = L.noise.attack;
    p.noise.hold = L.noise.hold;
    p.noise.decay = L.noise.decay;
    p.noise.seed = 1;
    // the plugin path (PLAN v3.1 C1): the levels of the lanes come from spec.mix and are put on after normalize
    const bool mixed = spec.mix.present;
    const double gHit = mixed ? laneGain(spec.mix.hit) : 0;
    const bool captured = !mixed && L.hit.source == HitSource::sample && L.hit.sample != nullptr;
    if (mixed ? gHit > 0 : (L.hit.source == HitSource::click || captured)) {
        p.click.source = ClickSource::Synth;  // Captured is set after normalize (normalize would decode the sample again)
        p.click.level = L.hit.level;          // mixed: replaced by gHit after normalize
        p.click.offset = L.hit.offset;
        p.click.hp = L.hit.hp;
        p.click.synth.noise = L.hit.click.noise;
        p.click.synth.blip = L.hit.click.blip;
        p.click.synth.decay = L.hit.click.decay;
        p.click.synth.tone = L.hit.click.tone;
        p.click.synth.pitch = L.hit.click.pitch;
    }
    KickParams k = normalize(toJson(p));  // B.normalize(p); doubles go through the Value unchanged
    if (captured) {
        k.click.source = ClickSource::Captured;
        k.click.captured = notePcm(L.hit.sample, L.hit.follow, semi, k.length);  // shared unless resampled for the note
    }

    // applySound (:173-177); not normalized again, as in the page
    k.body.wave = spec.wave;
    k.sub.follow = true;
    k.sub.amp = SubAmp::Body;
    k.sub.octave = spec.sub.octave;
    k.sub.level = spec.sub.on ? clamp(k.body.level * jsm::pow(10, spec.sub.db / 20), 0, 1) : 0;
    k.out.gain = kOutDb;
    // the plugin keys bend (C7) and layer.noise.len (C8); 0 / short = the old sound (renderK puts them back after normalize)
    k.body.bend = spec.bend;
    k.noise.whole = L.noise.len == SoundSpec::Layer::Noise::Len::note;
    if (mixed) {
        const SoundSpec::Mix& M = spec.mix;
        k.mixed = true;
        k.body.level = laneGain(M.body);
        k.body.fadeIn = std::max(k.body.fadeIn, 0.5);  // no click at the note start (owner: 0.5 ms fade-in)
        if (gHit > 0) {
            k.click.level = gHit;
            k.click.lp = L.hit.lp;
        }
        const double gSample = laneGain(M.sample);
        if (gSample > 0 && L.hit.sample != nullptr) {
            k.sample.level = gSample;
            k.sample.offset = M.sample.offset;
            k.sample.hp = M.sample.hp;
            k.sample.lp = M.sample.lp;
            k.sample.captured = notePcm(L.hit.sample, L.hit.follow, semi, k.length);
        }
        k.noise.level = laneGain(M.noise);
        k.sub.level = laneGain(M.sub);  // not times the body level
    }
    return k;
}

dirt::DirtParams dirtSet(const SoundSpec& spec) {
    json::Value raw = json::Value::object();
    raw.set("amount", spec.dirt.amount);
    raw.set("character", dirt::characterId(spec.dirt.character));
    if (spec.dirt.fine) {
        const DirtFineSpec& f = *spec.dirt.fine;
        auto put = [&raw](const char* k, const std::optional<double>& v) {
            if (v) raw.set(k, *v);
        };
        put("tone", f.tone);
        put("bite", f.bite);
        put("bias", f.bias);
        put("breakup", f.breakup);
        put("sub", f.sub);
    }
    return dirt::normalize(raw);
}

}  // namespace bd
