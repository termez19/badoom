// spec_amp_: the hold (sustain) mark on an amp dot and the release section of the SoundSpec (PLAN 3.1, 9.1 A1).
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "core/json.h"
#include "core/sound_spec.h"

namespace {

bd::json::Value P(const std::string& text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    INFO(err);
    REQUIRE(err.empty());
    return v;
}

bd::SoundSpec load(const std::string& text) { return bd::fromJson(P(text)); }
std::string write(const bd::SoundSpec& s) { return bd::json::write(bd::toJson(s)); }

// amp part of a spec text: dots as {t,g,c[,hold]}
std::string ampText(const std::string& dots) { return R"({"amp":[)" + dots + "]}"; }

using Mode = bd::SoundSpec::Release::Mode;

}  // namespace

TEST_CASE("spec_amp_hold_round_trip", "[spec_amp]") {
    bd::SoundSpec s = bd::legacy808();
    s.ampHold = 2;
    s.release.mode = Mode::time;
    s.release.ms = 250;
    s.release.c = 0.4;
    const std::string text = write(s);
    // "hold": true only on the marked dot, after t, g, c
    REQUIRE(text.find(R"({"t":820,"g":0.32,"c":-0.3,"hold":true})") != std::string::npos);
    REQUIRE(text.find(R"("hold":true)") == text.rfind(R"("hold":true)"));  // the noise has a "hold" key too
    const bd::SoundSpec b = load(text);
    REQUIRE(b.ampHold == 2);
    REQUIRE(b.release.mode == Mode::time);
    REQUIRE(b.release.ms == 250);
    REQUIRE(b.release.c == 0.4);
    REQUIRE(b.amp == s.amp);
    REQUIRE(write(b) == text);
}

// PLAN v3.1 C2: the sustain is the last amp dot of the new envelope, so a mark on the last dot is kept (it was dropped before);
// a mark on the first dot is still no mark.
TEST_CASE("spec_amp_hold_on_first_dot_is_dropped_on_last_kept", "[spec_amp]") {
    REQUIRE(load(ampText(R"({"t":0,"g":1,"hold":true},{"t":100,"g":0.5},{"t":300,"g":0})")).ampHold == -1);
    const bd::SoundSpec last = load(ampText(R"({"t":0,"g":1},{"t":100,"g":0.5},{"t":300,"g":0,"hold":true})"));
    REQUIRE(last.ampHold == 2);
    REQUIRE(write(last).find(R"({"t":300,"g":0,"c":0,"hold":true})") != std::string::npos);
    REQUIRE(load(write(last)).ampHold == 2);
    // two dots: the first mark is dropped, the last one is kept
    REQUIRE(load(ampText(R"({"t":0,"g":1,"hold":true},{"t":300,"g":0,"hold":true})")).ampHold == 1);
    // a flag that is not true is no flag
    REQUIRE(load(ampText(R"({"t":0,"g":1},{"t":100,"g":0.5,"hold":1},{"t":300,"g":0})")).ampHold == -1);
    REQUIRE(load(ampText(R"({"t":0,"g":1},{"t":100,"g":0.5,"hold":false},{"t":300,"g":0})")).ampHold == -1);
}

TEST_CASE("spec_amp_two_marks_first_wins", "[spec_amp]") {
    const bd::SoundSpec s =
        load(ampText(R"({"t":0,"g":1},{"t":100,"g":0.8,"hold":true},{"t":200,"g":0.6,"hold":true},{"t":300,"g":0})"));
    REQUIRE(s.ampHold == 1);
    const std::string text = write(s);
    REQUIRE(text.find(R"("hold":true)") == text.rfind(R"("hold":true)"));  // the noise has a "hold" key too
    // a mark on the first dot is dropped, the next valid one wins
    REQUIRE(load(ampText(R"({"t":0,"g":1,"hold":true},{"t":100,"g":0.8},{"t":200,"g":0.6,"hold":true},{"t":300,"g":0})"))
                .ampHold == 2);
}

TEST_CASE("spec_amp_unsorted_input_keeps_the_mark_on_its_dot", "[spec_amp]") {
    const bd::SoundSpec s =
        load(ampText(R"({"t":300,"g":0},{"t":100,"g":0.8,"c":-0.2,"hold":true},{"t":0,"g":1},{"t":50,"g":0.9})"));
    REQUIRE(s.amp.size() == 4);
    REQUIRE(s.amp[0].t == 0);
    REQUIRE(s.amp[1].t == 50);
    REQUIRE(s.amp[2].t == 100);
    REQUIRE(s.amp[3].t == 300);
    REQUIRE(s.ampHold == 2);
    REQUIRE(s.amp[s.ampHold].v == 0.8);
    // equal times: the stable order decides, the mark stays with its own dot
    const bd::SoundSpec e = load(ampText(R"({"t":0,"g":1},{"t":100,"g":0.7},{"t":100,"g":0.6,"hold":true},{"t":300,"g":0})"));
    REQUIRE(e.ampHold == 2);
    REQUIRE(e.amp[2].v == 0.6);
}

