// W4-F (PLAN 4.1, 9.1 A2): layer.hit.follow. The sample of the hit is resampled by 2^(semi/12) per note (worker side).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/kick_params.h"
#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"

namespace {

constexpr double kPi = 3.141592653589793;

std::shared_ptr<const bd::LayerSample> sineSample(double hz, std::size_t frames) {
    std::vector<float> pcm(frames);
    for (std::size_t i = 0; i < frames; ++i) pcm[i] = static_cast<float>(0.5 * std::sin(2 * kPi * hz * static_cast<double>(i) / 48000.0));
    auto s = bd::makeSample(48000, bd::f32ToB64(pcm), "sine", 0);   // with b64: the render carries the sample as JSON
    REQUIRE(s != nullptr);
    return s;
}

bd::SoundSpec sampleSpec(const std::shared_ptr<const bd::LayerSample>& smp, bool follow) {
    bd::SoundSpec s = bd::factory808();
    s.layer.hit.source = bd::SoundSpec::Layer::Hit::Source::sample;
    s.layer.hit.sample = smp;
    s.layer.hit.level = 1;
    s.layer.hit.follow = follow;
    return s;
}

bool sameBits(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

bd::json::Value parsed(const std::string& t) {
    std::string err;
    bd::json::Value v = bd::json::parse(t, err);
    REQUIRE(err.empty());
    return v;
}

// Frequency of the strongest bin of a direct DFT scan (Hann window), step 2 Hz.
double peakHz(const std::vector<float>& x) {
    const std::size_t n = x.size();
    double bestHz = 0, best = -1;
    for (double hz = 300; hz <= 4500; hz += 2) {
        double re = 0, im = 0;
        const double w0 = 2 * kPi * hz / 48000.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double win = 0.5 - 0.5 * std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(n));
            re += x[i] * win * std::cos(w0 * static_cast<double>(i));
            im += x[i] * win * std::sin(w0 * static_cast<double>(i));
        }
        const double m = re * re + im * im;
        if (m > best) { best = m; bestHz = hz; }
    }
    return bestHz;
}

}  // namespace

TEST_CASE("sample_follow_spec_json", "[sample_follow]") {
    bd::SoundSpec s = bd::factory808();
    CHECK_FALSE(s.layer.hit.follow);
    const std::string off = bd::json::write(bd::toJson(s));
    CHECK(off.find("\"follow\":false") != std::string::npos);
    s.layer.hit.follow = true;
    const std::string on = bd::json::write(bd::toJson(s));
    CHECK(on.find("\"follow\":true") != std::string::npos);
    CHECK(bd::fromJson(parsed(on)).layer.hit.follow);
    CHECK_FALSE(bd::fromJson(parsed(off)).layer.hit.follow);
    CHECK(bd::json::write(bd::toJson(bd::fromJson(parsed(on)))) == on);
    // the cache key follows the switch
    CHECK(bd::preMasterKey(bd::factory808()) != bd::preMasterKey(s));
    // a JSON without the key (an old project) = off; a wrong type = off
    const std::string noKey = [&] {
        std::string t = off;
        const std::string k = "\"follow\":false,";
        const std::size_t p = t.find(k);
        REQUIRE(p != std::string::npos);
        t.erase(p, k.size());
        return t;
    }();
    CHECK_FALSE(bd::fromJson(parsed(noKey)).layer.hit.follow);
    std::string bad = off;
    bad.replace(bad.find("\"follow\":false"), 14, "\"follow\":1");
    CHECK_FALSE(bd::fromJson(parsed(bad)).layer.hit.follow);
}

TEST_CASE("sample_follow_semi0_equals_off_bit_for_bit", "[sample_follow]") {
    const auto smp = sineSample(1000, 24000);
    const bd::SoundSpec on = sampleSpec(smp, true), off = sampleSpec(smp, false);
    const bd::KickParams a = bd::buildKick(on, 0), b = bd::buildKick(off, 0);
    CHECK(a.click.captured == smp);   // no copy at semi 0
    CHECK(b.click.captured == smp);
    const bd::PreMaster pa = bd::buildPreMaster(on, 0), pb = bd::buildPreMaster(off, 0);
    CHECK(sameBits(pa.oMain, pb.oMain));
    CHECK(sameBits(pa.hMain, pb.hMain));
    CHECK(sameBits(pa.loopMain, pb.loopMain));
    CHECK(sameBits(pa.oSub, pb.oSub));
    CHECK(sameBits(pa.hSub, pb.hSub));
    // off at another semi: the pointer is the shared one too
    CHECK(bd::buildKick(off, 7).click.captured == smp);
}

