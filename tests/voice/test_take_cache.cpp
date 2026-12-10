// take_cache_: bd::NoteRenderer (the PreMaster cache) and bd::makeCachedRenderFn. A cached take must equal a cold
// buildNoteTake bit for bit; a master-only change must hit, a change of anything buildPreMaster reads must miss.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/take.h"

namespace {

using bd::NoteRenderer;
using bd::SoundSpec;

double msSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

template <class F>
double bestOf3(F&& f) {
    double best = 1e30;
    for (int i = 0; i < 3; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        f();
        best = std::min(best, msSince(t0));
    }
    return best;
}

// A short spec keeps the tests fast; the timing test uses the default length.
SoundSpec cleanSpec(double length = 500) {
    SoundSpec s = bd::legacy808();
    s.length = length;
    return s;
}

SoundSpec dirtSpec(double length = 500) {
    SoundSpec s = cleanSpec(length);
    s.dirt.amount = 0.6;
    s.dirt.character = bd::dirt::Character::Torn;
    return s;
}

// Every knob of the master on.
void masterAllOn(SoundSpec& s) {
    s.master.filter.amount = 0.3;
    s.master.filter.res = 0.5;
    s.master.filter.slope = 24;
    s.master.wide.amount = 1;
    s.master.out.push = 0.8;
    s.master.out.mode = bd::master::MasterSettings::Mode::both;
}

bool sameTake(const bd::NoteTake& a, const bd::NoteTake& b) {
    return a.semi == b.semi && a.o == b.o && a.h == b.h && a.oR == b.oR && a.hR == b.hR && a.rel == b.rel && a.th == b.th &&
           a.len == b.len && a.relDur == b.relDur && a.fh == b.fh && a.err == b.err && a.s0 == b.s0 && a.s1 == b.s1 &&
           a.k == b.k && a.generation == b.generation;
}

// The cached render of (spec, semi) equals the cold one.
bool matchesCold(NoteRenderer& r, const SoundSpec& spec, int semi) {
    const std::unique_ptr<bd::NoteTake> a = r(spec, semi);
    const std::unique_ptr<bd::NoteTake> b = bd::buildNoteTake(spec, semi);
    return a && b && sameTake(*a, *b);
}

}  // namespace

TEST_CASE("take_cache_master_only_change_hits_and_is_bit_identical", "[take_cache]") {
    for (const bool dirt : {false, true}) {
        NoteRenderer r;
        SoundSpec spec = dirt ? dirtSpec() : cleanSpec();
        CHECK(matchesCold(r, spec, 0));
        CHECK(r.stats().misses == 1);
        CHECK(r.stats().hits == 0);

        SoundSpec m1 = spec;
        masterAllOn(m1);
        CHECK(matchesCold(r, m1, 0));
        SoundSpec m2 = spec;
        m2.master.wide.amount = 0.5;
        m2.master.wide.monoCheck = true;
        m2.master.filter.amount = -0.4;
        CHECK(matchesCold(r, m2, 0));
        SoundSpec m3 = spec;
        m3.master.out.mode = bd::master::MasterSettings::Mode::clip;
        m3.master.out.push = 1;
        CHECK(matchesCold(r, m3, 0));

        const NoteRenderer::Stats st = r.stats();
        CHECK(st.misses == 1);
        CHECK(st.hits == 3);
        CHECK(st.entries == 1);
    }
}

