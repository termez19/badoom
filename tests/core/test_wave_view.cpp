// WaveView (core/wave_view.h, PLAN 3.1, 3.8 and v3.1 C6): levels of played, heat and bite, the sink of the cached render, the
// loudness under the playhead and the bitten edge, played and withRelease, the MIX stems.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/voice/played_render.h"
#include "core/wave_view.h"

namespace {

bd::SoundSpec specFrom(const std::string& text) {
    std::string err;
    bd::json::Value v = bd::json::parse(text, err);
    REQUIRE(err.empty());
    return bd::fromJson(v);
}

// A factory preset of the page (synth-fine.html:2175-2200) as SoundSpec JSON. The page root filter / wide / clip go to master.
struct Preset {
    const char* name;
    std::vector<std::vector<double>> pitch, amp;   // {t, f, c} and {t, g, c}
    bool sub;
    double subDb;
    const char* wave;
    double dirtAmount;
    const char* character;
    const char* fine;       // json of dirt.fine or ""
    const char* master;     // json of the master block or ""
};

std::string presetJson(const Preset& p) {
    std::ostringstream o;
    auto dots = [&](const std::vector<std::vector<double>>& d, const char* key) {
        o << "[";
        for (std::size_t i = 0; i < d.size(); i++) {
            if (i) o << ",";
            o << "{\"t\":" << d[i][0] << ",\"" << key << "\":" << d[i][1] << ",\"c\":" << d[i][2] << "}";
        }
        o << "]";
    };
    o << "{\"version\":2,\"pitch\":";
    dots(p.pitch, "f");
    o << ",\"amp\":";
    dots(p.amp, "g");
    o << ",\"length\":" << p.amp.back()[0] << ",\"wave\":\"" << p.wave << "\"";
    o << ",\"sub\":{\"on\":" << (p.sub ? "true" : "false") << ",\"db\":" << p.subDb << ",\"octave\":0}";
    o << ",\"dirt\":{\"amount\":" << p.dirtAmount << ",\"character\":\"" << p.character << "\"";
    if (p.fine[0]) o << ",\"fine\":" << p.fine;
    o << "}";
    if (p.master[0]) o << ",\"master\":" << p.master;
    o << "}";
    return o.str();
}

const std::vector<Preset>& factory() {
    static const std::vector<Preset> list = {
        {"Start 808", {{0, 110, -0.55}, {60, 60, -0.35}, {200, 55, 0}}, {{0, 1, 0}, {200, 0.9, -0.2}, {820, 0.32, -0.3}, {1200, 0, 0}},
         true, -6, "sine", 0, "torn", "", ""},
        {"Knock", {{0, 240, -0.6}, {35, 62, -0.3}, {120, 49, 0}}, {{0, 1, 0}, {60, 0.85, -0.2}, {170, 0.25, -0.3}, {260, 0, 0}},
         false, -6, "sine", 0.18, "ember", "",
         "{\"out\":{\"push\":0.17,\"mode\":\"clip\",\"knee\":0.5,\"release\":60,\"ceiling\":-0.3}}"},
        {"Longboat", {{0, 98, -0.5}, {70, 49, -0.3}, {2400, 43.65, 0.25}}, {{0, 1, 0}, {300, 0.92, -0.15}, {1700, 0.5, -0.25}, {2400, 0, 0}},
         true, -3, "sine", 0.15, "ember", "", ""},
        {"Blown Cone", {{0, 130, -0.55}, {55, 58, -0.35}, {220, 51.91, 0}}, {{0, 1, 0}, {240, 0.95, -0.1}, {900, 0.5, -0.3}, {1400, 0, 0}},
         true, -6, "sine", 0.62, "torn", "", ""},
        {"Concrete", {{0, 320, -0.7}, {28, 70, -0.4}, {140, 51, 0}}, {{0, 1, 0}, {90, 1, 0}, {300, 0.55, -0.35}, {430, 0, 0}},
         false, -6, "sine", 0.3, "fist", "",
         "{\"out\":{\"push\":0.55,\"mode\":\"clip\",\"knee\":0.08,\"release\":60,\"ceiling\":-0.3}}"},
        {"Wide Rust", {{0, 180, -0.5}, {45, 60, -0.3}, {160, 46.25, 0}}, {{0, 1, 0}, {120, 0.9, -0.2}, {420, 0.4, -0.3}, {640, 0, 0}},
         true, -9, "sine", 0.6, "damn", "{\"tone\":0.8}",
         "{\"wide\":{\"amount\":1,\"xover\":300},\"out\":{\"push\":0.2,\"mode\":\"both\",\"knee\":0.35,\"release\":60,\"ceiling\":-0.3}}"},
        {"One Shot", {{0, 200, -0.6}, {40, 65, -0.3}, {150, 55, 0}}, {{0, 1, 0}, {80, 0.8, -0.25}, {320, 0.3, -0.3}, {520, 0, 0}},
         true, -12, "triangle", 0.22, "damn", "",
         "{\"filter\":{\"amount\":-0.3,\"slope\":12,\"res\":0.15,\"keepSub\":false}}"},
    };
    return list;
}

// What the cache does for the root note: buildPreMaster (clean branch: the loop stays as indices) + finishTake.
struct Rendered {
    std::unique_ptr<bd::NoteTake> take;
    bd::PreMaster pm;
};

Rendered renderRoot(const bd::SoundSpec& spec) {
    Rendered r;
    r.pm = bd::buildPreMaster(spec, 0);
    if (spec.dirt.amount <= 0) {
        r.pm.loopIsH = true;
        std::vector<float>().swap(r.pm.loopMain);
    }
    r.take = bd::finishTake(r.pm, spec.master);
    return r;
}

const char* kShort =
    "{\"version\":2,\"pitch\":[{\"t\":0,\"f\":160,\"c\":-0.5},{\"t\":40,\"f\":55,\"c\":0}],"
    "\"amp\":[{\"t\":0,\"g\":1,\"c\":0},{\"t\":120,\"g\":0.5,\"c\":-0.2},{\"t\":260,\"g\":0,\"c\":0}],\"length\":260,"
    "\"sub\":{\"on\":true,\"db\":-6,\"octave\":0},\"dirt\":{\"amount\":0,\"character\":\"torn\"}}";

}  // namespace