TEST_CASE("spec_amp_nine_dots_cut_to_eight", "[spec_amp]") {
    std::string nine;
    for (int i = 0; i < 9; ++i) {
        if (i > 0) nine += ",";
        nine += R"({"t":)" + std::to_string(i * 100) + R"(,"g":0.5)";
        if (i == 5 || i == 7 || i == 8) nine += R"(,"hold":true)";
        nine += "}";
    }
    // 8 dots remain (indices 0..7); the mark on 5 is kept (the first one), the marks on 7 (later) and 8 (cut) are dropped
    const bd::SoundSpec s = load(ampText(nine));
    REQUIRE(s.amp.size() == 8);
    REQUIRE(s.ampHold == 5);

    // a mark only on the cut dot: no mark; only on the last kept dot: kept (PLAN v3.1 C2)
    std::string cut;
    for (int i = 0; i < 9; ++i) {
        if (i > 0) cut += ",";
        cut += R"({"t":)" + std::to_string(i * 100) + R"(,"g":0.5)" + (i == 8 ? R"(,"hold":true})" : "}");
    }
    REQUIRE(load(ampText(cut)).ampHold == -1);
    std::string last;
    for (int i = 0; i < 9; ++i) {
        if (i > 0) last += ",";
        last += R"({"t":)" + std::to_string(i * 100) + R"(,"g":0.5)" + (i == 7 ? R"(,"hold":true})" : "}");
    }
    REQUIRE(load(ampText(last)).ampHold == 7);
}

TEST_CASE("spec_amp_apply_length_keeps_the_index_and_moves_the_time", "[spec_amp]") {
    bd::SoundSpec s = bd::factory808();
    REQUIRE(s.ampHold == 1);
    const bd::LengthResult full = bd::applyLength(s, 1500);
    REQUIRE(full.ampHold == 1);
    REQUIRE(full.amp == s.amp);
    // the loudest dot is the first one (A = 0): all later dots are squeezed, the hold dot moves
    const bd::LengthResult r = bd::applyLength(s, 500);
    REQUIRE(r.ampHold == 1);
    REQUIRE(r.amp.size() == s.amp.size());
    REQUIRE(r.amp[1].t < s.amp[1].t);
    REQUIRE(r.amp[1].t > 0);
    REQUIRE(r.amp[1].v == s.amp[1].v);
    REQUIRE(r.amp[3].t == r.length);
    // no mark stays no mark
    REQUIRE(bd::applyLength(bd::legacy808(), 500).ampHold == -1);
}

TEST_CASE("spec_amp_release_defaults_and_clamps", "[spec_amp]") {
    const bd::SoundSpec d = load("{}");
    REQUIRE(d.release.mode == Mode::curve);
    REQUIRE(d.release.ms == 100);
    REQUIRE(d.release.c == -0.3);
    REQUIRE(d.ampHold == -1);

    const bd::SoundSpec hi = load(R"({"release":{"mode":"time","ms":99999,"c":9}})");
    REQUIRE(hi.release.mode == Mode::time);
    REQUIRE(hi.release.ms == 2000);
    REQUIRE(hi.release.c == 1);
    const bd::SoundSpec lo = load(R"({"release":{"mode":"time","ms":-5,"c":-9}})");
    REQUIRE(lo.release.ms == 0);
    REQUIRE(lo.release.c == -1);

    // unknown or wrong-typed mode = curve; wrong-typed numbers = defaults; not an object = defaults
    REQUIRE(load(R"({"release":{"mode":"exp","ms":300}})").release.mode == Mode::curve);
    REQUIRE(load(R"({"release":{"mode":7}})").release.mode == Mode::curve);
    const bd::SoundSpec w = load(R"({"release":{"mode":"time","ms":"x","c":null}})");
    REQUIRE(w.release.mode == Mode::time);
    REQUIRE(w.release.ms == 100);
    REQUIRE(w.release.c == -0.3);
    const bd::SoundSpec n = load(R"({"release":5})");
    REQUIRE(n.release.mode == Mode::curve);
    REQUIRE(n.release.ms == 100);
    // the section is always written
    REQUIRE(write(d).find(R"("release":{"mode":"curve","ms":100,"c":-0.3})") != std::string::npos);
    REQUIRE(std::string(bd::toString(Mode::curve)) == "curve");
    REQUIRE(std::string(bd::toString(Mode::time)) == "time");
}

