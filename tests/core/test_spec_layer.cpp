// spec_layer_: the layer section of the SoundSpec (PLAN 3.1 layer part, 3.2 LayerSample): noise and hit (click or sample),
// defaults, clamps, enums, sample round trip, resampled and cut samples, hash mode, shared pointer.
#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/sample.h"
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

using Source = bd::SoundSpec::Layer::Hit::Source;

// a deterministic Float32 mono ramp-sine of n frames as base64
std::string tone(std::size_t n, double cycles = 7) {
    std::vector<float> f(n);
    for (std::size_t i = 0; i < n; ++i)
        f[i] = static_cast<float>(0.5 * std::sin(6.283185307179586 * cycles * static_cast<double>(i) / static_cast<double>(n)));
    return bd::f32ToB64(f);
}

std::string layerText(const std::string& noise, const std::string& hit) {
    return R"({"layer":{"noise":)" + noise + R"(,"hit":)" + hit + "}}";
}

std::string sampleText(const std::string& name, int sr, const std::string& b64) {
    return R"({"source":"sample","sample":{"name":")" + name + R"(","sr":)" + std::to_string(sr) + R"(,"b64":")" + b64 + R"("}})";
}

}  // namespace

TEST_CASE("spec_layer_defaults", "[spec_layer]") {
    const bd::SoundSpec s;
    CHECK(s.layer.noise.level == 0);
    CHECK(s.layer.noise.type == bd::NoiseType::Bp);
    CHECK(s.layer.noise.freq == 3000);
    CHECK(s.layer.noise.freqEnd == 3000);
    CHECK(s.layer.noise.sweep == 30);
    CHECK(s.layer.noise.q == 0.8);
    CHECK(s.layer.noise.attack == 0.5);
    CHECK(s.layer.noise.hold == 0);
    CHECK(s.layer.noise.decay == 40);
    CHECK(s.layer.hit.source == Source::off);
    CHECK(s.layer.hit.level == 0.4);
    CHECK(s.layer.hit.offset == 0);
    CHECK(s.layer.hit.hp == 20);
    CHECK(s.layer.hit.click.noise == 0.5);
    CHECK(s.layer.hit.click.blip == 0.5);
    CHECK(s.layer.hit.click.decay == 6);
    CHECK(s.layer.hit.click.tone == 4000);
    CHECK(s.layer.hit.click.pitch == 1500);
    CHECK(s.layer.hit.sample == nullptr);

    // factory, legacy, an empty object and a text without the layer all load with the layer off
    for (const bd::SoundSpec& d : {bd::factory808(), bd::legacy808(), load("{}"), load(R"({"amp":[]})"), load(R"({"layer":5})"),
                                   load(R"({"layer":{"noise":null,"hit":[]}})")}) {
        CHECK(d.layer.noise.level == 0);
        CHECK(d.layer.hit.source == Source::off);
        CHECK(d.layer.hit.sample == nullptr);
        CHECK(d.layer.noise.freq == 3000);
        CHECK(d.layer.hit.click.pitch == 1500);
    }
    // the writer always writes the layer
    const std::string text = write(bd::legacy808());
    CHECK(text.find(R"("layer":{"noise":{"level":0,"type":"bp","freq":3000,"freqEnd":3000,"sweep":30,"q":0.8,"attack":0.5,"hold":0,)"
                    R"("decay":40},"hit":{"source":"off","level":0.4,"offset":0,"hp":20,"follow":false,"click":{"noise":0.5,"blip":0.5,"decay":6,)"
                    R"("tone":4000,"pitch":1500},"sample":null}})") != std::string::npos);
}