TEST_CASE("wave_view_levels_equal_brute_force", "[wave_view]") {
    // wide 1 makes the take stereo, so the levels run over L and R together. PLAN v3.1 C6: the levels, topMs, botMs and the
    // peak are those of played (one press of the root key), no longer of o (raw stays o).
    std::string text = kShort;
    text.pop_back();
    text += ",\"master\":{\"wide\":{\"amount\":1,\"xover\":300}}}";
    const bd::SoundSpec spec = specFrom(text);
    const Rendered r = renderRoot(spec);
    REQUIRE_FALSE(r.take->oR.empty());
    const auto wv = bd::makeWaveView(*r.take, r.pm, spec);
    CHECK(wv->raw == r.take->o);
    CHECK(wv->lenMs == r.take->len);
    CHECK(wv->thMs == r.take->th);
    const std::vector<float>& L = wv->played;
    const std::vector<float>& R = wv->playedR;
    REQUIRE(R.size() == L.size());
    REQUIRE(L.size() > 48);
    const int steps[3] = {8, 64, 512};
    for (int k = 0; k < 3; k++) {
        const auto& lv = wv->levels[static_cast<std::size_t>(k)];
        REQUIRE(lv.step == steps[k]);
        const std::size_t st = static_cast<std::size_t>(steps[k]), nb = (L.size() + st - 1) / st;
        REQUIRE(lv.mn.size() == nb);
        REQUIRE(lv.mx.size() == nb);
        bool ok = true;
        for (std::size_t b = 0; b < nb; b++) {
            float lo = L[b * st], hi = L[b * st];
            for (std::size_t i = b * st; i < std::min(L.size(), (b + 1) * st); i++) {
                lo = std::min({lo, L[i], R[i]});
                hi = std::max({hi, L[i], R[i]});
            }
            if (lv.mn[b] != lo || lv.mx[b] != hi) ok = false;
        }
        CHECK(ok);
    }
    const std::size_t ms = (L.size() + 47) / 48;
    REQUIRE(wv->topMs.size() == ms);
    REQUIRE(wv->botMs.size() == ms);
    bool ok = true;
    for (std::size_t m = 0; m < ms; m++) {
        float lo = L[m * 48], hi = L[m * 48];
        for (std::size_t i = m * 48; i < std::min(L.size(), (m + 1) * 48); i++) {
            lo = std::min({lo, L[i], R[i]});
            hi = std::max({hi, L[i], R[i]});
        }
        if (wv->botMs[m] != lo || wv->topMs[m] != hi) ok = false;
    }
    CHECK(ok);
    float pk = 0;
    for (std::size_t i = 0; i < L.size(); i++) pk = std::max({pk, std::fabs(L[i]), std::fabs(R[i])});
    CHECK(std::fabs(wv->peakDb - 20.f * std::log10(pk)) < 1e-4f);
}

