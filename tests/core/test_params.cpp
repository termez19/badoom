// params_: KickParams / DirtParams normalize with the JS semantics, SoundSpec JSON, applyLength, buildKick.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <string>

#include "core/dirt_params.h"
#include "core/json.h"
#include "core/jsmath.h"
#include "core/kick_params.h"
#include "core/sound_spec.h"

namespace {

bd::json::Value J(const std::string& text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    INFO(err);
    REQUIRE(err.empty());
    return v;
}

bd::KickParams K(const std::string& text) { return bd::normalize(J(text)); }
bd::dirt::DirtParams D(const std::string& text) { return bd::dirt::normalize(J(text)); }

}  // namespace

TEST_CASE("params_kick_defaults", "[params]") {
    const bd::KickParams d = bd::defaults();
    REQUIRE(d.name == "Init");
    REQUIRE(d.length == 500);
    REQUIRE(d.body.pitch.size() == 3);
    REQUIRE(d.body.pitch[0] == bd::Dot{0, 320, -0.6});
    REQUIRE(d.body.pitch[2] == bd::Dot{400, 52, 0});
    REQUIRE(d.body.amp.size() == 3);
    REQUIRE(d.body.amp[1] == bd::Dot{80, 0.85, -0.5});
    REQUIRE(d.body.tune.note == 31);
    REQUIRE(d.body.tune.keytrack);
    REQUIRE_FALSE(d.body.tune.root.has_value());
    REQUIRE(d.click.source == bd::ClickSource::Synth);
    REQUIRE(d.click.synth.pitch == 1500);
    REQUIRE(d.out.ceiling == -0.3);
    REQUIRE(d.noise.seed == 1);
    REQUIRE(d.rumble.seed == 7);

    // normalize of nothing / a non-object is the defaults, and the JSON form is stable
    for (const char* text : {"{}", "null", "5", "[]", "\"x\""}) {
        const bd::KickParams n = K(text);
        REQUIRE(bd::json::write(bd::toJson(n)) == bd::json::write(bd::toJson(d)));
    }
    const bd::json::Value j = bd::toJson(d);
    REQUIRE(j.obj("click").has("captured"));
    REQUIRE(j.obj("click").obj("captured").isNull());
    REQUIRE(j.obj("body").obj("tune").has("root"));
    REQUIRE(j.obj("body").arr("pitch").size() == 3);
    REQUIRE(j.obj("body").arr("pitch")[0].num("f") == 320);
    REQUIRE(j.obj("body").arr("amp")[0].num("g") == 1);
}

TEST_CASE("params_kick_normalize_is_idempotent", "[params]") {
    const char* inputs[] = {
        R"({"length":9999,"body":{"level":7,"phase":-4,"wave":"saw","tune":{"mode":"note","note":"C2","root":"A1"}},"sub":{"level":3,"octave":-1.4,"follow":true,"amp":"decay"}})",
        R"({"noise":{"level":2,"type":"hp","freq":10,"freqEnd":99999,"seed":123456},"rumble":{"seed":0.4}})",
        R"({"out":{"limit":false,"gain":-99},"drive":{"character":"asym","amount":4},"eq":{"bell":{"q":0}}})",
    };
    for (const char* text : inputs) {
        const bd::KickParams a = K(text);
        const bd::KickParams b = bd::normalize(bd::toJson(a));
        REQUIRE(bd::json::write(bd::toJson(a)) == bd::json::write(bd::toJson(b)));
    }
}