TEST_CASE("sample_follow_plus12_halves_length_and_doubles_peak", "[sample_follow]") {
    const auto smp = sineSample(1000, 24000);
    const std::vector<float> before = smp->pcm;
    const bd::KickParams k = bd::buildKick(sampleSpec(smp, true), 12);
    REQUIRE(k.click.captured != nullptr);
    CHECK(k.click.captured != smp);
    const std::size_t n = k.click.captured->pcm.size();
    CHECK(n + 1 >= 12000);
    CHECK(n <= 12001);
    const double f = peakHz(k.click.captured->pcm);
    CHECK(f >= 2000 * 0.98);
    CHECK(f <= 2000 * 1.02);
    // the shared sample is untouched
    CHECK(sameBits(smp->pcm, before));
    CHECK(smp->hash == bd::hashPcm(smp->pcm));
    CHECK(bd::buildKick(sampleSpec(smp, false), 12).click.captured == smp);
}

TEST_CASE("sample_follow_minus12_doubles_length_capped_by_sound", "[sample_follow]") {
    const auto smp = sineSample(2000, 12000);
    const bd::KickParams k = bd::buildKick(sampleSpec(smp, true), -12);
    REQUIRE(k.click.captured != nullptr);
    const std::size_t n = k.click.captured->pcm.size();
    CHECK(n + 1 >= 24000);
    CHECK(n <= 24001);
    const double f = peakHz(k.click.captured->pcm);
    CHECK(f >= 1000 * 0.98);
    CHECK(f <= 1000 * 1.02);

    // a long sample: the result is cut to the sound length (length ms * 48 frames)
    bd::SoundSpec s = sampleSpec(sineSample(1000, 40000), true);
    const bd::KickParams kc = bd::buildKick(s, -12);
    REQUIRE(kc.click.captured != nullptr);
    CHECK(kc.click.captured->pcm.size() == static_cast<std::size_t>(std::lround(kc.length * 48)));
    CHECK(kc.click.captured->pcm.size() < 80000);
    // the cut is the head of the full result
    s.length = 3000;
    const bd::KickParams kl = bd::buildKick(s, -12);
    REQUIRE(kl.click.captured != nullptr);
    CHECK(kl.click.captured->pcm.size() == 80000);
    const std::vector<float>& a = kc.click.captured->pcm;
    CHECK(std::memcmp(a.data(), kl.click.captured->pcm.data(), a.size() * sizeof(float)) == 0);
}

TEST_CASE("sample_follow_changes_the_take_only_with_a_sample", "[sample_follow]") {
    const auto smp = sineSample(1000, 24000);
    const bd::PreMaster pf = bd::buildPreMaster(sampleSpec(smp, true), 7), po = bd::buildPreMaster(sampleSpec(smp, false), 7);
    CHECK_FALSE(sameBits(pf.oMain, po.oMain));

    for (const auto src : { bd::SoundSpec::Layer::Hit::Source::off, bd::SoundSpec::Layer::Hit::Source::click }) {
        bd::SoundSpec a = bd::factory808(), b = bd::factory808();
        a.layer.hit.source = b.layer.hit.source = src;
        a.layer.hit.sample = b.layer.hit.sample = smp;
        a.layer.hit.follow = true;
        for (const int semi : { -12, 5, 12 }) {
            const bd::PreMaster x = bd::buildPreMaster(a, semi), y = bd::buildPreMaster(b, semi);
            CHECK(sameBits(x.oMain, y.oMain));
            CHECK(sameBits(x.hMain, y.hMain));
            CHECK(sameBits(x.loopMain, y.loopMain));
        }
    }
    // source sample with a null sample is a silent hit; follow does not crash
    bd::SoundSpec n = bd::factory808();
    n.layer.hit.source = bd::SoundSpec::Layer::Hit::Source::sample;
    n.layer.hit.follow = true;
    CHECK(bd::buildKick(n, 5).click.captured == nullptr);
}

// The render takes the pcm as it is: a sample whose b64 is empty and whose srcSr is odd renders bit for bit like the real one
// (the old path encoded, decoded and resampled the sample in every render).
TEST_CASE("sample_follow_render_does_not_read_b64", "[sample_follow]") {
    const auto good = sineSample(1000, 24000);
    auto odd = std::make_shared<bd::LayerSample>();
    odd->name = good->name;
    odd->srcSr = 384000;
    odd->pcm = good->pcm;
    odd->hash = good->hash;
    for (const int semi : {0, 7}) {
        const bd::PreMaster a = bd::buildPreMaster(sampleSpec(good, true), semi);
        const bd::PreMaster b = bd::buildPreMaster(sampleSpec(odd, true), semi);
        CHECK(sameBits(a.oMain, b.oMain));
        CHECK(sameBits(a.hMain, b.hMain));
        CHECK(sameBits(a.oSub, b.oSub));
        CHECK(sameBits(a.hSub, b.hSub));
    }
}
