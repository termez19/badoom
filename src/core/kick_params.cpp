#include "core/kick_params.h"

#include <algorithm>
#include <cmath>

#include "core/jsmath.h"
#include "core/jsval.h"

namespace bd {

namespace {

using jsval::clamp;
using jsval::num;
using jsval::child;
using jsval::pick;
using jsval::section;

// kick.js:162-169
std::vector<Dot> cleanPoints(const json::Value* pts, std::string_view key, double lo, double hi, double len,
                             const std::vector<Dot>& def) {
    if (pts == nullptr || !pts->isArray() || pts->items().size() < 2) {
        std::vector<std::pair<Dot, bool>> tmp;
        for (Dot d : def) {
            d.t = clamp(d.t, 0, len);
            d.v = clamp(d.v, lo, hi);
            d.c = clamp(d.c, -1, 1);
            tmp.emplace_back(d, false);
        }
        return finishDots(std::move(tmp));
    }
    return readDots(*pts, key, lo, hi, len, false);
}

constexpr const char* kWaves[] = {"sine", "triangle", "saw", "square"};
constexpr const char* kTuneModes[] = {"free", "note"};
constexpr const char* kClickSources[] = {"none", "synth", "captured"};
constexpr const char* kSubAmps[] = {"body", "decay"};
constexpr const char* kDriveChars[] = {"soft", "hard", "asym"};
constexpr const char* kNoiseTypes[] = {"lp", "bp", "hp"};

Dot dot(double t, double v, double c) { return Dot{t, v, c}; }

}  // namespace

std::vector<Dot> finishDots(std::vector<std::pair<Dot, bool>> tmp, int* holdOut) {
    if (holdOut != nullptr) *holdOut = -1;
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

std::vector<Dot> readDots(const json::Value& arr, std::string_view key, double lo, double hi, double tMax, bool readHold,
                          int* holdOut) {
    std::vector<std::pair<Dot, bool>> tmp;
    for (const json::Value& p : arr.items()) {
        Dot d;
        d.t = clamp(num(child(&p, "t"), 0), 0, tMax);
        d.v = clamp(num(child(&p, key), lo), lo, hi);
        d.c = clamp(num(child(&p, "c"), 0), -1, 1);
        tmp.emplace_back(d, readHold && jsval::isTrue(child(&p, "hold")));
    }
    return finishDots(std::move(tmp), holdOut);
}

json::Value dotsJson(const std::vector<Dot>& dots, const char* key, int hold) {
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

const char* toString(Wave w) noexcept { return kWaves[static_cast<int>(w)]; }
const char* toString(TuneMode m) noexcept { return kTuneModes[static_cast<int>(m)]; }
const char* toString(ClickSource s) noexcept { return kClickSources[static_cast<int>(s)]; }
const char* toString(SubAmp a) noexcept { return kSubAmps[static_cast<int>(a)]; }
const char* toString(DriveCharacter c) noexcept { return kDriveChars[static_cast<int>(c)]; }
const char* toString(NoiseType t) noexcept { return kNoiseTypes[static_cast<int>(t)]; }

// kick.js:128-150
KickParams defaults() {
    KickParams p;
    p.body.pitch = {dot(0, 320, -0.6), dot(40, 62, -0.3), dot(400, 52, 0)};
    p.body.amp = {dot(0, 1, 0), dot(80, 0.85, -0.5), dot(500, 0, 0)};
    return p;
}

// kick.js:171-212
KickParams normalize(const json::Value& rawIn) {
    const json::Value* raw = rawIn.isObject() ? &rawIn : nullptr;
    const KickParams d = defaults();
    KickParams o = d;

    if (const std::string* nm = jsval::strOf(child(raw, "name"))) o.name = *nm;
    o.length = clamp(num(child(raw, "length"), 500), 30, 3000);

    {
        const json::Value* s = section(raw, "body");
        auto& b = o.body;
        b.wave = pick(child(s, "wave"), kWaves, Wave::Sine);
        b.level = clamp(num(child(s, "level"), 1), 0, 1);
        b.shape = clamp(num(child(s, "shape"), 0), 0, 1);
        b.phase = clamp(num(child(s, "phase"), 90), 0, 90);
        b.invert = jsval::truthy(child(s, "invert"), false);
        b.fadeIn = clamp(num(child(s, "fadeIn"), 0), 0, 3);
        b.pitch = cleanPoints(child(s, "pitch"), "f", 20, 5000, o.length, d.body.pitch);
        b.amp = cleanPoints(child(s, "amp"), "g", 0, 1, o.length, d.body.amp);
        const json::Value* t = section(s, "tune");
        b.tune.mode = pick(child(t, "mode"), kTuneModes, TuneMode::Free);
        const std::optional<double> pn = jsval::parseNote(child(t, "note"));
        b.tune.note = static_cast<int>(clamp(jsRound(pn && std::isfinite(*pn) ? *pn : 31), 12, 60));
        b.tune.keytrack = jsval::notFalse(child(t, "keytrack"));
        const json::Value* rv = child(t, "root");
        std::optional<double> rt;
        if (rv != nullptr && !rv->isNull()) rt = jsval::parseNote(rv);
        b.tune.root.reset();
        if (rt && std::isfinite(*rt)) b.tune.root = static_cast<int>(clamp(jsRound(*rt), 12, 60));
    }
    {
        const json::Value* s = section(raw, "click");
        auto& c = o.click;
        c.source = pick(child(s, "source"), kClickSources, ClickSource::Synth);  // kick.js:185
        c.captured.reset();
        if (c.source == ClickSource::Captured) {  // kick.js:186-187: captured without b64 is the synth click
            const json::Value* cap = section(s, "captured");
            const std::string* b64 = jsval::strOf(child(cap, "b64"));
            if (b64 != nullptr && !b64->empty()) {
                // kick.js:402-403: a missing or zero sr is 48 kHz; no frame cap (the page has none either)
                double sr = num(child(cap, "sr"), 0);
                if (sr == 0) sr = kEngineSr;
                if (sr >= 3000 && sr <= 768000) c.captured = makeSample(static_cast<int>(sr), *b64, std::string(), 0);
            }
            if (!c.captured) c.source = ClickSource::Synth;  // data that cannot decode to a sample: synth click
        }
        c.level = clamp(num(child(s, "level"), 0.4), 0, 1.5);
        c.offset = clamp(num(child(s, "offset"), 0), 0, 20);
        c.hp = clamp(num(child(s, "hp"), 20), 20, 5000);
        const json::Value* y = section(s, "synth");
        c.synth.noise = clamp(num(child(y, "noise"), 0.5), 0, 1);
        c.synth.blip = clamp(num(child(y, "blip"), 0.5), 0, 1);
        c.synth.decay = clamp(num(child(y, "decay"), 6), 0.5, 60);
        c.synth.tone = clamp(num(child(y, "tone"), 4000), 200, 16000);
        c.synth.pitch = clamp(num(child(y, "pitch"), 1500), 100, 5000);
    }
    {
        const json::Value* s = section(raw, "sub");
        o.sub.level = clamp(num(child(s, "level"), 0), 0, 1);
        o.sub.decay = clamp(num(child(s, "decay"), 400), 20, 3000);
        o.sub.octave = static_cast<int>(clamp(jsRound(num(child(s, "octave"), 0)), -2, 0) + 0.0);
        o.sub.follow = jsval::isTrue(child(s, "follow"));
        o.sub.amp = pick(child(s, "amp"), kSubAmps, SubAmp::Body);
    }
    {
        const json::Value* s = section(raw, "drive");
        o.drive.amount = clamp(num(child(s, "amount"), 0), 0, 1);
        o.drive.mix = clamp(num(child(s, "mix"), 1), 0, 1);
        o.drive.character = pick(child(s, "character"), kDriveChars, DriveCharacter::Soft);
    }
    {
        const json::Value* s = section(raw, "eq");
        const json::Value* lo = section(s, "low");
        const json::Value* hi = section(s, "high");
        const json::Value* be = section(s, "bell");
        o.eq.low.f = clamp(num(child(lo, "f"), 80), 20, 500);
        o.eq.low.g = clamp(num(child(lo, "g"), 0), -18, 18);
        o.eq.high.f = clamp(num(child(hi, "f"), 6000), 200, 16000);
        o.eq.high.g = clamp(num(child(hi, "g"), 0), -18, 18);
        o.eq.bell.f = clamp(num(child(be, "f"), 400), 30, 12000);
        o.eq.bell.g = clamp(num(child(be, "g"), 0), -18, 18);
        o.eq.bell.q = clamp(num(child(be, "q"), 1), 0.3, 10);
    }
    {
        const json::Value* s = section(raw, "out");
        o.out.gain = clamp(num(child(s, "gain"), 0), -36, 24);
        o.out.limit = jsval::notFalse(child(s, "limit"));
        o.out.ceiling = clamp(num(child(s, "ceiling"), -0.3), -12, 0);
    }
    {
        const json::Value* s = section(raw, "noise");
        auto& nz = o.noise;
        nz.level = clamp(num(child(s, "level"), 0), 0, 3);
        nz.hold = clamp(num(child(s, "hold"), 0), 0, 2000);
        nz.type = pick(child(s, "type"), kNoiseTypes, NoiseType::Bp);
        nz.freq = clamp(num(child(s, "freq"), 3000), 20, 20000);
        // kick.js:204: freqEnd is 3000 (the merged default) when missing, nz.freq only when present and not a number
        const json::Value* fe = child(s, "freqEnd");
        nz.freqEnd = clamp(fe == nullptr ? 3000 : num(fe, nz.freq), 20, 20000);
        nz.sweep = clamp(num(child(s, "sweep"), 30), 0, 2000);
        nz.q = clamp(num(child(s, "q"), 0.8), 0.3, 12);
        nz.attack = clamp(num(child(s, "attack"), 0.5), 0, 200);
        nz.decay = clamp(num(child(s, "decay"), 40), 1, 3000);
        nz.seed = static_cast<int>(clamp(jsRound(num(child(s, "seed"), 1)), 1, 9999));
    }
    {
        const json::Value* s = section(raw, "rumble");
        auto& ru = o.rumble;
        ru.level = clamp(num(child(s, "level"), 0), 0, 3);
        ru.hold = clamp(num(child(s, "hold"), 0), 0, 2000);
        ru.tone = clamp(num(child(s, "tone"), 1.4), 0.5, 4);
        ru.width = clamp(num(child(s, "width"), 1.3), 0.3, 4);
        ru.delay = clamp(num(child(s, "delay"), 40), 0, 1000);
        ru.attack = clamp(num(child(s, "attack"), 60), 0, 1000);
        ru.decay = clamp(num(child(s, "decay"), 600), 20, 4000);
        ru.drive = clamp(num(child(s, "drive"), 0), 0, 1);
        ru.seed = static_cast<int>(clamp(jsRound(num(child(s, "seed"), 7)), 1, 9999));
    }
    return o;
}

json::Value toJson(const KickParams& p) {
    using json::Value;
    Value o = Value::object();
    o.set("name", p.name);
    o.set("length", p.length);

    Value body = Value::object();
    body.set("level", p.body.level);
    body.set("wave", toString(p.body.wave));
    body.set("shape", p.body.shape);
    body.set("phase", p.body.phase);
    body.set("invert", p.body.invert);
    body.set("fadeIn", p.body.fadeIn);
    body.set("pitch", dotsJson(p.body.pitch, "f"));
    body.set("amp", dotsJson(p.body.amp, "g"));
    Value tune = Value::object();
    tune.set("mode", toString(p.body.tune.mode));
    tune.set("note", p.body.tune.note);
    tune.set("keytrack", p.body.tune.keytrack);
    tune.set("root", p.body.tune.root ? Value(*p.body.tune.root) : Value());
    body.set("tune", std::move(tune));
    o.set("body", std::move(body));

    Value click = Value::object();
    click.set("source", toString(p.click.source));
    click.set("level", p.click.level);
    click.set("offset", p.click.offset);
    click.set("hp", p.click.hp);
    Value cs = Value::object();
    cs.set("noise", p.click.synth.noise);
    cs.set("blip", p.click.synth.blip);
    cs.set("decay", p.click.synth.decay);
    cs.set("tone", p.click.synth.tone);
    cs.set("pitch", p.click.synth.pitch);
    click.set("synth", std::move(cs));
    if (p.click.captured) {
        Value cap = Value::object();
        cap.set("sr", p.click.captured->srcSr);
        cap.set("b64", p.click.captured->b64);
        click.set("captured", std::move(cap));
    } else {
        click.set("captured", Value());
    }
    o.set("click", std::move(click));

    Value sub = Value::object();
    sub.set("level", p.sub.level);
    sub.set("decay", p.sub.decay);
    sub.set("octave", p.sub.octave);
    sub.set("follow", p.sub.follow);
    sub.set("amp", toString(p.sub.amp));
    o.set("sub", std::move(sub));

    Value drive = Value::object();
    drive.set("amount", p.drive.amount);
    drive.set("character", toString(p.drive.character));
    drive.set("mix", p.drive.mix);
    o.set("drive", std::move(drive));

    Value eq = Value::object();
    auto shelf = [](const KickParams::Eq::Shelf& s) {
        Value v = Value::object();
        v.set("f", s.f);
        v.set("g", s.g);
        return v;
    };
    eq.set("low", shelf(p.eq.low));
    eq.set("high", shelf(p.eq.high));
    Value bell = Value::object();
    bell.set("f", p.eq.bell.f);
    bell.set("g", p.eq.bell.g);
    bell.set("q", p.eq.bell.q);
    eq.set("bell", std::move(bell));
    o.set("eq", std::move(eq));

    Value out = Value::object();
    out.set("gain", p.out.gain);
    out.set("limit", p.out.limit);
    out.set("ceiling", p.out.ceiling);
    o.set("out", std::move(out));

    Value nz = Value::object();
    nz.set("level", p.noise.level);
    nz.set("type", toString(p.noise.type));
    nz.set("freq", p.noise.freq);
    nz.set("freqEnd", p.noise.freqEnd);
    nz.set("sweep", p.noise.sweep);
    nz.set("q", p.noise.q);
    nz.set("attack", p.noise.attack);
    nz.set("hold", p.noise.hold);
    nz.set("decay", p.noise.decay);
    nz.set("seed", p.noise.seed);
    o.set("noise", std::move(nz));

    Value ru = Value::object();
    ru.set("level", p.rumble.level);
    ru.set("tone", p.rumble.tone);
    ru.set("width", p.rumble.width);
    ru.set("delay", p.rumble.delay);
    ru.set("attack", p.rumble.attack);
    ru.set("hold", p.rumble.hold);
    ru.set("decay", p.rumble.decay);
    ru.set("drive", p.rumble.drive);
    ru.set("seed", p.rumble.seed);
    o.set("rumble", std::move(ru));
    return o;
}

}  // namespace bd