TEST_CASE("wave_view_spectrum_and_input_peaks", "[wave_view]") {
    const bd::SoundSpec spec = specFrom(kShort);
    const Rendered r = renderRoot(spec);
    const auto wv = bd::makeWaveView(*r.take, r.pm, spec);
    float mx = -1e9f;
    for (float v : wv->specDb) mx = std::max(mx, v);
    CHECK(std::fabs(mx - (-6.f)) < 1e-3f);
    // a 55 Hz-ish kick: the loudest point is in the bass, not in the highs
    const auto top = std::max_element(wv->specDb.begin(), wv->specDb.end()) - wv->specDb.begin();
    CHECK(top < 80);   // point 80 is 632 Hz
    CHECK(wv->inPeakDb.size() <= 24);
    CHECK_FALSE(wv->inPeakDb.empty());
    CHECK(std::is_sorted(wv->inPeakDb.begin(), wv->inPeakDb.end(), std::greater<float>()));
    CHECK(wv->heatMs.empty());
    CHECK(wv->biteMs.empty());
}

TEST_CASE("wave_view_heat_and_bite", "[wave_view]") {
    const bd::SoundSpec clean = specFrom(kShort);
    const Rendered rc = renderRoot(clean);
    CHECK(rc.pm.heatMs.empty());
    CHECK(bd::makeWaveView(*rc.take, rc.pm, clean)->heatMs.empty());
    CHECK(bd::makeWaveView(*rc.take, rc.pm, clean)->biteMs.empty());

    std::string text = kShort;
    const std::size_t at = text.find("\"amount\":0");
    text.replace(at, 10, "\"amount\":0.6");
    const bd::SoundSpec dirty = specFrom(text);
    REQUIRE(dirty.dirt.amount == 0.6);
    const Rendered rd = renderRoot(dirty);
    REQUIRE_FALSE(rd.pm.heatMs.empty());
    CHECK(rd.pm.heatMs.size() == (rd.pm.oMain.size() + 47) / 48);
    const auto wv = bd::makeWaveView(*rd.take, rd.pm, dirty);
    const std::size_t ms = (rd.take->o.size() + 47) / 48;
    REQUIRE(wv->heatMs.size() == ms);
    REQUIRE(wv->biteMs.size() == ms);
    float hmax = 0, bmax = 0;
    bool inRange = true;
    for (std::size_t m = 0; m < ms; m++) {
        const float h = wv->heatMs[m], b = wv->biteMs[m];
        if (!(h >= 0 && h <= 1 && b >= 0 && b <= 1)) inRange = false;
        hmax = std::max(hmax, h);
        bmax = std::max(bmax, b);
        if (b + 1e-6f < 0.55f * h * h) inRange = false;   // bite is never below the heat part
    }
    CHECK(inRange);
    CHECK(hmax > 0.05f);
    CHECK(bmax > 0.05f);
    std::printf("wave_view heat: ms %zu max heat %.3f max bite %.3f\n", ms, hmax, bmax);
    // the heat is the PreMaster's: the first ms of the view equal it
    CHECK(std::equal(wv->heatMs.begin(), wv->heatMs.end(), rd.pm.heatMs.begin()));
}

TEST_CASE("wave_view_bite_sees_flat_tops", "[wave_view]") {
    // Concrete: fist dirt and a hard clip, the tops of the wave go flat, so the flat share (0.7 x flat) beats the heat part (0.55 x h^2)
    const bd::SoundSpec spec = specFrom(presetJson(factory()[4]));
    const Rendered r = renderRoot(spec);
    const auto wv = bd::makeWaveView(*r.take, r.pm, spec);
    REQUIRE_FALSE(wv->biteMs.empty());
    float over = 0, mx = 0;
    for (std::size_t m = 0; m < wv->biteMs.size(); m++) {
        const float h = wv->heatMs[m];
        over = std::max(over, wv->biteMs[m] - 0.55f * h * h);
        mx = std::max(mx, wv->biteMs[m]);
    }
    std::printf("wave_view bite Concrete: max %.3f, largest excess over the heat part %.3f\n", mx, over);
    CHECK(over > 0.05f);
    CHECK(mx <= 1.f);
}

TEST_CASE("wave_view_sink_root_only_and_old_overload_identical", "[wave_view]") {
    const bd::SoundSpec spec = specFrom(kShort);
    int calls = 0;
    std::shared_ptr<const bd::WaveView> last;
    bd::RenderFn withSink = bd::makeCachedRenderFn(std::size_t(64) << 20, [&](std::shared_ptr<const bd::WaveView> v) {
        ++calls;
        last = std::move(v);
    });
    bd::RenderFn plain = bd::makeCachedRenderFn(std::size_t(64) << 20);
    auto t0 = withSink(spec, 0);   // a miss
    REQUIRE(t0);
    CHECK(calls == 1);
    REQUIRE(last);
    CHECK(last->raw == t0->o);
    auto t0b = withSink(spec, 0);   // a hit
    CHECK(calls == 2);
    auto t3 = withSink(spec, 3);
    auto tm5 = withSink(spec, -5);
    CHECK(calls == 2);   // other semis never call the sink
    auto p0 = plain(spec, 0);
    auto p3 = plain(spec, 3);
    auto ref0 = bd::buildNoteTake(spec, 0);
    auto ref3 = bd::buildNoteTake(spec, 3);
    CHECK(t0->o == p0->o);
    CHECK(t0->o == ref0->o);
    CHECK(t0b->o == ref0->o);
    CHECK(t0->h == ref0->h);
    CHECK(t3->o == p3->o);
    CHECK(t3->o == ref3->o);
    CHECK(t3->h == ref3->h);
    CHECK(t0->rel == ref0->rel);
    // an empty sink is the old behaviour
    bd::RenderFn none = bd::makeCachedRenderFn(std::size_t(64) << 20, bd::ViewSink());
    CHECK(none(spec, 0)->o == ref0->o);
}

