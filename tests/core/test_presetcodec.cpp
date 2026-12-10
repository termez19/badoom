// presetcodec_: the preset codec (PLAN 3.3): the 7 factory presets against the page (synth-fine.html:2178-2191), the page file
// format (PRESETS.md), the strict refusals of pCanon, the clamps of the not strict reader, round trips, banks, plain SoundSpecs.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "core/json.h"
#include "core/preset.h"
#include "core/sample.h"
#include "core/sound_spec.h"

using Catch::Matchers::WithinAbs;
using bd::Dot;
using bd::Preset;
using bd::PresetResult;
using bd::SoundSpec;
using Mode = bd::master::MasterSettings::Mode;

namespace {

// PRESETS.md:7-24, the example (Knock)
const char* kKnock = R"({ "format": "badoom-preset", "version": 1, "name": "Knock",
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
  "outDb": 0 })";

// Knock with one piece replaced (the piece must be in the text)
std::string knockWith(std::string_view from, std::string_view to) {
    std::string s = kKnock;
    const std::size_t at = s.find(from);
    REQUIRE(at != std::string::npos);
    s.replace(at, from.size(), to);
    return s;
}

PresetResult strictRead(const std::string& text) { return bd::parsePresets(text, true); }

Preset one(const std::string& text, bool strict = true, std::string_view file = {}) {
    PresetResult r = bd::parsePresets(text, strict, file);
    INFO(r.err);
    REQUIRE(r.err.empty());
    REQUIRE(r.presets.size() == 1);
    return r.presets[0];
}

void refused(const std::string& text, std::string_view reason) {
    const PresetResult r = strictRead(text);
    INFO(text);
    CHECK(r.presets.empty());
    CHECK(r.err.find(reason) != std::string::npos);
    if (r.err.find(reason) == std::string::npos) INFO("got: " << r.err);
}

std::string specText(const SoundSpec& s) { return bd::json::write(bd::toJson(s)); }

std::string tone(std::size_t n) {
    std::vector<float> f(n);
    for (std::size_t i = 0; i < n; ++i) f[i] = static_cast<float>(0.5 * std::sin(0.05 * static_cast<double>(i)));
    return bd::f32ToB64(f);
}

// the page numbers of one factory preset, typed from synth-fine.html:2178-2191
struct Page {
    const char* name;
    std::vector<Dot> pitch, amp;
    double length;
    bd::Wave wave;
    bool subOn;
    double subDb, dirtAmount;
    const char* character;
    const char* glideMode;
    double glideMs;
    bd::PlayStyle style;
    double filterAmount, filterRes, wideAmount, wideXover, clipPush, clipKnee;
    Mode clipMode;
};

const std::vector<Page>& pageTable() {
    using bd::PlayStyle;
    using bd::Wave;
    static const std::vector<Page> t = {
        {"Start 808", {{0, 110, -0.55}, {60, 60, -0.35}, {200, 55, 0}},
         {{0, 1, 0}, {200, 0.9, -0.2}, {820, 0.32, -0.3}, {1200, 0, 0}}, 1200, Wave::Sine, true, -6, 0, "torn", "legato", 90,
         PlayStyle::note, 0, 0, 0, 1500, 0, 0.35, Mode::limit},
        {"Knock", {{0, 240, -0.6}, {35, 62, -0.3}, {120, 49, 0}},
         {{0, 1, 0}, {60, 0.85, -0.2}, {170, 0.25, -0.3}, {260, 0, 0}}, 260, Wave::Sine, false, -6, 0.18, "ember", "off", 90,
         PlayStyle::trigger, 0, 0, 0, 1500, 0.17, 0.5, Mode::clip},
        {"Longboat", {{0, 98, -0.5}, {70, 49, -0.3}, {2400, 43.65, 0.25}},
         {{0, 1, 0}, {300, 0.92, -0.15}, {1700, 0.5, -0.25}, {2400, 0, 0}}, 2400, Wave::Sine, true, -3, 0.15, "ember", "always",
         220, PlayStyle::note, 0, 0, 0, 1500, 0, 0.35, Mode::limit},
        {"Blown Cone", {{0, 130, -0.55}, {55, 58, -0.35}, {220, 51.91, 0}},
         {{0, 1, 0}, {240, 0.95, -0.1}, {900, 0.5, -0.3}, {1400, 0, 0}}, 1400, Wave::Sine, true, -6, 0.62, "torn", "legato", 90,
         PlayStyle::note, 0, 0, 0, 1500, 0, 0.35, Mode::limit},
        {"Concrete", {{0, 320, -0.7}, {28, 70, -0.4}, {140, 51, 0}},
         {{0, 1, 0}, {90, 1, 0}, {300, 0.55, -0.35}, {430, 0, 0}}, 430, Wave::Sine, false, -6, 0.3, "fist", "off", 90,
         PlayStyle::trigger, 0, 0, 0, 1500, 0.55, 0.08, Mode::clip},
        {"Wide Rust", {{0, 180, -0.5}, {45, 60, -0.3}, {160, 46.25, 0}},
         {{0, 1, 0}, {120, 0.9, -0.2}, {420, 0.4, -0.3}, {640, 0, 0}}, 640, Wave::Sine, true, -9, 0.6, "damn", "legato", 60,
         PlayStyle::note, 0, 0, 1, 300, 0.2, 0.35, Mode::both},
        {"One Shot", {{0, 200, -0.6}, {40, 65, -0.3}, {150, 55, 0}},
         {{0, 1, 0}, {80, 0.8, -0.25}, {320, 0.3, -0.3}, {520, 0, 0}}, 520, Wave::Triangle, true, -12, 0.22, "damn", "off", 90,
         PlayStyle::trigger, -0.3, 0.15, 0, 1500, 0, 0.35, Mode::limit},
    };
    return t;
}

}  // namespace

TEST_CASE("presetcodec_factory_texts_parse_strictly", "[presetcodec]") {
    const auto& texts = bd::factoryPresetTexts();
    REQUIRE(texts.size() == 7);
    for (const char* text : texts) {
        const PresetResult r = strictRead(text);
        INFO(text);
        CHECK(r.err.empty());
        CHECK(r.presets.size() == 1);
        CHECK_FALSE(r.bank);
    }
    const auto& f = bd::factoryPresets();
    REQUIRE(f.size() == 7);
    const char* names[] = {"Start 808", "Knock", "Longboat", "Blown Cone", "Concrete", "Wide Rust", "One Shot"};
    for (std::size_t i = 0; i < 7; ++i) CHECK(f[i].name == names[i]);
}