TEST_CASE("take_cache_change_of_a_render_input_misses", "[take_cache]") {
    NoteRenderer r;
    const SoundSpec base = dirtSpec();
    CHECK(matchesCold(r, base, 0));
    uint64_t misses = r.stats().misses;
    const auto expectMiss = [&](const SoundSpec& s, const char* what) {
        INFO(what);
        CHECK(matchesCold(r, s, 0));
        CHECK(r.stats().misses == misses + 1);
        misses = r.stats().misses;
    };
    {
        SoundSpec s = base;
        s.dirt.amount = 0.61;
        expectMiss(s, "dirt amount");
    }
    {
        SoundSpec s = base;
        s.dirt.character = bd::dirt::Character::Torn == base.dirt.character ? bd::dirt::Character::Fist : bd::dirt::Character::Torn;
        expectMiss(s, "dirt character");
    }
    {
        SoundSpec s = base;
        bd::DirtFineSpec f;
        f.bite = 0.9;
        s.dirt.fine = f;
        expectMiss(s, "dirt fine");
    }
    {
        SoundSpec s = base;
        s.dirt.amount = 0;
        expectMiss(s, "dirt off (clean branch)");
    }
    {
        SoundSpec s = base;
        s.length = 450;
        expectMiss(s, "length");
    }
    {
        SoundSpec s = base;
        s.sub.db = -12;
        expectMiss(s, "sub level");
    }
    {
        SoundSpec s = base;
        s.sub.on = false;
        expectMiss(s, "sub off");
    }
    {
        SoundSpec s = base;
        s.sub.octave = -1;
        expectMiss(s, "sub octave");
    }
    {
        SoundSpec s = base;
        s.wave = bd::Wave::Sine == base.wave ? bd::Wave::Triangle : bd::Wave::Sine;
        expectMiss(s, "wave");
    }
    {
        SoundSpec s = base;
        REQUIRE(s.pitch.size() >= 2);
        s.pitch.back().v *= 1.1;
        expectMiss(s, "pitch");
    }
    {
        SoundSpec s = base;
        REQUIRE(s.amp.size() >= 2);
        s.amp[1].v *= 0.9;
        expectMiss(s, "amp");
    }
    {
        SoundSpec s = base;   // the hold mark decides th: set on dot 1, then moved to dot 2 (each a new key, each equals cold)
        s.ampHold = 1;
        expectMiss(s, "hold mark set");
    }
    {
        SoundSpec s = base;
        s.ampHold = 2;
        expectMiss(s, "hold mark on another dot");
    }
    // another semi is another entry
    CHECK(matchesCold(r, base, 3));
    CHECK(r.stats().misses == misses + 1);
}

TEST_CASE("take_cache_out_db_play_style_and_glide_hit", "[take_cache]") {
    NoteRenderer r;
    const SoundSpec base = cleanSpec();
    CHECK(matchesCold(r, base, 0));
    SoundSpec a = base;
    a.outDb = -9;
    CHECK(matchesCold(r, a, 0));
    SoundSpec b = base;
    b.playStyle = base.playStyle == bd::PlayStyle::note ? bd::PlayStyle::trigger : bd::PlayStyle::note;
    CHECK(matchesCold(r, b, 0));
    SoundSpec c = base;
    c.glide.mode = bd::GlideMode::off;
    c.glide.ms = 400;
    c.glide.sync = true;
    c.glide.note = 3;
    CHECK(matchesCold(r, c, 0));
    SoundSpec d = base;   // the release section is read by the voice at key up, not by the takes
    d.release.mode = bd::SoundSpec::Release::Mode::time;
    d.release.ms = 1500;
    d.release.c = 0.6;
    CHECK(matchesCold(r, d, 0));
    const NoteRenderer::Stats st = r.stats();
    CHECK(st.misses == 1);
    CHECK(st.hits == 4);
}

TEST_CASE("take_cache_small_cap_keeps_bytes_under_cap_and_drops_the_farthest", "[take_cache]") {
    const SoundSpec spec = cleanSpec();
    // learn the sizes with a big cap
    NoteRenderer big;
    for (int s = 0; s <= 3; ++s) big(spec, s);
    const std::size_t total = big.stats().bytes;
    REQUIRE(big.stats().entries == 4);

    const std::size_t cap = total - 1;   // the four notes do not fit, any three do
    NoteRenderer r(cap);
    for (int s = 0; s <= 3; ++s) r(spec, s);
    NoteRenderer::Stats st = r.stats();
    CHECK(st.bytes <= cap);
    CHECK(st.entries == 3);
    const uint64_t hits0 = st.hits;
    r(spec, 3);   // the last rendered note stays
    r(spec, 2);
    r(spec, 1);
    CHECK(r.stats().hits == hits0 + 3);
    r(spec, 0);   // the farthest from the last rendered semi (3) was note 0
    CHECK(r.stats().hits == hits0 + 3);
    CHECK(r.stats().bytes <= cap);

    // one entry bigger than the cap is not kept, the take is still right
    NoteRenderer tiny(1000);
    CHECK(matchesCold(tiny, spec, 0));
    CHECK(tiny.stats().bytes <= 1000);
    CHECK(tiny.stats().entries == 0);
}