// Was wave_view_knock_anchors: the knock analysis is gone (PLAN v3.1 section 1, "no knock analysis"); the shake now reads how
// loud the picture is under the playhead (loudMs) and the sparks the edge the dirt bites (biteUpMs).
TEST_CASE("wave_view_loud_ms_and_bite_edge", "[wave_view]") {
    const auto t0 = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < factory().size(); i++) {
        const bd::SoundSpec spec = specFrom(presetJson(factory()[i]));
        const Rendered r = renderRoot(spec);
        const auto wv = bd::makeWaveView(*r.take, r.pm, spec);
        INFO(factory()[i].name);
        REQUIRE(wv->loudMs.size() == wv->topMs.size());
        REQUIRE(!wv->loudMs.empty());
        // the same numbers from the samples: the largest |L|, |R| in the ms blocks m - 6 .. m + 6 over the peak of played
        const std::vector<float>& L = wv->played;
        const std::vector<float>& R = wv->playedR.empty() ? wv->played : wv->playedR;
        float peak = 0;
        for (std::size_t j = 0; j < L.size(); j++) peak = std::max({peak, std::fabs(L[j]), std::fabs(R[j])});
        REQUIRE(peak > 0.f);
        CHECK(20.f * std::log10(peak) == Catch::Approx(wv->peakDb).margin(1e-4));
        const std::size_t ms = wv->loudMs.size();
        float top = 0;
        std::size_t at = 0;
        for (std::size_t m = 0; m < ms; m++) {
            const std::size_t j0 = (m > 6 ? m - 6 : 0) * 48, j1 = std::min(L.size(), (m + 7) * 48);
            float a = 0;
            for (std::size_t j = j0; j < j1; j++) a = std::max({a, std::fabs(L[j]), std::fabs(R[j])});
            CHECK(wv->loudMs[m] == Catch::Approx(a / peak).margin(1e-6));
            CHECK(wv->loudMs[m] >= 0.f);
            CHECK(wv->loudMs[m] <= 1.f);
            if (wv->loudMs[m] > top) {
                top = wv->loudMs[m];
                at = m;
            }
        }
        CHECK(top == 1.f);   // the loudest ms is the peak itself
        std::printf("loudMs %-10s %zu ms, loudest at %zu ms, at the end %.3f\n", factory()[i].name, ms, at, static_cast<double>(wv->loudMs.back()));
        // a new release plays the picture again: loudMs follows it
        const auto moved = bd::withRelease(*wv, wv->playedOpts.relMs * 2 + 50, wv->playedOpts.relC);
        CHECK(moved->loudMs.size() == moved->topMs.size());
        CHECK(moved->loudMs.size() > ms);
        // the edge the dirt bites: one share per ms of raw with the bite, none without dirt
        if (spec.dirt.amount > 0) {
            REQUIRE(wv->biteUpMs.size() == wv->biteMs.size());
            for (const float u : wv->biteUpMs) {
                CHECK(u >= 0.f);
                CHECK(u <= 1.f);
            }
        } else {
            CHECK(wv->biteUpMs.empty());
        }
    }
    std::printf("loudMs: 7 presets rendered in %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
}