TEST_CASE("presetcodec_factory_values_equal_the_page", "[presetcodec]") {
    const auto& f = bd::factoryPresets();
    const auto& t = pageTable();
    REQUIRE(f.size() == t.size());
    for (std::size_t i = 0; i < t.size(); ++i) {
        const SoundSpec& s = f[i].spec;
        const Page& p = t[i];
        INFO(p.name);
        CHECK(f[i].name == p.name);
        CHECK(s.pitch == p.pitch);
        CHECK(s.amp == p.amp);
        CHECK(s.length == p.length);
        CHECK(s.wave == p.wave);
        CHECK(s.sub.on == p.subOn);
        CHECK(s.sub.db == p.subDb);
        CHECK(s.sub.octave == 0);
        CHECK(s.dirt.amount == p.dirtAmount);
        CHECK(std::string(bd::dirt::characterId(s.dirt.character)) == p.character);
        CHECK(std::string(bd::toString(s.glide.mode)) == p.glideMode);
        CHECK(s.glide.ms == p.glideMs);
        CHECK_FALSE(s.glide.sync);
        CHECK(s.glide.note == 10);  // 1/16
        CHECK(s.playStyle == p.style);
        CHECK(s.master.filter.amount == p.filterAmount);
        CHECK(s.master.filter.slope == 12);
        CHECK(s.master.filter.res == p.filterRes);
        CHECK_FALSE(s.master.filter.keepSub);
        CHECK(s.master.wide.amount == p.wideAmount);
        CHECK(s.master.wide.xover == p.wideXover);
        CHECK(s.master.out.push == p.clipPush);
        CHECK(s.master.out.mode == p.clipMode);
        CHECK(s.master.out.knee == p.clipKnee);
        CHECK(s.master.out.release == 60);
        CHECK(s.master.out.ceiling == -0.3);
        CHECK(s.outDb == 0);
        // the legacy values the factory texts do not carry
        CHECK(s.ampHold == -1);
        CHECK(s.release.mode == SoundSpec::Release::Mode::curve);
        CHECK(s.layer.hit.source == SoundSpec::Layer::Hit::Source::off);
        CHECK(s.layer.noise.level == 0);
    }
    // the only fine value of the factory set: Wide Rust dirt.fine {tone 0.8}
    const SoundSpec& wr = f[5].spec;
    REQUIRE(wr.dirt.fine.has_value());
    CHECK(wr.dirt.fine->tone == 0.8);
    CHECK_FALSE(wr.dirt.fine->bite.has_value());
    CHECK_FALSE(wr.dirt.fine->bias.has_value());
    CHECK_FALSE(wr.dirt.fine->breakup.has_value());
    CHECK_FALSE(wr.dirt.fine->sub.has_value());
    for (std::size_t i = 0; i < 7; ++i)
        if (i != 5) CHECK_FALSE(f[i].spec.dirt.fine.has_value());
}

TEST_CASE("presetcodec_start_808_is_legacy_808", "[presetcodec]") {
    const Preset& p = bd::factoryPresets()[0];
    const SoundSpec l = bd::legacy808();
    CHECK(p.spec.pitch == l.pitch);
    CHECK(p.spec.amp == l.amp);
    CHECK(p.spec.length == l.length);
    CHECK(p.spec.sub.db == l.sub.db);
    CHECK(p.spec.glide.ms == l.glide.ms);
    CHECK(p.spec.release.ms == l.release.ms);
    CHECK(p.spec.release.c == l.release.c);
}

TEST_CASE("presetcodec_presets_md_example_parses", "[presetcodec]") {
    const Preset p = one(kKnock);
    CHECK(p.name == "Knock");
    CHECK(p.spec.pitch.size() == 3);
    CHECK(p.spec.amp.size() == 4);
    CHECK(p.spec.length == 260);
    CHECK(p.spec.master.out.mode == Mode::clip);
    CHECK(p.spec.master.out.push == 0.17);
    CHECK(p.spec.playStyle == bd::PlayStyle::trigger);
    CHECK(p.extras.isObject());
    CHECK(p.extras.num("bpm") == 120);
    // and it is the factory Knock
    CHECK(bd::sameSound(p, bd::factoryPresets()[1]));
}

TEST_CASE("presetcodec_root_filter_wide_clip_land_in_master", "[presetcodec]") {
    const std::string text = R"({"format":"badoom-preset","version":1,"name":"M",
      "pitch":[{"t":0,"f":100,"c":0},{"t":50,"f":50,"c":0}],"amp":[{"t":0,"g":1,"c":0},{"t":300,"g":0,"c":0}],
      "filter":{"amount":-0.4,"slope":24,"res":0.5,"keepSub":true},
      "wide":{"amount":0.7,"xover":500},
      "clip":{"push":0.3,"mode":"both","knee":0.6,"release":120,"ceiling":-1.5}})";
    const SoundSpec s = one(text).spec;
    CHECK(s.master.filter.amount == -0.4);
    CHECK(s.master.filter.slope == 24);
    CHECK(s.master.filter.res == 0.5);
    CHECK(s.master.filter.keepSub);
    CHECK(s.master.wide.amount == 0.7);
    CHECK(s.master.wide.xover == 500);
    CHECK(s.master.out.push == 0.3);
    CHECK(s.master.out.mode == Mode::both);
    CHECK(s.master.out.knee == 0.6);
    CHECK(s.master.out.release == 120);
    CHECK(s.master.out.ceiling == -1.5);
}

TEST_CASE("presetcodec_master_block_is_read_and_root_keys_win", "[presetcodec]") {
    const std::string text = R"({"format":"badoom-preset","version":1,"name":"M",
      "pitch":[{"t":0,"f":100,"c":0},{"t":50,"f":50,"c":0}],"amp":[{"t":0,"g":1,"c":0},{"t":300,"g":0,"c":0}],
      "master":{"filter":{"amount":0.5},"wide":{"amount":0.2,"xover":900},"out":{"push":0.4,"mode":"clip"}},
      "wide":{"amount":0.9,"xover":400}})";
    const SoundSpec s = one(text).spec;
    CHECK(s.master.filter.amount == 0.5);   // from the master block
    CHECK(s.master.out.push == 0.4);
    CHECK(s.master.out.mode == Mode::clip);
    CHECK(s.master.wide.amount == 0.9);     // the root key wins
    CHECK(s.master.wide.xover == 400);
}