TEST_CASE("params_kick_ranges_clamp", "[params]") {
    const bd::KickParams lo = K(R"({"length":-5,"body":{"level":-1,"shape":-1,"phase":-1,"fadeIn":-1,"tune":{"note":0,"root":0}},
        "click":{"level":-1,"offset":-1,"hp":0,"synth":{"noise":-1,"blip":-1,"decay":0,"tone":0,"pitch":0}},
        "sub":{"level":-1,"decay":0,"octave":-9},"drive":{"amount":-1,"mix":-1},
        "eq":{"low":{"f":0,"g":-99},"high":{"f":0,"g":-99},"bell":{"f":0,"g":-99,"q":0}},
        "out":{"gain":-99,"ceiling":-99},
        "noise":{"level":-1,"freq":0,"freqEnd":0,"sweep":-1,"q":0,"attack":-1,"hold":-1,"decay":0,"seed":-5},
        "rumble":{"level":-1,"tone":0,"width":0,"delay":-1,"attack":-1,"hold":-1,"decay":0,"drive":-1,"seed":-5}})");
    REQUIRE(lo.length == 30);
    REQUIRE(lo.body.level == 0);
    REQUIRE(lo.body.shape == 0);
    REQUIRE(lo.body.phase == 0);
    REQUIRE(lo.body.fadeIn == 0);
    REQUIRE(lo.body.tune.note == 12);
    REQUIRE(lo.body.tune.root.value() == 12);
    REQUIRE(lo.click.level == 0);
    REQUIRE(lo.click.hp == 20);
    REQUIRE(lo.click.synth.decay == 0.5);
    REQUIRE(lo.click.synth.tone == 200);
    REQUIRE(lo.click.synth.pitch == 100);
    REQUIRE(lo.sub.decay == 20);
    REQUIRE(lo.sub.octave == -2);
    REQUIRE(lo.eq.low.f == 20);
    REQUIRE(lo.eq.low.g == -18);
    REQUIRE(lo.eq.high.f == 200);
    REQUIRE(lo.eq.bell.f == 30);
    REQUIRE(lo.eq.bell.q == 0.3);
    REQUIRE(lo.out.gain == -36);
    REQUIRE(lo.out.ceiling == -12);
    REQUIRE(lo.noise.freq == 20);
    REQUIRE(lo.noise.freqEnd == 20);
    REQUIRE(lo.noise.q == 0.3);
    REQUIRE(lo.noise.decay == 1);
    REQUIRE(lo.noise.seed == 1);
    REQUIRE(lo.rumble.tone == 0.5);
    REQUIRE(lo.rumble.width == 0.3);
    REQUIRE(lo.rumble.decay == 20);
    REQUIRE(lo.rumble.seed == 1);

    const bd::KickParams hi = K(R"({"length":1e9,"body":{"level":9,"shape":9,"phase":999,"fadeIn":99,"tune":{"note":999,"root":999}},
        "click":{"level":9,"offset":99,"hp":99999,"synth":{"noise":9,"blip":9,"decay":999,"tone":99999,"pitch":99999}},
        "sub":{"level":9,"decay":99999,"octave":9},"drive":{"amount":9,"mix":9},
        "eq":{"low":{"f":9999,"g":99},"high":{"f":99999,"g":99},"bell":{"f":99999,"g":99,"q":99}},
        "out":{"gain":99,"ceiling":99},
        "noise":{"level":9,"freq":99999,"freqEnd":99999,"sweep":9999,"q":99,"attack":999,"hold":9999,"decay":99999,"seed":99999},
        "rumble":{"level":9,"tone":99,"width":99,"delay":9999,"attack":9999,"hold":9999,"decay":99999,"drive":9,"seed":99999}})");
    REQUIRE(hi.length == 3000);
    REQUIRE(hi.body.level == 1);
    REQUIRE(hi.body.phase == 90);
    REQUIRE(hi.body.fadeIn == 3);
    REQUIRE(hi.body.tune.note == 60);
    REQUIRE(hi.body.tune.root.value() == 60);
    REQUIRE(hi.click.level == 1.5);
    REQUIRE(hi.click.offset == 20);
    REQUIRE(hi.click.hp == 5000);
    REQUIRE(hi.click.synth.decay == 60);
    REQUIRE(hi.click.synth.tone == 16000);
    REQUIRE(hi.click.synth.pitch == 5000);
    REQUIRE(hi.sub.decay == 3000);
    REQUIRE(hi.sub.octave == 0);
    REQUIRE(hi.eq.low.f == 500);
    REQUIRE(hi.eq.low.g == 18);
    REQUIRE(hi.eq.high.f == 16000);
    REQUIRE(hi.eq.bell.f == 12000);
    REQUIRE(hi.eq.bell.q == 10);
    REQUIRE(hi.out.gain == 24);
    REQUIRE(hi.out.ceiling == 0);
    REQUIRE(hi.noise.level == 3);
    REQUIRE(hi.noise.freq == 20000);
    REQUIRE(hi.noise.freqEnd == 20000);
    REQUIRE(hi.noise.sweep == 2000);
    REQUIRE(hi.noise.q == 12);
    REQUIRE(hi.noise.attack == 200);
    REQUIRE(hi.noise.hold == 2000);
    REQUIRE(hi.noise.decay == 3000);
    REQUIRE(hi.noise.seed == 9999);
    REQUIRE(hi.rumble.tone == 4);
    REQUIRE(hi.rumble.width == 4);
    REQUIRE(hi.rumble.delay == 1000);
    REQUIRE(hi.rumble.attack == 1000);
    REQUIRE(hi.rumble.hold == 2000);
    REQUIRE(hi.rumble.decay == 4000);
    REQUIRE(hi.rumble.drive == 1);
    REQUIRE(hi.rumble.seed == 9999);
}

TEST_CASE("params_kick_nan_and_wrong_types", "[params]") {
    const bd::KickParams d = bd::defaults();
    // NaN and infinity (only reachable through a Value built in code) fall back to the default
    bd::json::Value raw = bd::json::Value::object();
    raw.set("length", std::numeric_limits<double>::quiet_NaN());
    bd::json::Value body = bd::json::Value::object();
    body.set("level", std::numeric_limits<double>::infinity());
    body.set("shape", -std::numeric_limits<double>::infinity());
    raw.set("body", body);
    const bd::KickParams n = bd::normalize(raw);
    REQUIRE(n.length == 500);
    REQUIRE(n.body.level == 1);
    REQUIRE(n.body.shape == 0);

    // a string / bool / null / object where a number is expected is the default
    const bd::KickParams t = K(R"({"length":"900","body":{"level":true,"shape":null,"phase":[1],"fadeIn":{}},
        "click":{"level":"x"},"noise":{"q":false},"rumble":{"decay":"3"}})");
    REQUIRE(t.length == d.length);
    REQUIRE(t.body.level == d.body.level);
    REQUIRE(t.body.shape == d.body.shape);
    REQUIRE(t.body.phase == d.body.phase);
    REQUIRE(t.body.fadeIn == d.body.fadeIn);
    REQUIRE(t.click.level == d.click.level);
    REQUIRE(t.noise.q == d.noise.q);
    REQUIRE(t.rumble.decay == d.rumble.decay);

    // a section that is not an object is the defaults of the section
    const bd::KickParams s = K(R"({"body":5,"click":[1,2],"sub":"x","eq":null,"out":true,"noise":3,"rumble":"r"})");
    REQUIRE(bd::json::write(bd::toJson(s)) == bd::json::write(bd::toJson(d)));

    // unknown enum strings
    const bd::KickParams e = K(R"({"body":{"wave":"noise","tune":{"mode":"x"}},"click":{"source":"zzz"},
        "sub":{"amp":"x"},"drive":{"character":"x"},"noise":{"type":"x"}})");
    REQUIRE(e.body.wave == bd::Wave::Sine);
    REQUIRE(e.body.tune.mode == bd::TuneMode::Free);
    REQUIRE(e.click.source == bd::ClickSource::Synth);
    REQUIRE(e.sub.amp == bd::SubAmp::Body);
    REQUIRE(e.drive.character == bd::DriveCharacter::Soft);
    REQUIRE(e.noise.type == bd::NoiseType::Bp);
}