TEST_CASE("wave_view_cost_3000ms", "[wave_view]") {
    // a 3000 ms take with dirt (the dirt branch also builds heat and bite)
    const std::string text =
        "{\"version\":2,\"pitch\":[{\"t\":0,\"f\":98,\"c\":-0.5},{\"t\":70,\"f\":49,\"c\":-0.3},{\"t\":2900,\"f\":43.65,\"c\":0.25}],"
        "\"amp\":[{\"t\":0,\"g\":1,\"c\":0},{\"t\":300,\"g\":0.92,\"c\":-0.15},{\"t\":1700,\"g\":0.5,\"c\":-0.25},{\"t\":3000,\"g\":0,\"c\":0}],"
        "\"length\":3000,\"sub\":{\"on\":true,\"db\":-3,\"octave\":0},\"dirt\":{\"amount\":0.6,\"character\":\"torn\"},"
        "\"master\":{\"wide\":{\"amount\":1,\"xover\":300}}}";
    const bd::SoundSpec spec = specFrom(text);
    const Rendered r = renderRoot(spec);
    REQUIRE(r.take->o.size() >= 140000);
    double best = 1e9;
    for (int k = 0; k < 3; k++) {
        const auto a = std::chrono::steady_clock::now();
        const auto wv = bd::makeWaveView(*r.take, r.pm, spec);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
        best = std::min(best, ms);
        REQUIRE(wv->raw.size() == r.take->o.size());
    }
    std::printf("makeWaveView 3000 ms take (dirt, stereo): best of 3 = %.2f ms\n", best);
#ifdef NDEBUG
    CHECK(best <= 5.0);
#endif
}

namespace {

// The plugin path with every MIX lane on at its own level: body 0 dB, tick -3, sample -4, noise -6, sub -6 (PLAN v3.1 C1).
bd::SoundSpec layered(double dirt) {
    bd::SoundSpec s = bd::factory808();
    s.mix.present = true;
    s.mix.body = {0, true};
    s.mix.hit = {-3, true};
    s.mix.sample.db = -4;
    s.mix.sample.on = true;
    s.mix.noise = {-6, true};
    s.mix.sub = {-6, true};
    auto ls = std::make_shared<bd::LayerSample>();
    ls->name = "t";
    for (int i = 0; i < 2400; i++) ls->pcm.push_back(static_cast<float>(0.5 * std::sin(6.283185307179586 * 9.0 * i / 2400.0)));
    ls->b64 = bd::f32ToB64(ls->pcm);
    ls->hash = bd::hashPcm(ls->pcm);
    s.layer.hit.sample = ls;
    s.dirt.amount = dirt;
    return s;
}

// The lane gains the render used (KickParams of buildKick(spec, 0)), order of WaveView::Lane.
std::array<double, 5> laneLevels(const bd::SoundSpec& spec) {
    const bd::KickParams K = bd::buildKick(spec, 0);
    return {K.body.level, K.click.level, K.sample.level, K.noise.level, K.sub.level};
}

double maxDiffOfSum(const std::array<std::vector<float>, 5>& sig, const std::array<double, 5>& g, const std::vector<float>& main,
                    const std::vector<float>& sub) {
    double worst = 0;
    for (std::size_t i = 0; i < main.size(); i++) {
        double sum = 0;
        for (std::size_t k = 0; k < 5; k++) sum += g[k] * sig[k][i];
        const double want = static_cast<double>(main[i]) + (i < sub.size() ? static_cast<double>(sub[i]) : 0.0);
        worst = std::max(worst, std::fabs(sum - want));
    }
    return worst;
}

}  // namespace

TEST_CASE("wave_view_played_is_one_press_of_the_root", "[wave_view]") {
    const bd::SoundSpec spec = bd::factory808();
    const Rendered r = renderRoot(spec);
    const auto wv = bd::makeWaveView(*r.take, r.pm, spec);
    const bd::PlayedOpts o = bd::playedOptsOf(spec, r.take->th);
    CHECK(wv->playedOpts == o);
    const bd::Played p = bd::renderPlayed(*r.take, o);
    CHECK(wv->played == p.L);
    CHECK(wv->playedR == p.R);
    CHECK(wv->playedR.empty());   // the 808 is mono
    CHECK(wv->playedEndMs == p.endMs());
    REQUIRE(wv->take);
    CHECK(wv->take.get() != r.take.get());
    CHECK(wv->take->o == r.take->o);
    CHECK(wv->take->h == r.take->h);
    REQUIRE_FALSE(wv->played.empty());
    CHECK(wv->played.back() == 0.0f);
    // the cache hit calls it again: played and the take copy come back from the memo, the view is a new object
    const auto again = bd::makeWaveView(*r.take, r.pm, spec);
    CHECK(again.get() != wv.get());
    CHECK(again->take.get() == wv->take.get());
    CHECK(again->played == wv->played);
    CHECK(again->topMs == wv->topMs);
}