TEST_CASE("presetcodec_missing_release_and_layer_are_legacy", "[presetcodec]") {
    const SoundSpec s = one(kKnock).spec;
    CHECK(s.release.mode == SoundSpec::Release::Mode::curve);
    CHECK(s.release.ms == 100);
    CHECK(s.release.c == -0.3);
    CHECK(s.ampHold == -1);
    CHECK(s.layer.hit.source == SoundSpec::Layer::Hit::Source::off);
    CHECK(s.layer.noise.level == 0);
    CHECK(s.layer.hit.sample == nullptr);
}

TEST_CASE("presetcodec_write_read_round_trip_with_sample_and_hold", "[presetcodec]") {
    Preset p;
    p.name = "Round";
    p.spec = bd::factory808();  // hold mark on amp dot 1, release in time mode
    p.spec.version = 1;
    p.spec.release.ms = 250;
    p.spec.release.c = 0.2;
    p.spec.length = 900;
    p.spec.wave = bd::Wave::Saw;
    p.spec.sub.db = -12;
    p.spec.sub.octave = -1;
    p.spec.dirt.amount = 0.4;
    p.spec.dirt.character = bd::dirt::Character::Snarl;
    bd::DirtFineSpec fine;
    fine.bite = 0.25;
    fine.tone = -0.5;
    p.spec.dirt.fine = fine;
    p.spec.glide.mode = bd::GlideMode::always;
    p.spec.glide.ms = 140;
    p.spec.playStyle = bd::PlayStyle::trigger;
    p.spec.master.filter.amount = 0.3;
    p.spec.master.filter.slope = 24;
    p.spec.master.wide.amount = 0.5;
    p.spec.master.wide.xover = 700;
    p.spec.master.out.push = 0.25;
    p.spec.master.out.mode = Mode::both;
    p.spec.outDb = -3;
    p.spec.layer.noise.level = 0.5;
    p.spec.layer.noise.type = bd::NoiseType::Hp;
    p.spec.layer.hit.source = SoundSpec::Layer::Hit::Source::sample;
    p.spec.layer.hit.follow = true;
    p.spec.layer.hit.sample = bd::makeSample(48000, tone(2400), "snap", bd::kMaxSampleFrames);
    REQUIRE(p.spec.layer.hit.sample != nullptr);
    p.extras = bd::json::Value::object();
    p.extras.set("bpm", 90);

    const std::string text = bd::presetToJson(p);
    const Preset q = one(text);
    CHECK(q.name == "Round");
    CHECK(specText(q.spec) == specText(p.spec));
    CHECK(q.spec.ampHold == 1);
    REQUIRE(q.spec.layer.hit.sample != nullptr);
    CHECK(q.spec.layer.hit.sample->name == "snap");
    CHECK(q.spec.layer.hit.sample->b64 == p.spec.layer.hit.sample->b64);
    CHECK(q.spec.layer.hit.follow);
    CHECK(bd::presetToJson(q) == text);
    CHECK(bd::sameSound(p, q));
    // the hold mark and the sample travel as plugin keys of the text
    CHECK(text.find("\"hold\":true") != std::string::npos);
    CHECK(text.find("\"b64\":") != std::string::npos);
}

TEST_CASE("presetcodec_factory_round_trip_all_seven", "[presetcodec]") {
    for (const Preset& f : bd::factoryPresets()) {
        INFO(f.name);
        const std::string text = bd::presetToJson(f);
        const Preset q = one(text);
        CHECK(q.name == f.name);
        CHECK(bd::sameSound(f, q));
        CHECK(bd::presetToJson(q) == text);
        CHECK(specText(q.spec) == specText(f.spec));
        const Preset n = one(text, false);  // not strict gives the same
        CHECK(bd::presetToJson(n) == text);
    }
}

TEST_CASE("presetcodec_writer_key_order_is_the_page_order", "[presetcodec]") {
    const std::string text = bd::presetToJson(bd::factoryPresets()[1]);
    const char* keys[] = {"\"format\":", "\"version\":", "\"name\":", "\"pitch\":", "\"amp\":", "\"length\":", "\"wave\":",
                          "\"sub\":", "\"dirt\":", "\"glide\":", "\"playStyle\":", "\"filter\":", "\"wide\":", "\"clip\":",
                          "\"outDb\":", "\"release\":", "\"layer\":"};
    std::size_t at = 0;
    for (const char* k : keys) {
        const std::size_t f = text.find(k, at);
        INFO(k);
        REQUIRE(f != std::string::npos);
        CHECK(f >= at);
        at = f;
    }
    CHECK(text.rfind("{\"format\":\"badoom-preset\",\"version\":1,\"name\":\"Knock\",\"pitch\":", 0) == 0);
    // the page order inside dirt and clip
    CHECK(text.find("\"dirt\":{\"amount\":0.18,\"character\":\"ember\",\"fine\":null}") != std::string::npos);
    CHECK(text.find("\"clip\":{\"push\":0.17,\"mode\":\"clip\",\"knee\":0.5,\"release\":60,\"ceiling\":-0.3}") !=
          std::string::npos);
    CHECK(text.find("\"glide\":{\"mode\":\"off\",\"ms\":90,\"sync\":false,\"note\":\"1/16\",\"bpm\":120}") != std::string::npos);
}