TEST_CASE("take_cache_stale_spec_entries_go_first", "[take_cache]") {
    const SoundSpec a = cleanSpec();
    SoundSpec b = a;
    b.length = 450;
    NoteRenderer probe;
    probe(a, 1);
    probe(b, 0);
    probe(b, 20);
    const std::size_t cap = probe.stats().bytes - 1;   // the three notes do not fit, any two do
    NoteRenderer r(cap);
    r(a, 1);
    r(b, 0);
    r(b, 20);   // pure distance would drop b(0); the stale a(1) goes first
    const uint64_t h0 = r.stats().hits;
    r(b, 0);
    CHECK(r.stats().hits == h0 + 1);
    CHECK(r.stats().bytes <= cap);
}

TEST_CASE("take_cache_keeps_only_the_current_and_previous_spec_keys", "[take_cache]") {
    const SoundSpec a = cleanSpec();
    SoundSpec b = a, c = a;
    b.length = 450;
    c.length = 400;
    NoteRenderer r;   // the default cap: nothing is dropped for size here
    r(a, 0);
    r(a, 1);
    r(b, 0);
    CHECK(r.stats().entries == 3);   // a is the previous key: kept for one undo step
    r(c, 0);
    CHECK(r.stats().entries == 2);   // a(0), a(1) dropped at once, b(0) and c(0) kept
    uint64_t h = r.stats().hits;
    CHECK(matchesCold(r, b, 0));     // undo to b: a hit, bit-identical to a cold render
    CHECK(r.stats().hits == h + 1);
    const uint64_t m = r.stats().misses;
    CHECK(matchesCold(r, a, 0));     // a is gone: a miss, still the cold result
    CHECK(r.stats().misses == m + 1);
    CHECK(r.stats().entries == 2);   // now a(0) and b(0): c(0) dropped
    h = r.stats().hits;
    r(b, 0);
    CHECK(r.stats().hits == h + 1);
    // a master-only change keeps the key: nothing is dropped
    SoundSpec bw = b;
    masterAllOn(bw);
    r(bw, 0);
    CHECK(r.stats().hits == h + 2);
    CHECK(r.stats().entries == 2);
}

TEST_CASE("take_cache_two_threads_give_the_cold_results", "[take_cache]") {
    const SoundSpec clean = cleanSpec(), dirt = dirtSpec();
    SoundSpec dirtWide = dirt;
    masterAllOn(dirtWide);
    const std::vector<std::pair<SoundSpec, int>> jobs = {{clean, 0}, {dirt, 0}, {dirtWide, 0}, {clean, 2}, {dirt, 2}, {dirtWide, 2}};
    std::vector<std::unique_ptr<bd::NoteTake>> cold;
    for (const auto& [s, semi] : jobs) cold.push_back(bd::buildNoteTake(s, semi));

    NoteRenderer r;
    std::vector<std::vector<std::unique_ptr<bd::NoteTake>>> got(2);
    const auto work = [&](int id) {
        for (int round = 0; round < 2; ++round)
            for (std::size_t j = 0; j < jobs.size(); ++j) {
                const std::size_t k = (j + static_cast<std::size_t>(id) * 3) % jobs.size();
                auto t = r(jobs[k].first, jobs[k].second);
                if (round == 0) {
                    if (got[static_cast<std::size_t>(id)].empty()) got[static_cast<std::size_t>(id)].resize(jobs.size());
                    got[static_cast<std::size_t>(id)][k] = std::move(t);
                }
            }
    };
    std::thread t0(work, 0), t1(work, 1);
    t0.join();
    t1.join();
    for (std::size_t id = 0; id < 2; ++id)
        for (std::size_t k = 0; k < jobs.size(); ++k) {
            REQUIRE(got[id][k] != nullptr);
            CHECK(sameTake(*got[id][k], *cold[k]));
        }
    const NoteRenderer::Stats st = r.stats();
    CHECK(st.entries == 4);   // clean(0), dirt(0), clean(2), dirt(2): the masters share the entries
    CHECK(st.hits + st.misses == 24);
}

TEST_CASE("take_cache_render_fn_is_copyable_and_shares_the_cache", "[take_cache]") {
    const bd::RenderFn f = bd::makeCachedRenderFn();
    const bd::RenderFn g = f;   // a copy shares the same renderer
    const SoundSpec a = cleanSpec();
    SoundSpec b = a;
    masterAllOn(b);
    const auto t1 = f(a, 1);
    const auto t2 = g(b, 1);
    const auto cold = bd::buildNoteTake(b, 1);
    REQUIRE(t1 != nullptr);
    REQUIRE(t2 != nullptr);
    CHECK(sameTake(*t2, *cold));
}