TEST_CASE("spec_amp_page_preset_loads_as_before", "[spec_amp]") {
    // T/ref-page/PRESETS.md section 1
    const bd::SoundSpec s = load(R"({ "format": "badoom-preset", "version": 1, "name": "Knock",
  "pitch": [{"t":0,"f":240,"c":-0.6},{"t":35,"f":62,"c":-0.3},{"t":120,"f":49,"c":0}],
  "amp":   [{"t":0,"g":1,"c":0},{"t":60,"g":0.85,"c":-0.2},{"t":170,"g":0.25,"c":-0.3},{"t":260,"g":0,"c":0}],
  "length": 260, "wave": "sine",
  "sub":  {"on": false, "db": -6, "octave": 0},
  "dirt": {"amount": 0.18, "character": "ember", "fine": null},
  "glide": {"mode": "off", "ms": 90, "sync": false, "note": "1/16", "bpm": 120},
  "playStyle": "trigger",
  "filter": {"amount": 0, "slope": 12, "res": 0, "keepSub": false},
  "wide":   {"amount": 0, "xover": 1500},
  "clip":   {"push": 0.17, "mode": "clip", "knee": 0.5, "release": 60, "ceiling": -0.3},
  "outDb": 0 })");
    using bd::Dot;
    REQUIRE(s.amp == std::vector<Dot>{Dot{0, 1, 0}, Dot{60, 0.85, -0.2}, Dot{170, 0.25, -0.3}, Dot{260, 0, 0}});
    REQUIRE(s.ampHold == -1);
    REQUIRE(s.release.mode == Mode::curve);
    REQUIRE(s.release.ms == 100);
    REQUIRE(s.release.c == -0.3);
    REQUIRE(s.version == 1);
}

TEST_CASE("spec_amp_v1_text_loads_with_defaults", "[spec_amp]") {
    // the step-2 canonical text of the factory: version 1, no release, no mark
    const std::string v1 =
        R"({"version":1,"pitch":[{"t":0,"f":110,"c":-0.55},{"t":60,"f":60,"c":-0.35},{"t":200,"f":55,"c":0}],)"
        R"("amp":[{"t":0,"g":1,"c":0},{"t":200,"g":0.9,"c":-0.2},{"t":820,"g":0.32,"c":-0.3},{"t":1200,"g":0,"c":0}],)"
        R"("length":1200,"wave":"sine","sub":{"on":true,"db":-6,"octave":0},)"
        R"("dirt":{"amount":0,"character":"torn","fine":null},"glide":{"mode":"legato","ms":90,"sync":false,"note":"1/16"},"master":{"filter":{"amount":0,"slope":12,"res":0,"keepSub":false},"wide":{"amount":0,"xover":1500,"monoCheck":false},"out":{"push":0,"mode":"limit","knee":0.35,"release":60,"ceiling":-0.3}},"outDb":0,"playStyle":"note"})";
    const bd::SoundSpec s = load(v1);
    const bd::SoundSpec l = bd::legacy808();
    REQUIRE(s.version == 1);
    REQUIRE(s.ampHold == -1);
    REQUIRE(s.release.mode == Mode::curve);
    REQUIRE(s.release.ms == 100);
    REQUIRE(s.release.c == -0.3);
    REQUIRE(s.amp == l.amp);
    REQUIRE(s.pitch == l.pitch);
    REQUIRE(write(s) == write(l));
    // any version number is accepted
    REQUIRE(load(R"({"version":7})").version == 7);
}

TEST_CASE("spec_amp_factory_and_legacy", "[spec_amp]") {
    const bd::SoundSpec l = bd::legacy808();
    REQUIRE(l.version == 1);
    REQUIRE(l.ampHold == -1);
    REQUIRE(l.release.mode == Mode::curve);
    const bd::SoundSpec f = bd::factory808();
    REQUIRE(f.version == 2);
    REQUIRE(f.ampHold == 1);
    REQUIRE(f.amp[1].t == 200);
    REQUIRE(f.amp[1].v == 0.9);
    REQUIRE(f.release.mode == Mode::time);
    REQUIRE(f.release.ms == 100);
    REQUIRE(f.release.c == -0.3);
    REQUIRE(f.amp == l.amp);
    REQUIRE(f.pitch == l.pitch);
    // factory round trip: the hold on dot 1 and the release in time mode survive
    const std::string text = write(f);
    REQUIRE(text.find(R"({"t":200,"g":0.9,"c":-0.2,"hold":true})") != std::string::npos);
    REQUIRE(text.find(R"("release":{"mode":"time","ms":100,"c":-0.3})") != std::string::npos);
    const bd::SoundSpec b = load(text);
    REQUIRE(b.ampHold == 1);
    REQUIRE(b.release.mode == Mode::time);
    REQUIRE(write(b) == text);
    // the same curves: the same takes
    REQUIRE(bd::effectiveLength(f) == bd::effectiveLength(l));
}