TEST_CASE("presetcodec_extras_tail_fine_other_bpm_are_kept", "[presetcodec]") {
    const std::string text = knockWith(
        R"("outDb": 0 })",
        R"("outDb": 0, "tail": [{"t":0,"g":1,"c":0},{"t":400,"g":0,"c":-0.2}] })");
    std::string t2 = text;
    t2.replace(t2.find("\"fine\": null"), 12, R"("fine": {"bite":0.4}, "fineOther": {"fist":{"bite":0.5,"tone":-2},"ember":{"bite":1},"damn":{}})");
    t2.replace(t2.find("\"bpm\": 120"), 10, "\"bpm\": 95.4");
    const Preset p = one(t2);
    REQUIRE(p.extras.find("tail") != nullptr);
    CHECK(p.extras.arr("tail").size() == 2);
    CHECK(p.extras.num("bpm") == 95);
    const bd::json::Value& fo = p.extras.obj("fineOther");
    CHECK(fo.has("fist"));
    CHECK(fo.obj("fist").num("tone") == -1);  // clamped
    CHECK_FALSE(fo.has("ember"));             // the chosen character is not in fineOther
    CHECK_FALSE(fo.has("damn"));              // empty = nothing touched
    REQUIRE(p.spec.dirt.fine.has_value());
    CHECK(p.spec.dirt.fine->bite == 0.4);
    const std::string out = bd::presetToJson(p);
    CHECK(out.find("\"tail\":[{\"t\":0,\"g\":1,\"c\":0},{\"t\":400,\"g\":0,\"c\":-0.2}]") != std::string::npos);
    CHECK(out.find("\"fineOther\":{\"fist\":{\"tone\":-1,\"bite\":0.5}}") != std::string::npos);
    CHECK(out.find("\"bpm\":95") != std::string::npos);
    CHECK(bd::presetToJson(one(out)) == out);
}

TEST_CASE("presetcodec_glide_sync_works_out_the_time_at_the_bpm", "[presetcodec]") {
    std::string t = knockWith(R"("glide": {"mode": "off", "ms": 90, "sync": false, "note": "1/16", "bpm": 120})",
                              R"("glide": {"mode": "legato", "ms": 5, "sync": true, "note": "1/8", "bpm": 90})");
    const Preset p = one(t);
    CHECK(p.spec.glide.sync);
    CHECK(p.spec.glide.note == 7);  // 1/8
    CHECK(p.spec.glide.ms == 333);  // round(0.5 * 60000 / 90)
    const std::string out = bd::presetToJson(p);
    CHECK(out.find("\"glide\":{\"mode\":\"legato\",\"ms\":333,\"sync\":true,\"note\":\"1/8\",\"bpm\":90}") != std::string::npos);
}

TEST_CASE("presetcodec_scalars_inside_their_type_are_clamped_in_strict", "[presetcodec]") {
    std::string t = knockWith(R"("sub":  {"on": false, "db": -6, "octave": 0})", R"("sub": {"on": true, "db": -50.04, "octave": -2})");
    t.replace(t.find("\"amount\": 0.18"), 14, "\"amount\": 3");
    t.replace(t.find("\"push\": 0.17"), 12, "\"push\": 7");
    const SoundSpec s = one(t).spec;
    CHECK(s.sub.db == -36);
    CHECK(s.sub.octave == -2);
    CHECK(s.dirt.amount == 1);
    CHECK(s.master.out.push == 1);
}

TEST_CASE("presetcodec_length_missing_is_the_last_dot_and_never_beyond", "[presetcodec]") {
    {
        std::string t = knockWith("\"length\": 260, ", "");
        CHECK(one(t).spec.length == 260);
    }
    {
        const std::string t = knockWith("\"length\": 260", "\"length\": 2000");
        CHECK(one(t).spec.length == 260);  // cut at the last loudness dot
    }
    {
        const std::string t = knockWith("\"length\": 260", "\"length\": 200");
        CHECK(one(t).spec.length == 200);  // inside the curve: the plugin's trim rule takes it from here
    }
}

// ---- strict refusals, one test per rule (page pCanon and pImport) ----

TEST_CASE("presetcodec_refuse_not_json", "[presetcodec]") {
    refused("{not json", "not a preset file");
    refused("", "not a preset file");
}

TEST_CASE("presetcodec_refuse_not_an_object", "[presetcodec]") {
    refused("[1,2]", "not a badoom preset");
    refused("5", "not a badoom preset");
    refused("null", "not a badoom preset");
}

TEST_CASE("presetcodec_refuse_other_format", "[presetcodec]") {
    refused(knockWith("badoom-preset", "other-thing"), "not a badoom preset");
    refused(knockWith("\"format\": \"badoom-preset\"", "\"format\": 5"), "not a badoom preset");
}

TEST_CASE("presetcodec_refuse_no_version", "[presetcodec]") {
    refused(knockWith("\"version\": 1,", ""), "no version");
    refused(knockWith("\"version\": 1", "\"version\": \"1\""), "no version");
}

TEST_CASE("presetcodec_refuse_newer_version", "[presetcodec]") {
    refused(knockWith("\"version\": 1", "\"version\": 2"), "made by a newer badoom (format 2");
}

TEST_CASE("presetcodec_refuse_old_or_fractional_version", "[presetcodec]") {
    refused(knockWith("\"version\": 1", "\"version\": 0"), "old format 0");
    refused(knockWith("\"version\": 1", "\"version\": 1.5"), "made by a newer badoom");  // above 1: newer, as the page says
    refused(knockWith("\"version\": 1", "\"version\": -1"), "old format -1");
}

TEST_CASE("presetcodec_refuse_no_curves", "[presetcodec]") {
    refused(R"({"format":"badoom-preset","version":1,"name":"x"})", "no curves");
    refused(R"({"format":"badoom-preset","version":1,"pitch":[{"t":0,"f":50,"c":0},{"t":10,"f":40,"c":0}]})", "no curves");
}

TEST_CASE("presetcodec_refuse_curve_with_one_dot", "[presetcodec]") {
    refused(knockWith(R"([{"t":0,"f":240,"c":-0.6},{"t":35,"f":62,"c":-0.3},{"t":120,"f":49,"c":0}])", R"([{"t":0,"f":240,"c":0}])"),
            "pitch: 2 to 8 dots needed");
    refused(knockWith(R"("pitch": [{"t":0,"f":240,"c":-0.6},{"t":35,"f":62,"c":-0.3},{"t":120,"f":49,"c":0}])", R"("pitch": 5)"),
            "pitch: 2 to 8 dots needed");
}

TEST_CASE("presetcodec_refuse_curve_with_nine_dots", "[presetcodec]") {
    std::string dots = "[";
    for (int i = 0; i < 9; ++i) dots += std::string(i ? "," : "") + "{\"t\":" + std::to_string(i * 10) + ",\"g\":0.5,\"c\":0}";
    dots += "]";
    refused(knockWith(R"([{"t":0,"g":1,"c":0},{"t":60,"g":0.85,"c":-0.2},{"t":170,"g":0.25,"c":-0.3},{"t":260,"g":0,"c":0}])", dots),
            "loudness: 2 to 8 dots needed");
}