TEST_CASE("wave_view_with_release_plays_the_release_points", "[wave_view]") {
    // one extra point on the release changes the shape of the played picture, not where it ends
    bd::SoundSpec spec = bd::factory808();
    spec.release.mode = bd::SoundSpec::Release::Mode::time;
    const Rendered r = renderRoot(spec);
    const auto wv = bd::makeWaveView(*r.take, r.pm, spec);
    REQUIRE(wv->take);
    const double ms = wv->playedOpts.relMs, c = wv->playedOpts.relC;
    CHECK(wv->playedOpts.platMs == 0.0);   // no held stretch (owner v11c)
    const auto plain = bd::withRelease(*wv, ms, c);
    const std::vector<bd::RelPt> pts = {{0.4, 0.8, 0.2}};
    const auto withPt = bd::withRelease(*wv, ms, c, pts);
    CHECK(withPt->playedOpts.relPts == pts);
    CHECK(plain->playedOpts.relPts.empty());
    CHECK(withPt->played != plain->played);
    CHECK(std::fabs(withPt->playedEndMs - plain->playedEndMs) < 2.0);
    // the same as playing the take with those options
    bd::PlayedOpts o = wv->playedOpts;
    o.relPts = pts;
    CHECK(withPt->played == bd::renderPlayed(*r.take, o).L);
    // the 3-argument call is the plain release
    CHECK(plain->played == bd::withRelease(*wv, ms, c, {})->played);
}

TEST_CASE("wave_view_with_release_moves_the_end_only", "[wave_view]") {
    // the sustain on the dot (820 ms, 0.32): the key goes up at 820 ms (no held stretch), so played is about 950 ms with its release
    bd::SoundSpec spec = bd::factory808();
    spec.ampHold = 2;
    spec.release.mode = bd::SoundSpec::Release::Mode::time;
    const Rendered r = renderRoot(spec);
    const auto wv = bd::makeWaveView(*r.take, r.pm, spec);
    REQUIRE(wv->take);
    const auto a = bd::withRelease(*wv, 5.0, -0.3);
    const auto b = bd::withRelease(*wv, 100.0, -0.3);
    CHECK(a->playedOpts.relMs == 5.0);
    CHECK(b->playedOpts.relMs == 100.0);
    CHECK(a->playedEndMs < b->playedEndMs);
    CHECK(std::fabs((b->playedEndMs - a->playedEndMs) - 95.0) < 2.0);
    // the same as playing it with those options, levels of the new played; the rest of the view unchanged
    bd::PlayedOpts o = wv->playedOpts;
    o.relMs = 100.0;
    CHECK(b->played == bd::renderPlayed(*r.take, o).L);
    CHECK(b->topMs.size() == (b->played.size() + 47) / 48);
    CHECK(b->raw == wv->raw);
    CHECK(b->take.get() == wv->take.get());
    CHECK(b->stems[bd::WaveView::body].topMs == wv->stems[bd::WaveView::body].topMs);
    double best = 1e9;
    for (int k = 0; k < 5; k++) {
        const auto t0 = std::chrono::steady_clock::now();
        const auto c = bd::withRelease(*wv, 40.0 + k, 0.2);
        best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        REQUIRE(c->played.back() == 0.0f);
    }
    std::printf("withRelease, played %.0f ms (take %.0f ms): best of 5 = %.2f ms\n", wv->playedEndMs, r.take->len, best);
#ifdef NDEBUG
    CHECK(best <= 5.0);
#endif
}

TEST_CASE("wave_view_stems_sum_to_the_clean_sound", "[wave_view]") {
    // no dirt: the clean sum is the PreMaster's own main + sub
    const bd::SoundSpec spec = layered(0);
    const Rendered r = renderRoot(spec);
    const auto g = laneLevels(spec);
    for (double x : g) REQUIRE(x > 0);
    const auto sig = bd::stemSignals(r.pm, spec);
    for (const auto& x : sig) REQUIRE(x.size() == r.pm.oMain.size());
    const double d0 = maxDiffOfSum(sig, g, r.pm.oMain, r.pm.oSub);
    // the layers are rendered alone, so the body is what is left: check that each layer really sounds
    for (std::size_t k = 0; k < 5; k++) {
        float pk = 0;
        for (float v : sig[k]) pk = std::max(pk, std::fabs(v));
        std::printf("stem %zu: peak %.3f at gain 1 (lane gain %.3f)\n", k, pk, g[k]);
        CHECK(pk > 0.01f);
    }
    // with dirt: the stems are before it, the sum is the clean render of the same spec
    bd::SoundSpec dirty = spec;
    dirty.dirt.amount = 0.6;
    const Rendered rd = renderRoot(dirty);
    const auto sigD = bd::stemSignals(rd.pm, dirty);
    const double d1 = maxDiffOfSum(sigD, g, r.pm.oMain, r.pm.oSub);
    std::printf("stems: sum vs clean main + sub, max |diff| %.3g (no dirt), %.3g (dirt)\n", d0, d1);
    CHECK(d0 < 1e-4);
    CHECK(d1 < 1e-4);
    // the view: per ms max / min of each signal
    const auto wv = bd::makeWaveView(*r.take, r.pm, spec);
    const std::size_t ms = (r.pm.oMain.size() + 47) / 48;
    for (std::size_t k = 0; k < 5; k++) {
        const auto& st = wv->stems[k];
        REQUIRE(st.topMs.size() == ms);
        REQUIRE(st.botMs.size() == ms);
        bool ok = true;
        for (std::size_t m = 0; m < ms; m++) {
            float lo = sig[k][m * 48], hi = lo;
            for (std::size_t i = m * 48; i < std::min(sig[k].size(), (m + 1) * 48); i++) {
                lo = std::min(lo, sig[k][i]);
                hi = std::max(hi, sig[k][i]);
            }
            if (st.topMs[m] != hi || st.botMs[m] != lo) ok = false;
        }
        CHECK(ok);
    }
}