namespace {

// A decaying tone, 1 s at 48 kHz, as a layer sample (timing only).
std::shared_ptr<const bd::LayerSample> timingSample1s() {
    std::vector<float> x(48000);
    for (int i = 0; i < 48000; ++i)
        x[static_cast<std::size_t>(i)] = static_cast<float>(0.5 * std::sin(2 * 3.141592653589793 * 900.0 * i / 48000) * std::exp(-i / 9000.0));
    return bd::makeSample(48000, bd::f32ToB64(x), "timing", bd::kMaxSampleFrames);
}

}  // namespace

TEST_CASE("take_cache_timing", "[take_cache]") {
    // Release timing (printed). Default spec length. A master change re-renders the warm range from the cache; a dirt change
    // misses all of it.
    SoundSpec clean = bd::legacy808();
    SoundSpec dirt = clean;
    dirt.dirt.amount = 0.6;
    dirt.dirt.character = bd::dirt::Character::Torn;
    for (const auto& [id, spec] : {std::pair<const char*, SoundSpec>{"clean808", clean}, {"dirt_torn", dirt}}) {
        for (const bool on : {false, true}) {
            SoundSpec s = spec;
            if (on) masterAllOn(s);
            const double full = bestOf3([&] { REQUIRE(bd::buildNoteTake(s, 0) != nullptr); });
            const bd::PreMaster pm = bd::buildPreMaster(s, 0);
            const double fin = bestOf3([&] { REQUIRE(bd::finishTake(pm, s.master) != nullptr); });
            std::printf("TIMING take_cache %s master %s: buildNoteTake %.1f ms, finishTake only %.1f ms\n", id, on ? "all-on" : "default", full,
                        fin);
        }
        // bytes per note and for the warm range (-12..35 = 48 notes)
        NoteRenderer r;
        r(spec, 0);
        const std::size_t one = r.stats().bytes;
        const auto t0 = std::chrono::steady_clock::now();
        for (int semi = -12; semi <= 35; ++semi) r(spec, semi);
        const double cold = msSince(t0);
        const NoteRenderer::Stats st = r.stats();
        std::printf("TIMING take_cache %s: %.2f MB per note at semi 0, %.1f MB for %zu notes, cold render of the range %.0f ms\n", id,
                    static_cast<double>(one) / 1048576.0, static_cast<double>(st.bytes) / 1048576.0, st.entries, cold);
        REQUIRE(st.entries == 48);
        // master change, cache warm (best of 3, each run a new master value so nothing is shared but the PreMaster)
        int n = 0;
        const double warm = bestOf3([&] {
            SoundSpec m = spec;
            masterAllOn(m);
            m.master.out.push = 0.1 + 0.1 * ++n;
            for (int semi = -12; semi <= 35; ++semi) REQUIRE(r(m, semi) != nullptr);
        });
        // dirt change: every note misses (best of 3, a new amount each run)
        const double miss = bestOf3([&] {
            SoundSpec d = spec;
            masterAllOn(d);   // the same master as above, so the two numbers differ only by the cache
            d.dirt.amount = 0.3 + 0.1 * ++n;
            for (int semi = -12; semi <= 35; ++semi) REQUIRE(r(d, semi) != nullptr);
        });
        std::printf("TIMING take_cache %s warm range of 48 notes: master change %.0f ms (cache warm), dirt change %.0f ms\n", id, warm, miss);
    }
    // Step 3 rows (master defaults): cache miss = buildNoteTake, cache hit = finishTake only (a master change), MB per note at semi 0,
    // and a cold render of the 48-note range (every note a miss; with follow on every note also resamples the sample).
    std::vector<std::pair<const char*, SoundSpec>> s3;
    s3.emplace_back("s3_factory808", bd::factory808());
    {
        SoundSpec s = bd::legacy808();
        s.ampHold = 1;
        s3.emplace_back("s3_hold_mark", s);
        s = bd::legacy808();
        s.layer.noise.level = 0.7;
        s.layer.noise.hold = 1500;
        s.layer.noise.decay = 300;
        s3.emplace_back("s3_noise_hold_1500", s);
        s = bd::legacy808();
        s.layer.hit.source = SoundSpec::Layer::Hit::Source::click;
        s.layer.hit.level = 0.6;
        s3.emplace_back("s3_click", s);
        s = bd::legacy808();
        s.layer.hit.source = SoundSpec::Layer::Hit::Source::sample;
        s.layer.hit.level = 0.8;
        s.layer.hit.sample = timingSample1s();
        s3.emplace_back("s3_sample_1s_fixed", s);
        s.layer.hit.follow = true;
        s3.emplace_back("s3_sample_1s_follow", s);
        s = bd::factory808();
        s.layer.noise.level = 0.7;
        s.layer.noise.hold = 1500;
        s.layer.noise.decay = 300;
        s.layer.hit.source = SoundSpec::Layer::Hit::Source::sample;
        s.layer.hit.level = 0.8;
        s.layer.hit.sample = timingSample1s();
        s.dirt.amount = 0.6;
        s.dirt.character = bd::dirt::Character::Torn;
        s3.emplace_back("s3_all_layers_dirt_torn_060", s);
    }
    for (const auto& [id, spec] : s3) {
        const int semi = 7;   // follow on: the sample is resampled per note, so a miss costs the resample too
        const double miss = bestOf3([&] { REQUIRE(bd::buildNoteTake(spec, semi) != nullptr); });
        const bd::PreMaster pm = bd::buildPreMaster(spec, semi);
        const double hit = bestOf3([&] { REQUIRE(bd::finishTake(pm, spec.master) != nullptr); });
        NoteRenderer r;
        r(spec, 0);
        const std::size_t one = r.stats().bytes;
        const auto t0 = std::chrono::steady_clock::now();
        for (int sm = -12; sm <= 35; ++sm) r(spec, sm);
        const double cold = msSince(t0);
        const NoteRenderer::Stats st = r.stats();
        std::printf("TIMING take_cache %s (semi %d): miss (buildNoteTake) %.1f ms, hit (finishTake only) %.1f ms, %.2f MB per note at semi 0, "
                    "%.1f MB for %zu notes, cold render of the range %.0f ms\n",
                    id, semi, miss, hit, static_cast<double>(one) / 1048576.0, static_cast<double>(st.bytes) / 1048576.0, st.entries, cold);
    }
}