TEST_CASE("presetcodec_refuse_number_that_is_text", "[presetcodec]") {
    refused(knockWith("\"f\":62", "\"f\":\"62\""), "pitch dot 2: not a number");
    refused(knockWith("\"t\":60", "\"t\":\"60\""), "loudness dot 2: not a number");
    refused(knockWith("\"c\":-0.3},{\"t\":120", "\"c\":\"x\"},{\"t\":120"), "pitch dot 2: not a number");
    refused(knockWith("\"amount\": 0.18", "\"amount\": \"0.18\""), "dirt amount: not a number");
    refused(knockWith("\"ms\": 90", "\"ms\": \"90\""), "glide time: not a number");
    refused(knockWith("\"db\": -6", "\"db\": \"-6\""), "sub level: not a number");
}

TEST_CASE("presetcodec_refuse_times_not_rising", "[presetcodec]") {
    refused(knockWith("\"t\":35", "\"t\":0"), "pitch dot 2: out of range");
    refused(knockWith("\"t\":120,\"f\":49", "\"t\":35,\"f\":49"), "pitch dot 3: out of range");
}

TEST_CASE("presetcodec_refuse_first_time_not_zero", "[presetcodec]") {
    refused(knockWith("\"t\":0,\"f\":240", "\"t\":5,\"f\":240"), "pitch dot 1: out of range");
}

TEST_CASE("presetcodec_refuse_time_beyond_3000", "[presetcodec]") {
    refused(knockWith("\"t\":260,\"g\":0", "\"t\":3001,\"g\":0"), "loudness dot 4: out of range");
}

TEST_CASE("presetcodec_refuse_value_out_of_range", "[presetcodec]") {
    refused(knockWith("\"g\":0.85", "\"g\":1.5"), "loudness dot 2: out of range");
    refused(knockWith("\"g\":0.85", "\"g\":-0.1"), "loudness dot 2: out of range");
    refused(knockWith("\"c\":-0.6", "\"c\":-1.2"), "pitch dot 1: out of range");
    refused(knockWith("\"c\":-0.3},{\"t\":120", "\"c\":1.01},{\"t\":120"), "pitch dot 2: out of range");
}

TEST_CASE("presetcodec_pitch_range_is_the_plugin_range_20_to_5000", "[presetcodec]") {
    refused(knockWith("\"f\":240", "\"f\":5001"), "pitch dot 1: out of range");
    refused(knockWith("\"f\":49", "\"f\":19.9"), "pitch dot 3: out of range");
    const SoundSpec s = one(knockWith("\"f\":240", "\"f\":4000")).spec;  // the page would refuse over 2000, the plugin takes it
    CHECK(s.pitch[0].v == 4000);
    CHECK(one(knockWith("\"f\":240", "\"f\":5000")).spec.pitch[0].v == 5000);
    CHECK(one(knockWith("\"f\":49", "\"f\":20")).spec.pitch[2].v == 20);
}

TEST_CASE("presetcodec_refuse_too_short_sound", "[presetcodec]") {
    refused(R"({"format":"badoom-preset","version":1,"pitch":[{"t":0,"f":50,"c":0},{"t":10,"f":40,"c":0}],
               "amp":[{"t":0,"g":1,"c":0},{"t":20,"g":0,"c":0}]})",
            "shorter than 30 ms");
}

TEST_CASE("presetcodec_refuse_length_out_of_range", "[presetcodec]") {
    refused(knockWith("\"length\": 260", "\"length\": 20"), "length: out of range");
    refused(knockWith("\"length\": 260", "\"length\": 4000"), "length: out of range");
    refused(knockWith("\"length\": 260", "\"length\": \"260\""), "length: out of range");
}

TEST_CASE("presetcodec_refuse_unknown_wave", "[presetcodec]") {
    refused(knockWith("\"wave\": \"sine\"", "\"wave\": \"noise\""), "wave: \"noise\" is not known here");
    refused(knockWith("\"wave\": \"sine\"", "\"wave\": 3"), "wave:");
}

TEST_CASE("presetcodec_refuse_unknown_dirt_character", "[presetcodec]") {
    refused(knockWith("\"ember\"", "\"mild\""), "dirt character: \"mild\" is not known here");
}

TEST_CASE("presetcodec_refuse_unknown_glide_mode", "[presetcodec]") {
    refused(knockWith("\"mode\": \"off\"", "\"mode\": \"sticky\""), "glide mode: \"sticky\" is not known here");
}

TEST_CASE("presetcodec_refuse_unknown_glide_note", "[presetcodec]") {
    refused(knockWith("\"note\": \"1/16\"", "\"note\": \"1/3\""), "glide note: \"1/3\" is not known here");
}

TEST_CASE("presetcodec_refuse_unknown_sub_octave", "[presetcodec]") {
    refused(knockWith("\"octave\": 0", "\"octave\": 1"), "sub octave");
    refused(knockWith("\"octave\": 0", "\"octave\": \"0\""), "sub octave");
}

TEST_CASE("presetcodec_refuse_unknown_play_style", "[presetcodec]") {
    refused(knockWith("\"playStyle\": \"trigger\"", "\"playStyle\": \"drone\""), "play style: \"drone\" is not known here");
}

TEST_CASE("presetcodec_refuse_dirt_fine_that_is_not_readable", "[presetcodec]") {
    refused(knockWith("\"fine\": null", "\"fine\": 3"), "dirt fine: not readable");
    refused(knockWith("\"fine\": null", "\"fine\": {\"tone\": \"dark\"}"), "dirt tone: not a number");
}

TEST_CASE("presetcodec_refuse_sub_dirt_glide_that_is_not_an_object", "[presetcodec]") {
    refused(knockWith("\"glide\": {\"mode\": \"off\", \"ms\": 90, \"sync\": false, \"note\": \"1/16\", \"bpm\": 120}", "\"glide\": 5"),
            "not readable");
}

TEST_CASE("presetcodec_refuse_bank_with_one_bad_preset_whole", "[presetcodec]") {
    std::vector<Preset> three = {bd::factoryPresets()[0], bd::factoryPresets()[1], bd::factoryPresets()[2]};
    std::string text = bd::bankToJson(three);
    const std::size_t at = text.find("\"wave\":\"sine\"", text.find("\"name\":\"Knock\""));
    REQUIRE(at != std::string::npos);
    text.replace(at, 13, "\"wave\":\"tuba\"");
    const PresetResult r = strictRead(text);
    CHECK(r.presets.empty());
    CHECK(r.err.rfind("preset 2: wave:", 0) == 0);
}

