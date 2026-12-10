// W2-A: the captured click (user sample as the click layer), kick.js:186-187, :395-410, :643-652.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/dsp/biquad.h"
#include "core/json.h"
#include "core/jsmath.h"
#include "core/kick_params.h"
#include "core/kick_render.h"
#include "core/sample.h"

namespace {

bd::json::Value J(const std::string& text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    INFO(err);
    REQUIRE(err.empty());
    return v;
}

// pcm[i] = 0.6 sin(0.9 i) + 0.2 cos(2.1 i), the same sample as the node script of the literals below.
std::vector<float> testPcm(std::size_t n) {
    std::vector<float> f(n);
    for (std::size_t i = 0; i < n; ++i)
        f[i] = static_cast<float>(0.6 * std::sin(0.9 * static_cast<double>(i)) + 0.2 * std::cos(2.1 * static_cast<double>(i)));
    return f;
}

// Click section JSON with a captured sample at 48 kHz.
std::string clickJson(const std::string& b64, const std::string& source, double level, double offset, double hp, int sr = 48000) {
    return "{\"source\":\"" + source + "\",\"level\":" + std::to_string(level) + ",\"offset\":" + std::to_string(offset) +
           ",\"hp\":" + std::to_string(hp) + ",\"captured\":{\"sr\":" + std::to_string(sr) + ",\"b64\":\"" + b64 + "\"}}";
}

bd::KickParams make(const std::string& click, double length, double outGain) {
    return bd::normalize(J("{\"length\":" + std::to_string(length) + ",\"click\":" + click +
                           ",\"out\":{\"gain\":" + std::to_string(outGain) + ",\"limit\":false}}"));
}

// Only the click is audible: body, sub, noise and rumble muted.
bd::RenderOpts clickOnly() {
    bd::RenderOpts o;
    o.mute.body = true;
    o.mute.sub = true;
    o.mute.noise = true;
    o.mute.rumble = true;
    return o;
}

const std::string kB64 = "zcxMPhnxvD6a9vg+N63pPhAevb4Cfy6/GA2Hvi/lxb0rpMQ+JRxIP9gHDT6VMbq+1izHvvvMEb81DIe9/nouPw==";

}  // namespace

TEST_CASE("kick_captured_normalize_keeps_sample", "[kick_captured]") {
    const std::vector<float> pcm = testPcm(16);
    const std::string b64 = bd::f32ToB64(pcm);
    CHECK(b64 == kB64);  // node Float32 bytes, the same text

    const bd::KickParams p = bd::normalize(J("{\"click\":" + clickJson(b64, "captured", 0.7, 3, 20) + "}"));
    REQUIRE(p.click.source == bd::ClickSource::Captured);
    REQUIRE(p.click.captured != nullptr);
    CHECK(p.click.captured->pcm == pcm);
    CHECK(p.click.captured->srcSr == 48000);
    CHECK(p.click.captured->b64 == b64);

    // another source rate is resampled to 48 kHz (frames x 2), b64 and srcSr stay as given
    const bd::KickParams q = bd::normalize(J("{\"click\":" + clickJson(b64, "captured", 0.7, 3, 20, 24000) + "}"));
    REQUIRE(q.click.captured != nullptr);
    CHECK(q.click.captured->pcm.size() == 32);
    CHECK(q.click.captured->srcSr == 24000);
    CHECK(q.click.captured->b64 == b64);

    // a missing sr counts as 48 kHz (kick.js:402)
    const bd::KickParams r = bd::normalize(J("{\"click\":{\"source\":\"captured\",\"captured\":{\"b64\":\"" + b64 + "\"}}}"));
    REQUIRE(r.click.captured != nullptr);
    CHECK(r.click.captured->pcm == pcm);

    // data are kept only for the captured source
    const bd::KickParams s = bd::normalize(J("{\"click\":" + clickJson(b64, "synth", 0.7, 3, 20) + "}"));
    CHECK(s.click.source == bd::ClickSource::Synth);
    CHECK(s.click.captured == nullptr);
    const bd::KickParams n = bd::normalize(J("{\"click\":" + clickJson(b64, "none", 0.7, 3, 20) + "}"));
    CHECK(n.click.source == bd::ClickSource::None);
    CHECK(n.click.captured == nullptr);
}