TEST_CASE("wave_view_stems_of_a_lane_that_is_off_are_zero", "[wave_view]") {
    const auto zero = [](const std::vector<float>& x) {
        return std::all_of(x.begin(), x.end(), [](float v) { return v == 0.0f; });
    };
    for (std::size_t lane = 0; lane < 5; lane++) {
        bd::SoundSpec spec = layered(0);
        bd::SoundSpec::Mix::Lane* l[5] = {&spec.mix.body, &spec.mix.hit, &spec.mix.sample, &spec.mix.noise, &spec.mix.sub};
        l[lane]->on = false;
        const Rendered r = renderRoot(spec);
        const auto sig = bd::stemSignals(r.pm, spec);
        CHECK(zero(sig[lane]));
        for (std::size_t k = 0; k < 5; k++)
            if (k != lane) CHECK_FALSE(zero(sig[k]));
        // -60 dB is off too
        bd::SoundSpec quiet = layered(0);
        bd::SoundSpec::Mix::Lane* q[5] = {&quiet.mix.body, &quiet.mix.hit, &quiet.mix.sample, &quiet.mix.noise, &quiet.mix.sub};
        q[lane]->db = -60;
        const Rendered rq = renderRoot(quiet);
        const auto wv = bd::makeWaveView(*rq.take, rq.pm, quiet);
        CHECK(zero(wv->stems[lane].topMs));
        CHECK(zero(wv->stems[lane].botMs));
    }
    // the factory 808 has no layers: only the body and the sub sound
    const bd::SoundSpec f = bd::factory808();
    const Rendered rf = renderRoot(f);
    const auto sf = bd::stemSignals(rf.pm, f);
    CHECK_FALSE(zero(sf[bd::WaveView::body]));
    CHECK(zero(sf[bd::WaveView::tick]));
    CHECK(zero(sf[bd::WaveView::sample]));
    CHECK(zero(sf[bd::WaveView::noise]));
}