TEST_CASE("spec_layer_clamps_every_field", "[spec_layer]") {
    const std::string hiN =
        R"({"level":99,"freq":1e9,"freqEnd":1e9,"sweep":1e9,"q":1e9,"attack":1e9,"hold":1e9,"decay":1e9})";
    const std::string loN = R"({"level":-5,"freq":-1,"freqEnd":-1,"sweep":-1,"q":-1,"attack":-1,"hold":-1,"decay":-1})";
    const std::string hiH =
        R"({"level":99,"offset":99,"hp":1e9,"click":{"noise":9,"blip":9,"decay":1e9,"tone":1e9,"pitch":1e9}})";
    const std::string loH = R"({"level":-1,"offset":-1,"hp":-1,"click":{"noise":-1,"blip":-1,"decay":-1,"tone":-1,"pitch":-1}})";

    const bd::SoundSpec hi = load(layerText(hiN, hiH));
    CHECK(hi.layer.noise.level == 3);
    CHECK(hi.layer.noise.freq == 20000);
    CHECK(hi.layer.noise.freqEnd == 20000);
    CHECK(hi.layer.noise.sweep == 2000);
    CHECK(hi.layer.noise.q == 12);
    CHECK(hi.layer.noise.attack == 200);
    CHECK(hi.layer.noise.hold == 2000);
    CHECK(hi.layer.noise.decay == 3000);
    CHECK(hi.layer.hit.level == 1.5);
    CHECK(hi.layer.hit.offset == 20);
    CHECK(hi.layer.hit.hp == 5000);
    CHECK(hi.layer.hit.click.noise == 1);
    CHECK(hi.layer.hit.click.blip == 1);
    CHECK(hi.layer.hit.click.decay == 60);
    CHECK(hi.layer.hit.click.tone == 16000);
    CHECK(hi.layer.hit.click.pitch == 5000);

    const bd::SoundSpec lo = load(layerText(loN, loH));
    CHECK(lo.layer.noise.level == 0);
    CHECK(lo.layer.noise.freq == 20);
    CHECK(lo.layer.noise.freqEnd == 20);
    CHECK(lo.layer.noise.sweep == 0);
    CHECK(lo.layer.noise.q == 0.3);
    CHECK(lo.layer.noise.attack == 0);
    CHECK(lo.layer.noise.hold == 0);
    CHECK(lo.layer.noise.decay == 1);
    CHECK(lo.layer.hit.level == 0);
    CHECK(lo.layer.hit.offset == 0);
    CHECK(lo.layer.hit.hp == 20);
    CHECK(lo.layer.hit.click.noise == 0);
    CHECK(lo.layer.hit.click.blip == 0);
    CHECK(lo.layer.hit.click.decay == 0.5);
    CHECK(lo.layer.hit.click.tone == 200);
    CHECK(lo.layer.hit.click.pitch == 100);

    // wrong types take the defaults
    const bd::SoundSpec wt = load(layerText(R"({"level":"x","freq":null,"q":true,"decay":[]})", R"({"level":"1","click":{"pitch":{}}})"));
    CHECK(wt.layer.noise.level == 0);
    CHECK(wt.layer.noise.freq == 3000);
    CHECK(wt.layer.noise.q == 0.8);
    CHECK(wt.layer.noise.decay == 40);
    CHECK(wt.layer.hit.level == 0.4);
    CHECK(wt.layer.hit.click.pitch == 1500);

    // clamped values are written back clamped and stable
    CHECK(write(load(write(hi))) == write(hi));
    CHECK(write(load(write(lo))) == write(lo));
}