TEST_CASE("presetcodec_refuse_bank_without_presets_or_version", "[presetcodec]") {
    refused(R"({"format":"badoom-presets","version":1,"presets":[]})", "no presets in it");
    refused(R"({"format":"badoom-presets","version":1})", "no presets in it");
    refused(R"({"format":"badoom-presets","presets":[]})", "no version");
    refused(R"({"format":"badoom-presets","version":2,"presets":[]})", "made by a newer badoom");
}

// ---- not strict ----

TEST_CASE("presetcodec_not_strict_clamps_like_from_json", "[presetcodec]") {
    std::string t = knockWith("\"g\":0.85", "\"g\":1.5");
    t.replace(t.find("\"wave\": \"sine\""), 14, "\"wave\": \"noise\"");
    t.replace(t.find("\"version\": 1"), 12, "\"version\": 7");
    const PresetResult r = bd::parsePresets(t, false);
    REQUIRE(r.err.empty());
    REQUIRE(r.presets.size() == 1);
    const SoundSpec& s = r.presets[0].spec;
    CHECK(s.amp[1].v == 1);
    CHECK(s.wave == bd::Wave::Sine);
    // and the structure is still needed
    CHECK_FALSE(bd::parsePresets("[1]", false).err.empty());
    CHECK_FALSE(bd::parsePresets(R"({"format":"x","pitch":[],"amp":[]})", false).err.empty());
    CHECK_FALSE(bd::parsePresets(R"({"pitch":[{"t":0,"f":50}],"amp":[{"t":0,"g":1},{"t":99,"g":0}]})", false).err.empty());
}

TEST_CASE("presetcodec_not_strict_sorts_and_cuts_dots", "[presetcodec]") {
    std::string amp = "[";
    for (int i = 9; i >= 0; --i) amp += std::string(i < 9 ? "," : "") + "{\"t\":" + std::to_string(i * 100) + ",\"g\":0.5,\"c\":0}";
    amp += "]";
    const std::string t = R"({"pitch":[{"t":50,"f":90,"c":0},{"t":0,"f":200,"c":0}],"amp":)" + amp + "}";
    const SoundSpec s = one(t, false).spec;
    CHECK(s.amp.size() == 8);
    CHECK(s.amp[0].t == 0);
    CHECK(s.pitch[0].v == 200);
}

// ---- size, banks, plain SoundSpec, names ----

TEST_CASE("presetcodec_over_16_mib_is_refused_before_parsing", "[presetcodec]") {
    static_assert(bd::kMaxPresetBytes == (16u << 20));
    // a text that would take long to read: refusal must not look at it
    const std::string big(bd::kMaxPresetBytes + 1, '[');
    const auto t0 = std::chrono::steady_clock::now();
    const PresetResult r = bd::parsePresets(big, true);
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(r.presets.empty());
    CHECK(r.err.find("too big") != std::string::npos);
    CHECK(ms < 50);
    // exactly the limit is read (and is just not a preset here)
    const std::string edge(bd::kMaxPresetBytes, ' ');
    CHECK(bd::parsePresets(edge, true).err.find("too big") == std::string::npos);
}

TEST_CASE("presetcodec_bank_of_three", "[presetcodec]") {
    const auto& f = bd::factoryPresets();
    const std::vector<Preset> three = {f[3], f[5], f[6]};
    const std::string text = bd::bankToJson(three);
    CHECK(text.rfind("{\"format\":\"badoom-presets\",\"version\":1,\"presets\":[{\"format\":\"badoom-preset\"", 0) == 0);
    const PresetResult r = strictRead(text);
    REQUIRE(r.err.empty());
    CHECK(r.bank);
    REQUIRE(r.presets.size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(r.presets[i].name == three[i].name);
        CHECK(bd::sameSound(r.presets[i], three[i]));
    }
    CHECK(bd::bankToJson(r.presets) == text);
    // a list with one preset is still a list; a list without 'format' but with 'presets' is read too
    const PresetResult one1 = strictRead(bd::bankToJson({f[0]}));
    CHECK(one1.bank);
    CHECK(one1.presets.size() == 1);
    std::string noFormat = text;
    noFormat.replace(noFormat.find("\"format\":\"badoom-presets\","), 26, "");
    CHECK(strictRead(noFormat).presets.size() == 3);
}

TEST_CASE("presetcodec_plain_sound_spec_is_named_after_the_file", "[presetcodec]") {
    SoundSpec s = bd::legacy808();
    s.length = 600;
    const std::string text = specText(s);  // version 1, no 'format', no name
    const Preset p = one(text, true, "badoom-My Kick.json");
    CHECK(p.name == "My Kick");
    CHECK(p.spec.length == 600);
    CHECK(p.spec.pitch == s.pitch);
    CHECK(p.spec.amp == s.amp);
    CHECK(one(text, true, "/some/dir/Thud.JSON").name == "Thud");
    CHECK(one(text, true, "plain").name == "plain");
    CHECK(one(text, true).name == "preset");
    // a name in the JSON beats the file name
    std::string named = text;
    named.insert(1, "\"name\":\"Mine\",");
    CHECK(one(named, true, "file.json").name == "Mine");
    // a plain spec needs a version like any preset (the page: 'no version in it')
    refused(R"({"pitch":[{"t":0,"f":90,"c":0},{"t":40,"f":50,"c":0}],"amp":[{"t":0,"g":1,"c":0},{"t":300,"g":0,"c":0}]})", "no version");
}

TEST_CASE("presetcodec_name_clean_up", "[presetcodec]") {
    CHECK(bd::cleanPresetName("Knock") == "Knock");
    CHECK(bd::cleanPresetName("  a\tb\n\nc  ") == "a b c");
    CHECK(bd::cleanPresetName(std::string("x\x01y\x7fz")) == "x y z");
    CHECK(bd::cleanPresetName("   ") == "");
    CHECK(bd::cleanPresetName("") == "");
    const std::string long40(40, 'a');
    CHECK(bd::cleanPresetName(long40) == std::string(32, 'a'));
    // cut inside, then trimmed again
    CHECK(bd::cleanPresetName(std::string(31, 'a') + " bbbb") == std::string(31, 'a'));
    // 32 code points, not bytes
    std::string ru;
    for (int i = 0; i < 40; ++i) ru += "\xD0\xB1";  // Cyrillic be, two bytes
    std::string want;
    for (int i = 0; i < 32; ++i) want += "\xD0\xB1";
    CHECK(bd::cleanPresetName(ru) == want);
    // the name of a preset text is cleaned
    const Preset p = one(knockWith("\"name\": \"Knock\"", "\"name\": \"  Kn\\tock   hard \""));
    CHECK(p.name == "Kn ock hard");
    // an empty or missing name takes the preset default
    CHECK(one(knockWith("\"name\": \"Knock\"", "\"name\": \"  \"")).name == "preset");
}