namespace {

// A short synthetic hit at 48 kHz (n frames, a decaying tone), as base64 of Float32 LE.
std::string tickB64(int n, double f) {
    std::vector<float> x(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i)
        x[static_cast<std::size_t>(i)] = static_cast<float>(0.5 * std::sin(2 * 3.141592653589793 * f * i / 48000) * std::exp(-i / 2000.0));
    return bd::f32ToB64(x);
}

// The clean spec with a sample hit and a noise layer.
SoundSpec layerSpec(const std::string& b64 = tickB64(2400, 2000)) {
    SoundSpec s = cleanSpec();
    s.layer.noise.level = 0.7;
    s.layer.hit.source = SoundSpec::Layer::Hit::Source::sample;
    s.layer.hit.level = 0.8;
    s.layer.hit.sample = bd::makeSample(48000, b64, "tick", bd::kMaxSampleFrames);
    return s;
}

}  // namespace

TEST_CASE("take_cache_layer_change_misses_and_equals_cold", "[take_cache]") {
    // PLAN 3.6: every layer field is a render input: a change is a new key and the take equals the cold one
    using Src = SoundSpec::Layer::Hit::Source;
    NoteRenderer r;
    const SoundSpec base = layerSpec();
    REQUIRE(base.layer.hit.sample != nullptr);
    CHECK(matchesCold(r, base, 0));
    uint64_t misses = r.stats().misses;
    const auto expectMiss = [&](const SoundSpec& s, const char* what) {
        INFO(what);
        CHECK(matchesCold(r, s, 0));
        CHECK(r.stats().misses == misses + 1);
        misses = r.stats().misses;
    };
    { SoundSpec s = base; s.layer.noise.level = 1.2; expectMiss(s, "noise level"); }
    { SoundSpec s = base; s.layer.noise.type = bd::NoiseType::Hp; expectMiss(s, "noise type"); }
    { SoundSpec s = base; s.layer.noise.freq = 5000; expectMiss(s, "noise freq"); }
    { SoundSpec s = base; s.layer.noise.freqEnd = 800; expectMiss(s, "noise freqEnd"); }
    { SoundSpec s = base; s.layer.noise.decay = 120; expectMiss(s, "noise decay"); }
    { SoundSpec s = base; s.layer.noise.hold = 30; expectMiss(s, "noise hold"); }
    { SoundSpec s = base; s.layer.hit.level = 1.3; expectMiss(s, "hit level"); }
    { SoundSpec s = base; s.layer.hit.offset = 4; expectMiss(s, "hit offset"); }
    { SoundSpec s = base; s.layer.hit.hp = 300; expectMiss(s, "hit hp"); }
    { SoundSpec s = base; s.layer.hit.sample = bd::makeSample(48000, tickB64(2400, 2500), "tick", bd::kMaxSampleFrames); expectMiss(s, "another sample"); }
    { SoundSpec s = base; s.layer.hit.source = Src::click; expectMiss(s, "hit click"); }
    { SoundSpec s = base; s.layer.hit.source = Src::click; s.layer.hit.click.tone = 7000; expectMiss(s, "click tone"); }
    { SoundSpec s = base; s.layer.hit.source = Src::off; expectMiss(s, "hit off"); }
    { SoundSpec s = base; s.layer = SoundSpec::Layer(); expectMiss(s, "layer off"); }
}