TEST_CASE("params_kick_dot_rules", "[params]") {
    const bd::KickParams d = bd::defaults();
    // fewer than 2 dots: the default curve (kick.js:162-163)
    for (const char* text : {R"({"body":{"pitch":[]}})", R"({"body":{"pitch":[{"t":5,"f":100}]}})", R"({"body":{"pitch":5}})",
                             R"({"body":{"pitch":null}})"}) {
        const bd::KickParams p = K(text);
        REQUIRE(p.body.pitch == d.body.pitch);
    }
    // the default curve is clamped by the length too
    {
        const bd::KickParams p = K(R"({"length":100,"body":{"amp":[]}})");
        REQUIRE(p.body.amp.size() == 3);
        REQUIRE(p.body.amp[1].t == 80);
        REQUIRE(p.body.amp[2].t == 100);
    }
    // t is clamped by the length BEFORE the sort, ties keep the input order, the first dot gets t = 0, c and f are clamped
    {
        const bd::KickParams p =
            K(R"({"length":100,"body":{"pitch":[{"t":300,"f":50},{"t":50,"f":100,"c":2},{"t":50,"f":200,"c":-2}]}})");
        REQUIRE(p.body.pitch.size() == 3);
        REQUIRE(p.body.pitch[0] == bd::Dot{0, 100, 1});
        REQUIRE(p.body.pitch[1] == bd::Dot{50, 200, -1});
        REQUIRE(p.body.pitch[2] == bd::Dot{100, 50, 0});
    }
    // two dots past the length end up at the length in input order (stable)
    {
        const bd::KickParams p = K(R"({"length":100,"body":{"amp":[{"t":500,"g":0.3},{"t":900,"g":0.6}]}})");
        REQUIRE(p.body.amp[0] == bd::Dot{0, 0.3, 0});
        REQUIRE(p.body.amp[1] == bd::Dot{100, 0.6, 0});
    }
    // more than 8: sorted first, then the first 8 stay
    {
        std::string dots;
        for (int i = 9; i >= 0; --i) dots += std::string(i == 9 ? "" : ",") + "{\"t\":" + std::to_string(i * 10) + ",\"f\":" + std::to_string(100 + i) + "}";
        const bd::KickParams p = K("{\"length\":500,\"body\":{\"pitch\":[" + dots + "]}}");
        REQUIRE(p.body.pitch.size() == 8);
        REQUIRE(p.body.pitch.front() == bd::Dot{0, 100, 0});
        REQUIRE(p.body.pitch.back() == bd::Dot{70, 107, 0});
    }
    // missing keys inside a dot: t 0, f = the lower bound (20), g = 0, c 0; a non-object dot too
    {
        const bd::KickParams p = K(R"({"body":{"pitch":[{"t":10},7,{"t":30,"f":"x"}],"amp":[{},{"t":5}]}})");
        REQUIRE(p.body.pitch.size() == 3);
        REQUIRE(p.body.pitch[0] == bd::Dot{0, 20, 0});
        REQUIRE(p.body.pitch[1] == bd::Dot{10, 20, 0});
        REQUIRE(p.body.pitch[2] == bd::Dot{30, 20, 0});
        REQUIRE(p.body.amp[0] == bd::Dot{0, 0, 0});
        REQUIRE(p.body.amp[1] == bd::Dot{5, 0, 0});
    }
    // f and g ranges
    {
        const bd::KickParams p = K(R"({"body":{"pitch":[{"t":0,"f":1},{"t":10,"f":99999}],"amp":[{"t":0,"g":-1},{"t":10,"g":3}]}})");
        REQUIRE(p.body.pitch[0].v == 20);
        REQUIRE(p.body.pitch[1].v == 5000);
        REQUIRE(p.body.amp[0].v == 0);
        REQUIRE(p.body.amp[1].v == 1);
    }
}