TEST_CASE("presetcodec_same_sound_ignores_the_name_only", "[presetcodec]") {
    const Preset a = bd::factoryPresets()[1];
    Preset b = a;
    b.name = "Other";
    CHECK(bd::sameSound(a, b));
    b.spec.pitch[0].v = 241;
    CHECK_FALSE(bd::sameSound(a, b));
    Preset c = a;
    c.spec.master.out.push = 0.18;
    CHECK_FALSE(bd::sameSound(a, c));
    Preset d = a;
    d.spec.ampHold = 1;
    CHECK_FALSE(bd::sameSound(a, d));
    Preset e = a;
    e.extras.set("bpm", 100);
    CHECK_FALSE(bd::sameSound(a, e));  // bpm is a part of the page key (glide.bpm)
    CHECK_FALSE(bd::sameSound(bd::factoryPresets()[0], bd::factoryPresets()[1]));
}

TEST_CASE("presetcodec_refuse_bank_over_1000", "[presetcodec]") {
    const auto& f = bd::factoryPresets();
    std::vector<bd::Preset> many(1000, f.front());
    const auto ok = bd::parsePresets(bd::bankToJson(many), true);
    CHECK(ok.err.empty());
    CHECK(ok.presets.size() == 1000);
    many.push_back(f.front());
    const auto r = bd::parsePresets(bd::bankToJson(many), true);
    CHECK(r.err.find("too many presets") != std::string::npos);
    CHECK(r.presets.empty());
}

// ---- the plugin path keys (PLAN v3.1 C1, C2, C4): mix, bend, env, layer.hit.lp, layer.noise.len travel through the text ----

namespace {

// a sound of the new envelope: env mark, attack 0.5 ms, an extra dot, sustain at sustainMs, length = sustain + 10
Preset newEnvPreset(double sustainMs) {
    Preset p;
    p.name = "Env";
    p.spec = bd::factory808();
    p.spec.version = 1;
    p.spec.env = 1;
    p.spec.amp = {{0, 0, 0.1}, {0.5, 0.9, -0.2}, {sustainMs, 0.6, 0}};
    p.spec.ampHold = 2;
    p.spec.release.mode = SoundSpec::Release::Mode::time;
    p.spec.release.ms = 40;
    p.spec.release.c = -0.3;
    p.spec.length = std::max(30.0, std::min(3000.0, sustainMs + 10));
    p.extras = bd::json::Value::object();
    p.extras.set("bpm", 120);
    return p;
}

Preset withMix(Preset p) {
    p.spec.mix.present = true;
    p.spec.mix.body = {-12, true};
    p.spec.mix.hit = {-60, false};
    p.spec.mix.sample.db = -3;
    p.spec.mix.sample.on = true;
    p.spec.mix.sample.offset = 4;
    p.spec.mix.sample.hp = 120;
    p.spec.mix.sample.lp = 9000;
    p.spec.mix.noise = {-20, true};
    p.spec.mix.sub = {12, false};
    return p;
}

void roundTrips(const Preset& p) {
    const std::string text = bd::presetToJson(p);
    const Preset q = one(text);
    CHECK(specText(q.spec) == specText(p.spec));
    CHECK(bd::sameSound(p, q));
    CHECK(bd::presetToJson(q) == text);
    CHECK(q.spec.mix == p.spec.mix);
    CHECK(q.spec.mix.present == p.spec.mix.present);
    CHECK(q.spec.bend == p.spec.bend);
    CHECK(q.spec.env == p.spec.env);
    CHECK(q.spec.length == p.spec.length);
    CHECK(q.spec.layer.hit.lp == p.spec.layer.hit.lp);
    CHECK(q.spec.layer.noise.len == p.spec.layer.noise.len);
}

}  // namespace

TEST_CASE("presetcodec_plugin_mix_five_lanes_round_trip", "[presetcodec]") {
    const Preset p = withMix(newEnvPreset(300));
    const std::string text = bd::presetToJson(p);
    CHECK(text.find("\"mix\":{") != std::string::npos);
    roundTrips(p);
    const Preset q = one(text);
    CHECK(q.spec.mix.present);
    CHECK(q.spec.mix.body.db == -12);
    CHECK(q.spec.mix.hit.db == -60);
    CHECK_FALSE(q.spec.mix.hit.on);
    CHECK(q.spec.mix.sample.hp == 120);
    CHECK(q.spec.mix.noise.db == -20);
    CHECK(q.spec.mix.sub.db == 12);
    CHECK_FALSE(q.spec.mix.sub.on);
}

TEST_CASE("presetcodec_plugin_mix_off_lane_survives", "[presetcodec]") {
    Preset p = newEnvPreset(300);
    p.spec.mix.present = true;
    p.spec.mix.body = {-60, true};  // -60 = off
    roundTrips(p);
    CHECK(one(bd::presetToJson(p)).spec.mix.body.db == -60);
}

TEST_CASE("presetcodec_plugin_bend_and_layer_keys_round_trip", "[presetcodec]") {
    Preset p = newEnvPreset(300);
    p.spec.bend = 0.5;
    p.spec.layer.noise.len = SoundSpec::Layer::Noise::Len::note;
    p.spec.layer.hit.lp = 3000;
    const std::string text = bd::presetToJson(p);
    CHECK(text.find("\"bend\":0.5") != std::string::npos);
    roundTrips(p);
    const Preset q = one(text);
    CHECK(q.spec.bend == 0.5);
    CHECK(q.spec.layer.noise.len == SoundSpec::Layer::Noise::Len::note);
    CHECK(q.spec.layer.hit.lp == 3000);
}