TEST_CASE("take_cache_layer_same_sample_two_spec_copies_hit", "[take_cache]") {
    // the key carries the sample hash, not the pointer: a copy of the spec and a spec with the same sample decoded again
    // (another object) hit the entry; the take equals the cold one
    NoteRenderer r;
    const std::string b64 = tickB64(2400, 2000);
    const SoundSpec a = layerSpec(b64);
    const SoundSpec copy = a;  // shares the sample pointer
    const SoundSpec again = layerSpec(b64);
    REQUIRE(a.layer.hit.sample != nullptr);
    REQUIRE(again.layer.hit.sample != nullptr);
    REQUIRE(again.layer.hit.sample != a.layer.hit.sample);
    CHECK(matchesCold(r, a, 0));
    CHECK(matchesCold(r, copy, 0));
    CHECK(matchesCold(r, again, 0));
    CHECK(r.stats().misses == 1);
    CHECK(r.stats().hits == 2);
}

TEST_CASE("take_cache_key_has_no_base64", "[take_cache]") {
    // PLAN 3.6: preMasterKey = toJson(spec, sampleAsHash) with master, outDb, playStyle, glide and release reset
    const SoundSpec a = layerSpec();
    const bd::LayerSample& smp = *a.layer.hit.sample;
    const std::string key = bd::preMasterKey(a);
    CHECK(key.find(smp.b64) == std::string::npos);
    CHECK(key.find("\"b64\"") == std::string::npos);
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(smp.hash));
    CHECK(key.find(std::string("\"hash\":\"") + hex + "\"") != std::string::npos);
    CHECK(key.size() < smp.b64.size());
    // the parts the takes do not read do not change the key
    SoundSpec b = a;
    b.outDb = -6;
    b.release.mode = SoundSpec::Release::Mode::time;
    b.release.ms = 900;
    b.master.wide.amount = 0.5;
    CHECK(bd::preMasterKey(b) == key);
    // another sample is another key
    const SoundSpec c = layerSpec(tickB64(2400, 2500));
    CHECK(bd::preMasterKey(c) != key);
}

TEST_CASE("take_cache_held_noise_layer_equals_cold", "[take_cache]") {
    // W4-C (PLAN 3.6): a held note with a long noise layer (h rendered as long as o and cut back): the cached take equals the
    // cold one, clean and dirty, at a few notes; a master-only change hits and still equals the cold take
    for (const bool dirt : {false, true}) {
        INFO("dirt " << dirt);
        SoundSpec s = bd::factory808();
        s.layer.noise.level = 0.8;
        s.layer.noise.hold = 1500;
        s.layer.noise.decay = 400;
        if (dirt) {
            s.dirt.amount = 0.6;
            s.dirt.character = bd::dirt::Character::Torn;
        }
        NoteRenderer r;
        for (const int semi : {0, 2, -5}) {
            INFO("semi " << semi);
            CHECK(matchesCold(r, s, semi));
        }
        const uint64_t misses = r.stats().misses;
        masterAllOn(s);
        for (const int semi : {0, 2, -5}) {
            INFO("master all on, semi " << semi);
            CHECK(matchesCold(r, s, semi));
        }
        CHECK(r.stats().misses == misses);
    }
}