TEST_CASE("kick_captured_normalize_falls_back_to_synth", "[kick_captured]") {
    const auto src = [](const std::string& text) { return bd::normalize(J(text)).click.source; };
    // kick.js:187: captured without b64 is synth
    CHECK(src(R"({"click":{"source":"captured"}})") == bd::ClickSource::Synth);
    CHECK(src(R"({"click":{"source":"captured","captured":null}})") == bd::ClickSource::Synth);
    CHECK(src(R"({"click":{"source":"captured","captured":{"sr":48000}}})") == bd::ClickSource::Synth);
    CHECK(src(R"({"click":{"source":"captured","captured":{"b64":""}}})") == bd::ClickSource::Synth);
    CHECK(src(R"({"click":{"source":"captured","captured":{"b64":5}}})") == bd::ClickSource::Synth);
    // data that make no sample (under 4 bytes, sr out of range)
    CHECK(src(R"({"click":{"source":"captured","captured":{"b64":"AAAA"}}})") == bd::ClickSource::Synth);
    CHECK(src("{\"click\":" + clickJson(kB64, "captured", 0.4, 0, 20, 100) + "}") == bd::ClickSource::Synth);
    CHECK(src("{\"click\":" + clickJson(kB64, "captured", 0.4, 0, 20, 900000) + "}") == bd::ClickSource::Synth);
    for (const char* t : {R"({"click":{"source":"captured"}})", R"({"click":{"source":"captured","captured":{"b64":"AAAA"}}})"})
        CHECK(bd::normalize(J(t)).click.captured == nullptr);
}

TEST_CASE("kick_captured_tojson_roundtrip", "[kick_captured]") {
    const bd::KickParams p = bd::normalize(J("{\"click\":" + clickJson(kB64, "captured", 0.7, 3, 200, 24000) + "}"));
    const bd::json::Value j = bd::toJson(p);
    const bd::json::Value& cap = j.obj("click").obj("captured");
    REQUIRE(cap.isObject());
    CHECK(cap.num("sr", 0) == 24000);
    CHECK(cap.str("b64", "") == kB64);
    CHECK(std::string(j.obj("click").str("source", "")) == "captured");

    const bd::KickParams q = bd::normalize(j);
    REQUIRE(q.click.captured != nullptr);
    CHECK(q.click.captured->pcm == p.click.captured->pcm);
    CHECK(bd::toJson(q).obj("click").obj("captured").str("b64", "") == kB64);

    // without a sample captured stays null (old output)
    CHECK(bd::toJson(bd::defaults()).obj("click").obj("captured").isNull());
}

TEST_CASE("kick_captured_render_level_offset_outgain", "[kick_captured]") {
    const std::vector<float> pcm = testPcm(16);
    const double level = 0.7, og = std::pow(10.0, -3.0 / 20.0);
    const bd::KickParams p = make(clickJson(kB64, "captured", level, 3, 20), 500, -3);
    REQUIRE(p.click.captured != nullptr);

    // only the click: exactly pcm * level * outGain at round(3 ms * 48) = 144
    const bd::KickRender only = bd::render(p, clickOnly());
    REQUIRE(only.samples.size() == 24000);
    for (std::size_t i = 0; i < only.samples.size(); ++i) {
        const bool in = i >= 144 && i < 144 + pcm.size();
        const float want = in ? static_cast<float>(static_cast<double>(pcm[i - 144]) * level * og) : 0.0f;
        INFO("i = " << i);
        REQUIRE(only.samples[i] == want);
    }
    CHECK(only.clickEnd == 144 + 16);

    // with the whole kick: (with sample) - (same kick, click none) is the same values, up to float rounding
    bd::KickParams none = p;
    none.click.source = bd::ClickSource::None;
    none.click.captured.reset();
    const bd::KickRender a = bd::render(p), b = bd::render(none);
    REQUIRE(a.samples.size() == b.samples.size());
    for (std::size_t i = 0; i < a.samples.size(); ++i) {
        const bool in = i >= 144 && i < 144 + pcm.size();
        const double want = in ? static_cast<double>(pcm[i - 144]) * level * og : 0.0;
        INFO("i = " << i);
        REQUIRE(static_cast<double>(a.samples[i]) - static_cast<double>(b.samples[i]) == Catch::Approx(want).margin(1e-6));
    }
    CHECK(b.clickEnd == 0);
}

TEST_CASE("kick_captured_render_hp", "[kick_captured]") {
    const std::vector<float> pcm = testPcm(16);
    const double level = 0.7;
    const bd::KickParams p = make(clickJson(kB64, "captured", level, 3, 200), 500, 0);
    const bd::KickParams p20 = make(clickJson(kB64, "captured", level, 3, 25), 500, 0);  // hp > 25 is the switch

    // expected: biquad hp 0.707 over a double copy of the whole sample, then times level
    std::vector<double> d(pcm.begin(), pcm.end());
    bd::dsp::bqRun(bd::dsp::biquad(bd::dsp::BiquadType::hp, 200, 48000, 0.707), d.data(), d.size());
    const bd::KickRender a = bd::render(p, clickOnly()), b = bd::render(p20, clickOnly());
    double maxDiff = 0;
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        REQUIRE(a.samples[144 + i] == static_cast<float>(d[i] * level));
        REQUIRE(b.samples[144 + i] == static_cast<float>(static_cast<double>(pcm[i]) * level));  // hp 25 = no filter
        maxDiff = std::max(maxDiff, std::abs(static_cast<double>(a.samples[144 + i]) - static_cast<double>(b.samples[144 + i])));
    }
    CHECK(maxDiff > 1e-3);
}