TEST_CASE("presetcodec_plugin_env_sustain_5_ms_is_kept", "[presetcodec]") {
    const Preset p = newEnvPreset(5);
    const std::string text = bd::presetToJson(p);
    CHECK(text.find("\"env\":1") != std::string::npos);
    roundTrips(p);
    const Preset q = one(text);
    CHECK(q.spec.amp.back().t == 5);
    CHECK(q.spec.env == 1);
    // the same with the mix and the bend
    Preset m = withMix(p);
    m.spec.bend = -0.25;
    roundTrips(m);
}

TEST_CASE("presetcodec_plugin_env_length_longer_than_the_sustain_is_kept", "[presetcodec]") {
    const Preset p = newEnvPreset(500);
    REQUIRE(p.spec.length == 510);
    roundTrips(p);
}

TEST_CASE("presetcodec_plugin_sustain_5_ms_without_the_env_mark_is_too_short", "[presetcodec]") {
    Preset p = newEnvPreset(5);
    p.spec.env = 0;
    const std::string text = bd::presetToJson(p);
    CHECK(text.find("\"env\"") == std::string::npos);
    refused(text, "shorter than 30 ms");
    // not strict: it is read, the length is clamped as before
    const Preset q = one(text, false);
    CHECK(q.spec.length == 30);
}

TEST_CASE("presetcodec_plugin_bank_of_two_new_sounds", "[presetcodec]") {
    Preset a = withMix(newEnvPreset(5));
    a.name = "A";
    a.spec.bend = 0.5;
    Preset b = newEnvPreset(800);
    b.name = "B";
    b.spec.layer.hit.lp = 3000;
    b.spec.layer.noise.len = SoundSpec::Layer::Noise::Len::note;
    const std::vector<Preset> two = {a, b};
    const std::string text = bd::bankToJson(two);
    const PresetResult r = strictRead(text);
    INFO(r.err);
    REQUIRE(r.err.empty());
    REQUIRE(r.presets.size() == 2);
    CHECK(bd::sameSound(r.presets[0], a));
    CHECK(bd::sameSound(r.presets[1], b));
    CHECK(r.presets[0].spec.mix == a.spec.mix);
    CHECK(r.presets[0].spec.bend == 0.5);
    CHECK(r.presets[1].spec.layer.hit.lp == 3000);
    CHECK(bd::bankToJson(r.presets) == text);
}

TEST_CASE("presetcodec_plugin_keys_not_written_when_the_spec_has_none", "[presetcodec]") {
    for (const Preset& f : bd::factoryPresets()) {
        const std::string text = bd::presetToJson(f);
        CHECK(text.find("\"mix\"") == std::string::npos);
        CHECK(text.find("\"bend\"") == std::string::npos);
        CHECK(text.find("\"env\"") == std::string::npos);
    }
}

TEST_CASE("presetcodec_plugin_keys_of_the_wrong_type", "[presetcodec]") {
    refused(knockWith(R"("outDb": 0)", R"("outDb": 0, "mix": 5)"), "mix: not readable");
    refused(knockWith(R"("outDb": 0)", R"("outDb": 0, "bend": "x")"), "bend:");
    refused(knockWith(R"("outDb": 0)", R"("outDb": 0, "env": [1])"), "env:");
    // not strict: the key is skipped
    const Preset q = one(knockWith(R"("outDb": 0)", R"("outDb": 0, "mix": 5, "bend": "x", "env": "y")"), false);
    CHECK_FALSE(q.spec.mix.present);
    CHECK(q.spec.bend == 0);
    CHECK(q.spec.env == 0);
    // the right types are taken
    const Preset w = one(knockWith(R"("outDb": 0)", R"("outDb": 0, "mix": {"body": {"db": -6, "on": true}}, "bend": 0.4, "env": 1)"));
    CHECK(w.spec.mix.present);
    CHECK(w.spec.mix.body.db == -6);
    CHECK(w.spec.bend == 0.4);
    CHECK(w.spec.env == 1);
}

TEST_CASE("presetcodec_release_ms_range_follows_env", "[presetcodec]") {
    // env 0 (page path): 0..2000 as ever
    const Preset a = one(knockWith(R"("outDb": 0)", R"("outDb": 0, "release": {"mode": "time", "ms": 3500, "c": -0.3})"));
    CHECK(a.spec.release.ms == 2000);
    // env >= 1 (v4): 0.5..4000
    const Preset b = one(knockWith(R"("outDb": 0)", R"("outDb": 0, "env": 1, "release": {"mode": "time", "ms": 3500, "c": -0.3})"));
    CHECK(b.spec.release.ms == 3500);
    const Preset c = one(knockWith(R"("outDb": 0)", R"("outDb": 0, "env": 1, "release": {"mode": "time", "ms": 9000, "c": -0.3})"));
    CHECK(c.spec.release.ms == 4000);
    const Preset d = one(knockWith(R"("outDb": 0)", R"("outDb": 0, "env": 1, "release": {"mode": "time", "ms": 0, "c": -0.3})"));
    CHECK(d.spec.release.ms == 0.5);
}

TEST_CASE("presetcodec_release_points_and_long_release_round_trip", "[presetcodec]") {
    Preset p = one(kKnock);
    p.spec.env = 1;
    p.spec.release.mode = SoundSpec::Release::Mode::time;
    p.spec.release.ms = 3500;
    p.spec.release.c = -0.4;
    p.spec.release.pts = {bd::RelPt{0.3, 0.6, 0.2}, bd::RelPt{0.7, 0.2, -0.5}};
    const std::string text = bd::presetToJson(p);
    const Preset q = one(text);
    CHECK(q.spec.release.ms == 3500);
    CHECK(q.spec.release.c == -0.4);
    REQUIRE(q.spec.release.pts.size() == 2);
    CHECK(q.spec.release.pts == p.spec.release.pts);
    // the text is stable: the key order release {mode, ms, c, pts}, and writing it again gives the same bytes
    CHECK(bd::presetToJson(q) == text);
    const std::size_t m = text.find("\"mode\":\"time\"");
    REQUIRE(m != std::string::npos);
    CHECK(text.find("\"ms\":3500", m) < text.find("\"c\":-0.4", m));
    CHECK(text.find("\"c\":-0.4", m) < text.find("\"pts\"", m));
    // no points: no key
    p.spec.release.pts.clear();
    CHECK(bd::presetToJson(p).find("\"pts\"") == std::string::npos);
}