TEST_CASE("spec_layer_unknown_type_and_source", "[spec_layer]") {
    const bd::SoundSpec a = load(layerText(R"({"level":1,"type":"notch"})", R"({"source":"laser","level":1})"));
    CHECK(a.layer.noise.type == bd::NoiseType::Bp);
    CHECK(a.layer.hit.source == Source::off);
    const bd::SoundSpec b = load(layerText(R"({"type":5})", R"({"source":null})"));
    CHECK(b.layer.noise.type == bd::NoiseType::Bp);
    CHECK(b.layer.hit.source == Source::off);

    CHECK(load(layerText(R"({"type":"lp"})", "{}")).layer.noise.type == bd::NoiseType::Lp);
    CHECK(load(layerText(R"({"type":"bp"})", "{}")).layer.noise.type == bd::NoiseType::Bp);
    CHECK(load(layerText(R"({"type":"hp"})", "{}")).layer.noise.type == bd::NoiseType::Hp);
    CHECK(load(layerText("{}", R"({"source":"off"})")).layer.hit.source == Source::off);
    CHECK(load(layerText("{}", R"({"source":"click"})")).layer.hit.source == Source::click);
    CHECK(load(layerText("{}", R"({"source":"sample"})")).layer.hit.source == Source::sample);
    // source sample without a sample object: stays sample with a null pointer (a silent hit)
    CHECK(load(layerText("{}", R"({"source":"sample"})")).layer.hit.sample == nullptr);

    // every enum value survives a round trip
    for (const char* t : {"lp", "bp", "hp"})
        for (const char* src : {"off", "click", "sample"}) {
            const bd::SoundSpec s = load(layerText(std::string(R"({"type":")") + t + R"("})", std::string(R"({"source":")") + src + R"("})"));
            const std::string w = write(s);
            CHECK(w.find(std::string(R"("type":")") + t + '"') != std::string::npos);
            CHECK(w.find(std::string(R"("source":")") + src + '"') != std::string::npos);
            CHECK(write(load(w)) == w);
        }
}

TEST_CASE("spec_layer_sample_round_trip_byte_identical", "[spec_layer]") {
    const std::string b64 = tone(4800);
    const bd::SoundSpec s = load(layerText("{}", sampleText("kick one", 48000, b64)));
    REQUIRE(s.layer.hit.sample != nullptr);
    CHECK(s.layer.hit.source == Source::sample);
    CHECK(s.layer.hit.sample->name == "kick one");
    CHECK(s.layer.hit.sample->srcSr == 48000);
    CHECK(s.layer.hit.sample->b64 == b64);
    CHECK(s.layer.hit.sample->pcm.size() == 4800);

    const std::string text = write(s);
    CHECK(text.find(R"("sample":{"name":"kick one","sr":48000,"b64":")" + b64 + R"("}})") != std::string::npos);
    const bd::SoundSpec again = load(text);
    REQUIRE(again.layer.hit.sample != nullptr);
    CHECK(write(again) == text);
    CHECK(again.layer.hit.sample->hash == s.layer.hit.sample->hash);
    CHECK(again.layer.hit.sample->pcm == s.layer.hit.sample->pcm);

    // a text (not only a spec) goes through twice unchanged, also with the rest of the sound in it
    bd::SoundSpec f = bd::factory808();
    f.layer = s.layer;
    const std::string ft = write(f);
    CHECK(write(load(ft)) == ft);
}

TEST_CASE("spec_layer_sample_44100_resampled_but_saved_as_given", "[spec_layer]") {
    const std::size_t n = 4410;
    const std::string b64 = tone(n);
    const bd::SoundSpec s = load(layerText("{}", sampleText("cd", 44100, b64)));
    REQUIRE(s.layer.hit.sample != nullptr);
    const bd::LayerSample& ls = *s.layer.hit.sample;
    CHECK(ls.pcm.size() == static_cast<std::size_t>(std::floor(static_cast<double>(n) * 48000.0 / 44100.0)));  // 4800
    CHECK(ls.srcSr == 44100);
    CHECK(ls.b64 == b64);
    const std::string text = write(s);
    CHECK(text.find(R"("sr":44100,"b64":")" + b64 + '"') != std::string::npos);
    CHECK(write(load(text)) == text);

    // a few more rates: the frame count is floor(n * 48000 / sr), the text is kept
    for (int sr : {8000, 22050, 32000, 96000}) {
        const std::size_t m = 3000;
        const std::string b = tone(m);
        const bd::SoundSpec r = load(layerText("{}", sampleText("r", sr, b)));
        REQUIRE(r.layer.hit.sample != nullptr);
        CHECK(r.layer.hit.sample->pcm.size() == static_cast<std::size_t>(std::floor(static_cast<double>(m) * 48000.0 / sr)));
        CHECK(r.layer.hit.sample->srcSr == sr);
        CHECK(r.layer.hit.sample->b64 == b);
    }
}

TEST_CASE("spec_layer_sample_longer_than_3s_is_cut_and_reencoded", "[spec_layer]") {
    const std::size_t n = 150000;  // 3.125 s at 48 kHz
    std::vector<float> raw(n);
    for (std::size_t i = 0; i < n; ++i) raw[i] = static_cast<float>(i % 1000) / 2000.0f;
    const bd::SoundSpec s = load(layerText("{}", sampleText("long", 48000, bd::f32ToB64(raw))));
    REQUIRE(s.layer.hit.sample != nullptr);
    const bd::LayerSample& ls = *s.layer.hit.sample;
    CHECK(ls.pcm.size() == bd::kMaxSampleFrames);
    CHECK(ls.srcSr == 48000);
    const std::vector<float> head(raw.begin(), raw.begin() + static_cast<std::ptrdiff_t>(bd::kMaxSampleFrames));
    CHECK(ls.b64 == bd::f32ToB64(head));
    CHECK(ls.pcm == head);
    const std::string text = write(s);
    CHECK(write(load(text)) == text);  // after the cut the text is stable

    // 44.1 kHz and longer than 3 s after the resample: cut, re-encoded at 48000
    const std::size_t m = 140000;  // 3.17 s at 44.1 kHz = 152381 frames at 48 kHz
    std::vector<float> raw2(m);
    for (std::size_t i = 0; i < m; ++i) raw2[i] = static_cast<float>(std::sin(0.01 * static_cast<double>(i))) * 0.5f;
    const bd::SoundSpec s2 = load(layerText("{}", sampleText("long44", 44100, bd::f32ToB64(raw2))));
    REQUIRE(s2.layer.hit.sample != nullptr);
    CHECK(s2.layer.hit.sample->pcm.size() == bd::kMaxSampleFrames);
    CHECK(s2.layer.hit.sample->srcSr == 48000);
    CHECK(s2.layer.hit.sample->b64 == bd::f32ToB64(s2.layer.hit.sample->pcm));
    const std::string t2 = write(s2);
    CHECK(write(load(t2)) == t2);
}

TEST_CASE("spec_layer_broken_sample_is_null", "[spec_layer]") {
    const std::string good = tone(480);
    // broken b64: nothing decodable, shorter than one float
    for (const char* b : {"", "!!!!", "AAA", "====", "A"}) {
        const bd::SoundSpec s = load(layerText("{}", sampleText("x", 48000, b)));
        CHECK(s.layer.hit.sample == nullptr);
        CHECK(s.layer.hit.source == Source::sample);  // the source is kept, the hit is silent
        const std::string w = write(s);
        CHECK(w.find(R"("sample":null)") != std::string::npos);
        CHECK(write(load(w)) == w);
    }
    // sample is not an object, b64 missing or wrong type, sr missing or out of range
    for (const char* h : {R"({"source":"sample","sample":5})", R"({"source":"sample","sample":"abc"})",
                          R"({"source":"sample","sample":[]})", R"({"source":"sample","sample":{"sr":48000}})",
                          R"({"source":"sample","sample":{"sr":48000,"b64":5}})",
                          R"({"source":"sample","sample":{"b64":"AAAAAAAA"}})",
                          R"({"source":"sample","sample":{"sr":"48000","b64":"AAAAAAAA"}})",
                          R"({"source":"sample","sample":{"sr":7999,"b64":"AAAAAAAA"}})",
                          R"({"source":"sample","sample":{"sr":384001,"b64":"AAAAAAAA"}})"}) {
        const bd::SoundSpec s = load(layerText("{}", h));
        INFO(h);
        CHECK(s.layer.hit.sample == nullptr);
    }
    // the edges of the sr range are accepted
    CHECK(load(layerText("{}", sampleText("lo", 8000, good))).layer.hit.sample != nullptr);
    CHECK(load(layerText("{}", sampleText("hi", 384000, good))).layer.hit.sample != nullptr);
    // a missing name is an empty name; a name over 64 characters is cut by makeSample
    const bd::SoundSpec nn = load(R"({"layer":{"hit":{"source":"sample","sample":{"sr":48000,"b64":")" + good + R"("}}}})");
    REQUIRE(nn.layer.hit.sample != nullptr);
    CHECK(nn.layer.hit.sample->name.empty());
    const bd::SoundSpec ln = load(layerText("{}", sampleText(std::string(100, 'a'), 48000, good)));
    REQUIRE(ln.layer.hit.sample != nullptr);
    CHECK(ln.layer.hit.sample->name.size() == 64);
    // NaN-free: a b64 with NaN floats gives a cleaned sample, re-encoded at 48000
    std::vector<float> bad(100, 0.25f);
    bad[10] = std::nanf("");
    const bd::SoundSpec c = load(layerText("{}", sampleText("nan", 44100, bd::f32ToB64(bad))));
    REQUIRE(c.layer.hit.sample != nullptr);
    for (float v : c.layer.hit.sample->pcm) CHECK(std::isfinite(v));
    CHECK(c.layer.hit.sample->srcSr == 48000);
}

TEST_CASE("spec_layer_hash_mode_has_no_b64", "[spec_layer]") {
    const std::string b64 = tone(4800);
    const bd::SoundSpec s = load(layerText(R"({"level":1})", sampleText("snare", 44100, b64)));
    REQUIRE(s.layer.hit.sample != nullptr);
    const std::string h = bd::json::write(bd::toJson(s, true));
    CHECK(h.find(b64) == std::string::npos);
    CHECK(h.find("b64") == std::string::npos);
    CHECK(h.find(R"("sr")") == std::string::npos);
    const std::string key = R"("sample":{"name":"snare","hash":")";
    const std::size_t at = h.find(key);
    REQUIRE(at != std::string::npos);
    const std::string hex = h.substr(at + key.size(), 16);
    CHECK(h.substr(at + key.size() + 16, 1) == "\"");
    for (char c : hex) CHECK(((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')));
    char want[17];
    std::snprintf(want, sizeof want, "%016llx", static_cast<unsigned long long>(s.layer.hit.sample->hash));
    CHECK(hex == want);
    CHECK(h.find(R"(","n":)" + std::to_string(s.layer.hit.sample->pcm.size()) + "}") != std::string::npos);
    // the default mode is the full text, and it carries the b64
    CHECK(write(s).find(b64) != std::string::npos);
    CHECK(bd::json::write(bd::toJson(s, false)) == write(s));

    // another sample: another hash; the same pcm: the same hash
    const bd::SoundSpec o = load(layerText(R"({"level":1})", sampleText("snare", 44100, tone(4800, 9))));
    CHECK(bd::json::write(bd::toJson(o, true)) != h);
    CHECK(bd::json::write(bd::toJson(load(write(s)), true)) == h);
    // no sample: null in both modes, the hash form is the text without any sample key
    const bd::SoundSpec none = bd::factory808();
    CHECK(bd::json::write(bd::toJson(none, true)) == write(none));
    CHECK(bd::json::write(bd::toJson(none, true)).find(R"("sample":null)") != std::string::npos);
}

TEST_CASE("spec_layer_copies_share_the_sample", "[spec_layer]") {
    const bd::SoundSpec a = load(layerText("{}", sampleText("shared", 48000, tone(2400))));
    REQUIRE(a.layer.hit.sample != nullptr);
    const bd::SoundSpec b = a;       // copy construction
    bd::SoundSpec c = bd::factory808();
    c = a;                           // copy assignment
    CHECK(b.layer.hit.sample.get() == a.layer.hit.sample.get());
    CHECK(c.layer.hit.sample.get() == a.layer.hit.sample.get());
    CHECK(a.layer.hit.sample.use_count() >= 3);
    bd::SoundSpec d = a;
    d.layer.hit.level = 1;           // changing another field does not touch the pointer
    CHECK(d.layer.hit.sample.get() == a.layer.hit.sample.get());
    d.layer.hit.sample.reset();      // dropping it in a copy does not touch the original
    CHECK(a.layer.hit.sample != nullptr);

    // the pcm vector is the same object, not a copy
    CHECK(&b.layer.hit.sample->pcm == &a.layer.hit.sample->pcm);
}