TEST_CASE("wave_view_cost_of_played_and_stems", "[wave_view]") {
    // PLAN C6: played and the stems may add at most 15 ms to the root render (one makeWaveView on a miss); a hit adds nothing
    auto timeIt = [](auto&& fn) {
        double best = 1e9;
        for (int k = 0; k < 3; k++) {
            const auto t0 = std::chrono::steady_clock::now();
            fn();
            best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }
        return best;
    };
    for (double dirt : {0.0, 0.6}) {
        bd::SoundSpec spec = layered(dirt);
        spec.amp.back().t = 1200;
        const Rendered r = renderRoot(spec);
        const bd::PlayedOpts o = bd::playedOptsOf(spec, r.take->th);
        const double tPlayed = timeIt([&] { (void)bd::renderPlayed(*r.take, o); });
        const double tCopy = timeIt([&] { (void)bd::copyTake(*r.take); });
        const double tStems = timeIt([&] { (void)bd::stemSignals(r.pm, spec); });
        // a fresh spec key and take each round (outDb is not in the take, master.out.push is): a miss of the memo
        double tMiss = 1e9, tHit = 1e9;
        for (int k = 0; k < 3; k++) {
            bd::SoundSpec s2 = spec;
            s2.length = 1200 - 7 * (k + 1) - (dirt > 0 ? 3 : 0);
            const Rendered r2 = renderRoot(s2);
            auto t0 = std::chrono::steady_clock::now();
            const auto a = bd::makeWaveView(*r2.take, r2.pm, s2);
            tMiss = std::min(tMiss, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            t0 = std::chrono::steady_clock::now();
            const auto b = bd::makeWaveView(*r2.take, r2.pm, s2);
            tHit = std::min(tHit, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            REQUIRE(a->played == b->played);
        }
        std::printf("dirt %.1f, take %.0f ms, played %.0f ms: renderPlayed %.2f ms, copyTake %.2f ms, stemSignals %.2f ms, "
                    "makeWaveView miss %.2f ms, hit %.2f ms\n",
                    dirt, r.take->len, bd::renderPlayed(*r.take, o).endMs(), tPlayed, tCopy, tStems, tMiss, tHit);
#ifdef NDEBUG
        CHECK(tPlayed + tCopy + tStems <= 15.0);
#endif
    }
    // the longest sound (3000 ms, dirt, stereo; the take of wave_view_cost_3000ms): a miss, for the report only
    const std::string text =
        "{\"version\":2,\"pitch\":[{\"t\":0,\"f\":98,\"c\":-0.5},{\"t\":70,\"f\":49,\"c\":-0.3},{\"t\":2900,\"f\":43.65,\"c\":0.25}],"
        "\"amp\":[{\"t\":0,\"g\":1,\"c\":0},{\"t\":300,\"g\":0.92,\"c\":-0.15},{\"t\":1700,\"g\":0.5,\"c\":-0.25},{\"t\":3000,\"g\":0,\"c\":0}],"
        "\"length\":3000,\"sub\":{\"on\":true,\"db\":-3,\"octave\":0},\"dirt\":{\"amount\":0.6,\"character\":\"torn\"},"
        "\"master\":{\"wide\":{\"amount\":1,\"xover\":300}}}";
    double tMiss = 1e9, tPlayed = 1e9, tStems = 1e9, endMs = 0;
    for (int k = 0; k < 3; k++) {
        bd::SoundSpec s3 = specFrom(text);
        s3.master.out.push = 0.01 * (k + 1);   // a new take each round (the memo keys on the take), the same PreMaster
        s3.length = 3000 - k;                  // and a new PreMaster key
        const Rendered r3 = renderRoot(s3);
        auto t0 = std::chrono::steady_clock::now();
        const auto a = bd::makeWaveView(*r3.take, r3.pm, s3);
        tMiss = std::min(tMiss, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        endMs = a->playedEndMs;
        CHECK(a->stemsPending);   // dirt and longer than kStemsInlineMs: the stems come later (withStems)
        t0 = std::chrono::steady_clock::now();
        (void)bd::renderPlayed(*r3.take, a->playedOpts);
        tPlayed = std::min(tPlayed, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        t0 = std::chrono::steady_clock::now();
        (void)bd::stemSignals(r3.pm, s3);
        tStems = std::min(tStems, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    std::printf("3000 ms take (dirt, stereo), played %.0f ms: makeWaveView miss %.2f ms (stems pending), renderPlayed %.2f ms, "
                "stemSignals %.2f ms (withStems, on request)\n",
                endMs, tMiss, tPlayed, tStems);
#ifdef NDEBUG
    CHECK(tMiss <= 15.0);
#endif
}

TEST_CASE("wave_view_with_stems_builds_the_pending_stems", "[wave_view]") {
    // 1600 ms with dirt: over kStemsInlineMs, so the stems are pending
    bd::SoundSpec spec = layered(0.4);
    spec.amp.back().t = 1600;
    spec.length = 1600;
    const Rendered r = renderRoot(spec);
    REQUIRE(static_cast<double>(r.pm.oMain.size()) / 48.0 > bd::kStemsInlineMs);
    const auto wv = bd::makeWaveView(*r.take, r.pm, spec);
    REQUIRE(wv->stemsPending);
    for (const auto& st : wv->stems) CHECK(st.topMs.empty());
    const auto full = bd::withStems(*wv);
    CHECK_FALSE(full->stemsPending);
    CHECK(full->played == wv->played);
    const auto sig = bd::stemSignals(r.pm, spec);
    const std::size_t ms = (r.pm.oMain.size() + 47) / 48;
    for (std::size_t k = 0; k < 5; k++) {
        const auto& st = full->stems[k];
        REQUIRE(st.topMs.size() == ms);
        bool ok = true;
        for (std::size_t m = 0; m < ms; m++) {
            float lo = sig[k][m * 48], hi = lo;
            for (std::size_t i = m * 48; i < std::min(sig[k].size(), (m + 1) * 48); i++) {
                lo = std::min(lo, sig[k][i]);
                hi = std::max(hi, sig[k][i]);
            }
            if (st.topMs[m] != hi || st.botMs[m] != lo) ok = false;
        }
        CHECK(ok);
    }
    // kept: the next root render of the same PreMaster gets them at once; a view with stems is copied as it is
    const auto again = bd::makeWaveView(*r.take, r.pm, spec);
    CHECK_FALSE(again->stemsPending);
    CHECK(again->stems[bd::WaveView::body].topMs == full->stems[bd::WaveView::body].topMs);
    CHECK(bd::withStems(*again)->stems[bd::WaveView::noise].botMs == again->stems[bd::WaveView::noise].botMs);
    // a clean long sound has them inline
    bd::SoundSpec clean = spec;
    clean.dirt.amount = 0;
    const Rendered rc = renderRoot(clean);
    CHECK_FALSE(bd::makeWaveView(*rc.take, rc.pm, clean)->stemsPending);
}