TEST_CASE("params_kick_misc_semantics", "[params]") {
    // note names (kick.js:33-41): C-1 = 0, C1 = 24, A4 = 69
    REQUIRE(K(R"({"body":{"tune":{"note":"C1"}}})").body.tune.note == 24);
    REQUIRE(K(R"({"body":{"tune":{"note":" g#1 "}}})").body.tune.note == 32);
    REQUIRE(K(R"({"body":{"tune":{"note":"Eb2"}}})").body.tune.note == 39);
    REQUIRE(K(R"({"body":{"tune":{"note":"nope"}}})").body.tune.note == 31);
    REQUIRE(K(R"({"body":{"tune":{"note":null}}})").body.tune.note == 31);
    REQUIRE(K(R"({"body":{"tune":{"note":24.5}}})").body.tune.note == 25);
    REQUIRE(K(R"({"body":{"tune":{"note":24.4}}})").body.tune.note == 24);
    // tune.root: null stays null, a string or number is clamped, garbage is null
    REQUIRE_FALSE(K(R"({"body":{"tune":{"root":null}}})").body.tune.root.has_value());
    REQUIRE(K(R"({"body":{"tune":{"root":"A1"}}})").body.tune.root.value() == 33);
    REQUIRE(K(R"({"body":{"tune":{"root":40.5}}})").body.tune.root.value() == 41);
    REQUIRE_FALSE(K(R"({"body":{"tune":{"root":"zz"}}})").body.tune.root.has_value());
    REQUIRE_FALSE(K(R"({"body":{"tune":{"root":true}}})").body.tune.root.has_value());
    // keytrack and limit: everything except an explicit false is true; follow: only true; invert: JS truthiness
    REQUIRE(K(R"({"body":{"tune":{"keytrack":0}}})").body.tune.keytrack);
    REQUIRE_FALSE(K(R"({"body":{"tune":{"keytrack":false}}})").body.tune.keytrack);
    REQUIRE(K(R"({"out":{"limit":null}})").out.limit);
    REQUIRE_FALSE(K(R"({"out":{"limit":false}})").out.limit);
    REQUIRE_FALSE(K(R"({"sub":{"follow":1}})").sub.follow);
    REQUIRE(K(R"({"sub":{"follow":true}})").sub.follow);
    REQUIRE(K(R"({"body":{"invert":1}})").body.invert);
    REQUIRE(K(R"({"body":{"invert":"x"}})").body.invert);
    REQUIRE_FALSE(K(R"({"body":{"invert":""}})").body.invert);
    REQUIRE_FALSE(K(R"({"body":{"invert":0}})").body.invert);
    // sub.octave: Math.round (half up), clamped; -0 becomes 0
    REQUIRE(K(R"({"sub":{"octave":-0.5}})").sub.octave == 0);
    REQUIRE(K(R"({"sub":{"octave":-1.5}})").sub.octave == -1);
    REQUIRE(K(R"({"sub":{"octave":-1.6}})").sub.octave == -2);
    REQUIRE(K(R"({"sub":{"octave":3}})").sub.octave == 0);
    // seeds: Math.round after the clamp
    REQUIRE(K(R"({"noise":{"seed":2.5}})").noise.seed == 3);
    REQUIRE(K(R"({"rumble":{"seed":0.2}})").rumble.seed == 1);
    // 'captured' has no audio here: it is the synth click, with or without b64
    REQUIRE(K(R"({"click":{"source":"captured"}})").click.source == bd::ClickSource::Synth);
    REQUIRE(K(R"({"click":{"source":"captured","captured":{"b64":"AAAA"}}})").click.source == bd::ClickSource::Synth);
    REQUIRE(K(R"({"click":{"source":"none"}})").click.source == bd::ClickSource::None);
    // noise.freqEnd (kick.js:204): missing = 3000 (the merged default), not the freq; present non-number = freq
    REQUIRE(K(R"({"noise":{"freq":500}})").noise.freqEnd == 3000);
    REQUIRE(K(R"({"noise":{"freq":500,"freqEnd":"x"}})").noise.freqEnd == 500);
    REQUIRE(K(R"({"noise":{"freq":500,"freqEnd":null}})").noise.freqEnd == 500);
    REQUIRE(K(R"({"noise":{"freq":500,"freqEnd":700}})").noise.freqEnd == 700);
    // name: kept when a string
    REQUIRE(K(R"({"name":"Thud"})").name == "Thud");
    REQUIRE(K(R"({"name":5})").name == "Init");
    // sub.level and out.gain are plain numbers
    REQUIRE(K(R"({"sub":{"level":0.25,"octave":-1,"follow":true,"amp":"decay"}})").sub.amp == bd::SubAmp::Decay);
}

TEST_CASE("params_dirt_characters_table", "[params]") {
    using namespace bd::dirt;
    REQUIRE(kCharacterCount == 6);
    const char* ids[] = {"ember", "fist", "torn", "snarl", "disrespect", "damn"};
    for (int i = 0; i < kCharacterCount; ++i) {
        REQUIRE(std::string(characterId(static_cast<Character>(i))) == ids[i]);
        Character c;
        REQUIRE(parseCharacter(ids[i], c));
        REQUIRE(static_cast<int>(c) == i);
    }
    Character c = Character::Torn;
    REQUIRE_FALSE(parseCharacter("EMBER", c));
    REQUIRE_FALSE(parseCharacter("", c));
    REQUIRE(c == Character::Torn);

    // dirt.js:45-66 spot values
    const CharacterDef& torn = characterDef(Character::Torn);
    REQUIRE(torn.drive == 27);
    REQUIRE(torn.bend == 1.4);
    REQUIRE(torn.droop == 0.4);
    REQUIRE(torn.lp == 5200);
    REQUIRE(torn.shelf == 2);
    REQUIRE(torn.heat == 3);
    REQUIRE(torn.dc == 0.3);
    REQUIRE(torn.skew == 0.3);
    REQUIRE(torn.rect == 0);
    REQUIRE(torn.curve == CurveKind::ClipK);
    REQUIRE(torn.curveK == 0.14);
    REQUIRE_FALSE(torn.usesDrive);
    REQUIRE(torn.def == Fine{0, 0.7, 0.3, 0.55, 0.45});
    const CharacterDef& damn = characterDef(Character::Damn);
    REQUIRE(damn.heat == 4);
    REQUIRE(damn.usesDrive);
    REQUIRE(damn.curve == CurveKind::Damn);
    REQUIRE(damn.lp == 14000);
    REQUIRE(damn.def == Fine{0.15, 0.85, 0.5, 0.35, 0.5});
    const CharacterDef& ember = characterDef(Character::Ember);
    REQUIRE(ember.curve == CurveKind::Soft);
    REQUIRE(ember.heat == 0);
    REQUIRE(ember.dc == 0.45);
    REQUIRE(characterDef(Character::Fist).curveK == 0.07);
    REQUIRE(characterDef(Character::Fist).drive == 30);
    REQUIRE(characterDef(Character::Snarl).curve == CurveKind::Fold);
    REQUIRE(characterDef(Character::Snarl).drive == 10.5);
    REQUIRE(characterDef(Character::Disrespect).rect == 0.45);
    REQUIRE(characterDef(Character::Disrespect).skew == 0.62);
    REQUIRE(characterDef(Character::Disrespect).curveK == 0.1);
}

TEST_CASE("params_dirt_normalize", "[params]") {
    using namespace bd::dirt;
    // defaults: torn, amount 0, its fine controls, seed 7
    for (const char* text : {"{}", "null", "3"}) {
        const DirtParams p = D(text);
        REQUIRE(p.amount == 0);
        REQUIRE(p.character == Character::Torn);
        REQUIRE(p.tone == 0);
        REQUIRE(p.bite == 0.7);
        REQUIRE(p.bias == 0.3);
        REQUIRE(p.breakup == 0.55);
        REQUIRE(p.sub == 0.45);
        REQUIRE(p.seed == 7);
    }
    // missing fine controls take the character's defaults
    const DirtParams dm = D(R"({"amount":0.5,"character":"damn"})");
    REQUIRE(dm.tone == 0.15);
    REQUIRE(dm.bite == 0.85);
    REQUIRE(dm.sub == 0.5);
    // a value that is not a number is the default of the character; unknown character is torn
    const DirtParams w = D(R"({"character":"snarl","tone":"x","bite":null,"bias":true,"sub":[1]})");
    REQUIRE(w.character == Character::Snarl);
    REQUIRE(w.tone == 0);
    REQUIRE(w.bite == 0.75);
    REQUIRE(w.bias == 0.1);
    REQUIRE(w.sub == 0.6);
    REQUIRE(D(R"({"character":"nope","bite":0.1})").character == Character::Torn);
    REQUIRE(D(R"({"character":5})").character == Character::Torn);
    // clamps
    const DirtParams hi = D(R"({"amount":4,"tone":9,"bite":9,"bias":9,"breakup":9,"sub":9,"seed":99999})");
    REQUIRE(hi.amount == 1);
    REQUIRE(hi.tone == 1);
    REQUIRE(hi.bite == 1);
    REQUIRE(hi.bias == 1);
    REQUIRE(hi.breakup == 1);
    REQUIRE(hi.sub == 1);
    REQUIRE(hi.seed == 9999);
    const DirtParams lo = D(R"({"amount":-4,"tone":-9,"bite":-9,"bias":-9,"breakup":-9,"sub":-9,"seed":-3})");
    REQUIRE(lo.amount == 0);
    REQUIRE(lo.tone == -1);
    REQUIRE(lo.bite == 0);
    REQUIRE(lo.seed == 1);
    REQUIRE(D(R"({"seed":2.5})").seed == 3);
    // NaN
    bd::json::Value raw = bd::json::Value::object();
    raw.set("amount", std::numeric_limits<double>::quiet_NaN());
    raw.set("tone", std::numeric_limits<double>::infinity());
    const DirtParams n = normalize(raw);
    REQUIRE(n.amount == 0);
    REQUIRE(n.tone == 0);
    // JSON form and defaults()
    REQUIRE(bd::json::write(toJson(defaults())) ==
            R"({"amount":0,"character":"torn","tone":0,"bite":0.7,"bias":0.3,"breakup":0.55,"sub":0.45,"seed":7})");
    REQUIRE(defaults(Character::Ember).bias == 0.25);
    const DirtParams again = normalize(toJson(hi));
    REQUIRE(bd::json::write(toJson(again)) == bd::json::write(toJson(hi)));
}

namespace {

// The canonical text (json::write of a SoundSpec): key order of PLAN 4.1, then playStyle.
const char* kFactoryText =
    R"({"version":2,"pitch":[{"t":0,"f":110,"c":-0.55},{"t":60,"f":60,"c":-0.35},{"t":200,"f":55,"c":0}],)"
    R"("amp":[{"t":0,"g":1,"c":0},{"t":200,"g":0.9,"c":-0.2,"hold":true},{"t":820,"g":0.32,"c":-0.3},{"t":1200,"g":0,"c":0}],)"
    R"("release":{"mode":"time","ms":100,"c":-0.3},)"
    R"("layer":{"noise":{"level":0,"type":"bp","freq":3000,"freqEnd":3000,"sweep":30,"q":0.8,"attack":0.5,"hold":0,"decay":40},"hit":{"source":"off","level":0.4,"offset":0,"hp":20,"follow":false,"click":{"noise":0.5,"blip":0.5,"decay":6,"tone":4000,"pitch":1500},"sample":null}},)"
    R"("length":1200,"wave":"sine","sub":{"on":true,"db":-6,"octave":0},)"
    R"("dirt":{"amount":0,"character":"torn","fine":null},"glide":{"mode":"legato","ms":90,"sync":false,"note":"1/16"},"master":{"filter":{"amount":0,"slope":12,"res":0,"keepSub":false},"wide":{"amount":0,"xover":1500,"monoCheck":false},"out":{"push":0,"mode":"limit","knee":0.35,"release":60,"ceiling":-0.3}},"outDb":0,"playStyle":"note"})";

// legacy808(): the step-2 sound (version 1, no hold mark, release curve); what an empty or partial JSON loads as.
const char* kLegacyText =
    R"({"version":1,"pitch":[{"t":0,"f":110,"c":-0.55},{"t":60,"f":60,"c":-0.35},{"t":200,"f":55,"c":0}],)"
    R"("amp":[{"t":0,"g":1,"c":0},{"t":200,"g":0.9,"c":-0.2},{"t":820,"g":0.32,"c":-0.3},{"t":1200,"g":0,"c":0}],)"
    R"("release":{"mode":"curve","ms":100,"c":-0.3},)"
    R"("layer":{"noise":{"level":0,"type":"bp","freq":3000,"freqEnd":3000,"sweep":30,"q":0.8,"attack":0.5,"hold":0,"decay":40},"hit":{"source":"off","level":0.4,"offset":0,"hp":20,"follow":false,"click":{"noise":0.5,"blip":0.5,"decay":6,"tone":4000,"pitch":1500},"sample":null}},)"
    R"("length":1200,"wave":"sine","sub":{"on":true,"db":-6,"octave":0},)"
    R"("dirt":{"amount":0,"character":"torn","fine":null},"glide":{"mode":"legato","ms":90,"sync":false,"note":"1/16"},"master":{"filter":{"amount":0,"slope":12,"res":0,"keepSub":false},"wide":{"amount":0,"xover":1500,"monoCheck":false},"out":{"push":0,"mode":"limit","knee":0.35,"release":60,"ceiling":-0.3}},"outDb":0,"playStyle":"note"})";

}  // namespace

TEST_CASE("params_sound_spec_roundtrip_byte_identical", "[params]") {
    // factory808 writes exactly the canonical text
    REQUIRE(bd::json::write(bd::toJson(bd::factory808())) == kFactoryText);
    // read -> write is byte identical
    const bd::SoundSpec s = bd::fromJson(J(kFactoryText));
    REQUIRE(bd::json::write(bd::toJson(s)) == kFactoryText);

    // a spec with every setting off the default, fine overrides and trigger style
    const std::string other =
        R"({"version":2,"pitch":[{"t":0,"f":180,"c":-0.6},{"t":40,"f":62,"c":-0.4},{"t":700,"f":48,"c":0}],)"
        R"("amp":[{"t":0,"g":0.8,"c":0},{"t":25,"g":1,"c":0},{"t":200,"g":0.7,"c":-0.3},{"t":500,"g":0.3,"c":-0.3},{"t":900,"g":0,"c":0}],)"
        R"("release":{"mode":"time","ms":250,"c":0.4},)"
        R"("layer":{"noise":{"level":0,"type":"bp","freq":3000,"freqEnd":3000,"sweep":30,"q":0.8,"attack":0.5,"hold":0,"decay":40},"hit":{"source":"off","level":0.4,"offset":0,"hp":20,"follow":false,"click":{"noise":0.5,"blip":0.5,"decay":6,"tone":4000,"pitch":1500},"sample":null}},)"
        R"("length":900,"wave":"saw","sub":{"on":false,"db":-12.5,"octave":-2},)"
        R"("dirt":{"amount":0.6,"character":"damn","fine":{"tone":0.4,"bite":0.6,"bias":0.1,"breakup":0.2,"sub":0.5}},)"
        R"("glide":{"mode":"always","ms":250,"sync":false,"note":"1/16"},"master":{"filter":{"amount":-0.5,"slope":24,"res":0.3,"keepSub":true},"wide":{"amount":0.7,"xover":3000,"monoCheck":true},"out":{"push":0.4,"mode":"both","knee":0.2,"release":120,"ceiling":-1}},"outDb":-3.5,"playStyle":"trigger"})";
    const bd::SoundSpec o = bd::fromJson(J(other));
    REQUIRE(o.wave == bd::Wave::Saw);
    REQUIRE_FALSE(o.sub.on);
    REQUIRE(o.sub.octave == -2);
    REQUIRE(o.dirt.character == bd::dirt::Character::Damn);
    REQUIRE(o.dirt.fine.has_value());
    REQUIRE(o.dirt.fine->bias.value() == 0.1);
    REQUIRE(o.glide.mode == bd::GlideMode::always);
    REQUIRE(o.playStyle == bd::PlayStyle::trigger);
    REQUIRE(bd::json::write(bd::toJson(o)) == other);

    // partial fine keeps only the given keys; an empty fine stays an empty object
    const std::string partial =
        R"({"version":2,"pitch":[{"t":0,"f":110,"c":-0.55},{"t":200,"f":55,"c":0}],)"
        R"("amp":[{"t":0,"g":1,"c":0},{"t":300,"g":0,"c":0}],"release":{"mode":"curve","ms":100,"c":-0.3},)"
        R"("layer":{"noise":{"level":0,"type":"bp","freq":3000,"freqEnd":3000,"sweep":30,"q":0.8,"attack":0.5,"hold":0,"decay":40},"hit":{"source":"off","level":0.4,"offset":0,"hp":20,"follow":false,"click":{"noise":0.5,"blip":0.5,"decay":6,"tone":4000,"pitch":1500},"sample":null}},)"
        R"("length":300,"wave":"triangle","sub":{"on":true,"db":-6,"octave":-1},)"
        R"("dirt":{"amount":1,"character":"ember","fine":{"bite":0.9}},"glide":{"mode":"off","ms":0,"sync":false,"note":"1/16"},"master":{"filter":{"amount":0,"slope":12,"res":0,"keepSub":false},"wide":{"amount":0,"xover":1500,"monoCheck":false},"out":{"push":0,"mode":"limit","knee":0.35,"release":60,"ceiling":-0.3}},"outDb":6,"playStyle":"note"})";
    REQUIRE(bd::json::write(bd::toJson(bd::fromJson(J(partial)))) == partial);
    const bd::SoundSpec e = bd::fromJson(J(R"({"dirt":{"fine":{}}})"));
    REQUIRE(e.dirt.fine.has_value());
    REQUIRE(bd::json::write(bd::toJson(e)).find(R"("fine":{})") != std::string::npos);

    // text -> parse -> spec -> text keeps working through the real parser on its own output
    std::string err;
    const std::string once = bd::json::write(bd::toJson(o));
    const bd::json::Value again = bd::json::parse(once, err);
    REQUIRE(err.empty());
    REQUIRE(bd::json::write(bd::toJson(bd::fromJson(again))) == once);
}

TEST_CASE("params_sound_spec_tolerant_input", "[params]") {
    const bd::SoundSpec f = bd::legacy808();
    // not an object, empty object: the factory
    REQUIRE(bd::json::write(bd::toJson(bd::fromJson(J("null")))) == kLegacyText);
    REQUIRE(bd::json::write(bd::toJson(bd::fromJson(J("{}")))) == kLegacyText);
    REQUIRE(bd::json::write(bd::toJson(bd::fromJson(J(R"({"version":1,"pitch":[],"amp":[{"t":1}]})")))) == kLegacyText);
    // ranges
    const bd::SoundSpec r = bd::fromJson(J(R"({"length":99999,"sub":{"db":-99,"octave":-7},"dirt":{"amount":5,"character":"x",
        "fine":{"tone":-9,"bite":9,"bias":"x","breakup":null}},"glide":{"mode":"x","ms":9999},"outDb":99,"wave":"x","playStyle":"x"})"));
    REQUIRE(r.length == 3000);
    REQUIRE(r.sub.db == -36);
    REQUIRE(r.sub.octave == -2);
    REQUIRE(r.dirt.amount == 1);
    REQUIRE(r.dirt.character == bd::dirt::Character::Torn);
    REQUIRE(r.dirt.fine->tone.value() == -1);
    REQUIRE(r.dirt.fine->bite.value() == 1);
    REQUIRE_FALSE(r.dirt.fine->bias.has_value());
    REQUIRE_FALSE(r.dirt.fine->breakup.has_value());
    REQUIRE(r.glide.mode == bd::GlideMode::legato);
    REQUIRE(r.glide.ms == 1000);
    REQUIRE(r.outDb == 6);
    REQUIRE(r.wave == bd::Wave::Sine);
    REQUIRE(r.playStyle == bd::PlayStyle::note);
    REQUIRE(bd::fromJson(J(R"({"length":1})")).length == 30);
    REQUIRE(bd::fromJson(J(R"({"outDb":-99})")).outDb == -24);
    // dots: sorted, first t = 0, ranges, at most 8
    const bd::SoundSpec d = bd::fromJson(J(R"({"pitch":[{"t":500,"f":1,"c":3},{"t":100,"f":99999}],
        "amp":[{"t":50,"g":2},{"t":10,"g":-1},{"t":9999,"g":0.5}]})"));
    REQUIRE(d.pitch[0] == bd::Dot{0, 5000, 0});
    REQUIRE(d.pitch[1] == bd::Dot{500, 20, 1});
    REQUIRE(d.amp[0] == bd::Dot{0, 0, 0});
    REQUIRE(d.amp[1] == bd::Dot{50, 1, 0});
    REQUIRE(d.amp[2] == bd::Dot{3000, 0.5, 0});
    REQUIRE(f.pitch.size() == 3);
}

TEST_CASE("params_apply_length", "[params]") {
    using bd::Dot;
    const bd::SoundSpec f = bd::legacy808();  // drawn end 1200, the loudest dot is the first (A = 0)

    // L >= Eo: curves unchanged, length L
    for (double L : {1200.0, 1500.0, 3000.0}) {
        const bd::LengthResult r = bd::applyLength(f, L);
        REQUIRE(r.length == L);
        REQUIRE(r.pitch == f.pitch);
        REQUIRE(r.amp == f.amp);
    }
    // L is clamped to 30..3000
    REQUIRE(bd::applyLength(f, 5000).length == 3000);
    REQUIRE(bd::applyLength(f, 1).length == 30);

    // L = 320 and 600: the amp dots after A = 0 are squeezed, the pitch (last dot at 200) is not touched
    for (double L : {320.0, 600.0}) {
        const bd::LengthResult r = bd::applyLength(f, L);
        const double k = (L - 0) / (1200 - 0);
        REQUIRE(r.length == L);
        REQUIRE(r.pitch == f.pitch);
        REQUIRE(r.amp.size() == 4);
        REQUIRE(r.amp[0] == f.amp[0]);
        REQUIRE(r.amp[1].t == 0 + (200 - 0) * k);
        REQUIRE(r.amp[2].t == 0 + (820 - 0) * k);
        REQUIRE(r.amp[3].t == L);
        // values and curvatures kept
        for (int i = 0; i < 4; ++i) {
            REQUIRE(r.amp[i].v == f.amp[i].v);
            REQUIRE(r.amp[i].c == f.amp[i].c);
        }
    }
    // the spec is not changed
    REQUIRE(f.amp[3].t == 1200);

    // a kick shape: the loudest dot (g 1) is the second one, A = 25; pitch dots past Lc are cut
    bd::SoundSpec k = f;
    k.pitch = {Dot{0, 180, -0.6}, Dot{40, 62, -0.4}, Dot{700, 48, 0}};
    k.amp = {Dot{0, 0.8, 0}, Dot{25, 1, 0}, Dot{200, 0.7, -0.3}, Dot{500, 0.3, -0.3}, Dot{900, 0, 0}};
    k.length = 900;
    const bd::LengthResult r = bd::applyLength(k, 320);
    const double fk = (320.0 - 25) / (900 - 25);
    REQUIRE(r.length == 320);
    REQUIRE(r.amp.size() == 5);
    REQUIRE(r.amp[0] == k.amp[0]);
    REQUIRE(r.amp[1] == k.amp[1]);  // t <= A is unchanged
    REQUIRE(r.amp[2].t == 25 + (200 - 25) * fk);
    REQUIRE(r.amp[3].t == 25 + (500 - 25) * fk);
    REQUIRE(r.amp[4].t == 25 + (900 - 25) * fk);
    REQUIRE(r.amp[4].t == Catch::Approx(320).margin(1e-9));
    // pitch: segment 40..700 is cut at 320; the dot at 40 keeps its value with c scaled by u, a new dot is born at 320
    REQUIRE(r.pitch.size() == 3);
    REQUIRE(r.pitch[0] == k.pitch[0]);
    REQUIRE(r.pitch[1].t == 40);
    REQUIRE(r.pitch[1].v == 62);
    const double u = (320.0 - 40) / (700 - 40);
    REQUIRE(r.pitch[1].c == -0.4 * u);
    REQUIRE(r.pitch[2].t == 320);
    REQUIRE(r.pitch[2].c == 0);
    REQUIRE(r.pitch[2].v > 48);
    REQUIRE(r.pitch[2].v < 62);

    // the loudest dot less than 10 ms before the end: Lc is capped at Eo, no stretch
    bd::SoundSpec e = f;
    e.amp = {Dot{0, 0.5, 0}, Dot{95, 1, 0}, Dot{100, 0, 0}};
    e.pitch = {Dot{0, 100, 0}, Dot{100, 50, 0}};
    const bd::LengthResult er = bd::applyLength(e, 60);
    REQUIRE(er.length == 100);
    REQUIRE(er.amp == e.amp);
    REQUIRE(er.pitch == e.pitch);

    // a tie: the first loudest dot is A
    bd::SoundSpec t = f;
    t.amp = {Dot{0, 0.2, 0}, Dot{100, 1, 0}, Dot{300, 1, 0}, Dot{800, 0, 0}};
    t.pitch = {Dot{0, 100, 0}, Dot{50, 50, 0}};
    const bd::LengthResult tr = bd::applyLength(t, 200);
    REQUIRE(tr.length == 200);
    REQUIRE(tr.amp[1].t == 100);
    REQUIRE(tr.amp[2].t == 100 + (300 - 100) * ((200.0 - 100) / (800 - 100)));

    // effectiveLength is the render length
    bd::SoundSpec s320 = f;
    s320.length = 320;
    REQUIRE(bd::effectiveLength(s320) == 320);
    REQUIRE(bd::effectiveLength(f) == 1200);
    bd::SoundSpec s1500 = f;
    s1500.length = 1500;
    REQUIRE(bd::effectiveLength(s1500) == 1500);
}

TEST_CASE("params_build_kick_factory808", "[params]") {
    const bd::SoundSpec f = bd::legacy808();
    const bd::KickParams k = bd::buildKick(f);
    REQUIRE(k.name == "808");
    REQUIRE(k.length == 1200);
    REQUIRE(k.body.pitch == f.pitch);
    REQUIRE(k.body.amp == f.amp);
    REQUIRE(k.body.shape == 0.2);
    REQUIRE(k.body.tune.mode == bd::TuneMode::Free);
    REQUIRE(k.click.source == bd::ClickSource::None);
    REQUIRE(k.click.level == 0);
    REQUIRE(k.drive.amount == 0);
    REQUIRE(k.body.wave == bd::Wave::Sine);
    REQUIRE(k.sub.follow);
    REQUIRE(k.sub.amp == bd::SubAmp::Body);
    REQUIRE(k.sub.octave == 0);
    REQUIRE(k.sub.level == bd::jsm::pow(10, -6.0 / 20));
    REQUIRE(k.out.gain == -1.2);  // U3: no +2 dB push with the sub on

    // sub off: level 0, other waves and octaves are copied over
    bd::SoundSpec s = f;
    s.sub.on = false;
    s.wave = bd::Wave::Square;
    s.sub.octave = -2;
    const bd::KickParams k2 = bd::buildKick(s);
    REQUIRE(k2.sub.level == 0);
    REQUIRE(k2.body.wave == bd::Wave::Square);
    REQUIRE(k2.sub.octave == -2);
    // sub db 0: level = body.level (1)
    s.sub.on = true;
    s.sub.db = 0;
    REQUIRE(bd::buildKick(s).sub.level == 1);
    // trimmed: the render length is Lc and the dots are the squeezed ones
    s = f;
    s.length = 320;
    const bd::KickParams kt = bd::buildKick(s);
    REQUIRE(kt.length == 320);
    REQUIRE(kt.body.amp.back().t == 320);
    REQUIRE(kt.body.amp.back().t == bd::applyLength(s, 320).amp.back().t);
}

TEST_CASE("params_dirt_set_from_spec", "[params]") {
    bd::SoundSpec s = bd::legacy808();
    bd::dirt::DirtParams p = bd::dirtSet(s);
    REQUIRE(p.amount == 0);
    REQUIRE(p.character == bd::dirt::Character::Torn);
    REQUIRE(p.bite == 0.7);
    REQUIRE(p.seed == 7);

    s.dirt.amount = 0.6;
    s.dirt.character = bd::dirt::Character::Damn;
    p = bd::dirtSet(s);
    REQUIRE(p.amount == 0.6);
    REQUIRE(p.tone == 0.15);  // the character's default
    REQUIRE(p.bite == 0.85);

    bd::DirtFineSpec fine;
    fine.tone = 0.4;
    fine.bias = 0.1;
    s.dirt.fine = fine;
    p = bd::dirtSet(s);
    REQUIRE(p.tone == 0.4);
    REQUIRE(p.bias == 0.1);
    REQUIRE(p.bite == 0.85);  // missing keys keep following the character
    REQUIRE(p.breakup == 0.35);
}