TEST_CASE("kick_captured_render_cut_at_kick_end", "[kick_captured]") {
    // 30 ms kick = 1440 samples, sample 5000 frames of 0.5, offset 20 ms = 960: only 480 frames fit
    const std::vector<float> pcm(5000, 0.5f);
    const std::string b64 = bd::f32ToB64(pcm);
    const bd::KickParams p = make(clickJson(b64, "captured", 1, 20, 20), 30, 0);
    REQUIRE(p.click.captured != nullptr);
    const bd::KickRender r = bd::render(p, clickOnly());
    REQUIRE(r.samples.size() == 1440);
    CHECK(r.clickEnd == 1440);
    for (std::size_t i = 0; i < 960; ++i) REQUIRE(r.samples[i] == 0.0f);
    // the end fade (fl = min(240, floor(144)) = 144 samples) is applied after the click
    for (std::size_t i = 960; i < 1440 - 144; ++i) REQUIRE(r.samples[i] == 0.5f);
    CHECK(std::abs(r.samples[1439]) < 1e-6f);
    CHECK(r.samples[1439 - 143] > 0.0f);

    // offset 0: all 1440 frames of the kick are used
    const bd::KickRender r0 = bd::render(make(clickJson(b64, "captured", 1, 0, 20), 30, 0), clickOnly());
    for (std::size_t i = 0; i < 1440 - 144; ++i) REQUIRE(r0.samples[i] == 0.5f);
    CHECK(r0.clickEnd == 1440);
}

TEST_CASE("kick_captured_render_muted_and_level_zero_give_no_sample", "[kick_captured]") {
    const bd::KickParams p = make(clickJson(kB64, "captured", 0.7, 3, 20), 500, 0);
    bd::KickParams none = p;
    none.click.source = bd::ClickSource::None;
    none.click.captured.reset();
    const bd::KickRender ref = bd::render(none);

    bd::RenderOpts muted;
    muted.mute.click = true;
    const bd::KickRender m = bd::render(p, muted);
    CHECK(m.samples == ref.samples);
    CHECK(m.clickEnd == 0);

    const bd::KickRender z = bd::render(make(clickJson(kB64, "captured", 0, 3, 20), 500, 0));
    CHECK(z.samples == ref.samples);
    CHECK(z.clickEnd == 0);

    // the sample is audible when only the others are muted off: click only is not silent
    const bd::KickRender c = bd::render(p, clickOnly());
    CHECK(std::any_of(c.samples.begin(), c.samples.end(), [](float v) { return v != 0.0f; }));

    // a synth kick with the data kept elsewhere does not change: source synth never reads captured
    bd::KickParams synth = p;
    synth.click.source = bd::ClickSource::Synth;
    bd::KickParams synthNo = synth;
    synthNo.click.captured.reset();
    CHECK(bd::render(synth).samples == bd::render(synthNo).samples);
}

TEST_CASE("kick_captured_render_matches_node_kick_js", "[kick_captured]") {
    // Node ref/js/kick.js render: length 30, mute body, out gain -3, no limiter, level 0.7, offset 2 ms, 16 frames of testPcm;
    // samples 96..111, 9 significant digits (exact Float32).
    const float want20[16] = {0.0991124138f, 0.182875738f, 0.240970224f, 0.226174340f, -0.183045745f, -0.337787718f,
                              -0.130715281f, -0.0478854366f, 0.190328047f, 0.387370676f, 0.0682514012f, -0.180215865f,
                              -0.192780554f, -0.282239437f, -0.0326779820f, 0.337757349f};
    const float want200[16] = {0.0972942486f, 0.175918639f, 0.226368517f, 0.203278840f, -0.206296965f, -0.351035029f,
                               -0.135098174f, -0.0488836691f, 0.186762840f, 0.373301744f, 0.0461151376f, -0.199852556f,
                               -0.205169156f, -0.285638064f, -0.0301883221f, 0.334652036f};
    for (const double hp : {20.0, 200.0}) {
        const bd::KickParams p = make(clickJson(kB64, "captured", 0.7, 2, hp), 30, -3);
        const bd::KickRender r = bd::render(p, clickOnly());
        REQUIRE(r.samples.size() == 1440);
        CHECK(r.clickEnd == 112);
        const float* want = hp == 20.0 ? want20 : want200;
        for (std::size_t i = 0; i < 16; ++i) {
            INFO("hp " << hp << " i " << i);
            REQUIRE(static_cast<double>(r.samples[96 + i]) == Catch::Approx(static_cast<double>(want[i])).margin(1e-6));
        }
        for (std::size_t i = 0; i < 96; ++i) REQUIRE(r.samples[i] == 0.0f);
        for (std::size_t i = 112; i < 1440; ++i) REQUIRE(r.samples[i] == 0.0f);
    }
}
