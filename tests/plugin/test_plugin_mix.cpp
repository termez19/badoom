// plugin_mix_: the v4 pair of SpecParams (PLAN v3.1 C2, C4, C5): specFromValues4 / fromSpec4 next to the old pair. The
// processor does not use them yet (the switch is W3-A); here they are checked as pure functions.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/env_fit.h"
#include "core/json.h"
#include "core/preset.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "plugin/Params.h"
#include "plugin/SpecParams.h"

using bd::Dot;
using bd::SoundSpec;
using namespace bd::plugin;

namespace
{
    std::string specText (const SoundSpec& s) { return bd::json::write (bd::toJson (s)); }

    SoundSpec parsed (const std::string& text)
    {
        std::string error;
        const bd::json::Value v = bd::json::parse (text, error);
        REQUIRE (error.empty());
        return bd::fromJson (v);
    }

    std::size_t at (const char* id)
    {
        const ParamDef* d = findParam (id);
        REQUIRE (d != nullptr);
        return static_cast<std::size_t> (d - paramDefs().data());
    }

    std::array<float, kParamCount> defaults()
    {
        std::array<float, kParamCount> v {};
        for (std::size_t i = 0; i < kParamCount; ++i)
            v[i] = static_cast<float> (paramDefs()[i].def);
        return v;
    }

    void set (std::array<float, kParamCount>& v, const char* id, double plain)
    {
        v[at (id)] = static_cast<float> (snapToStep (paramDefs()[at (id)], plain));
    }

    // curves in the v4 form: zero dot (ca 0.2), attack (c -0.4), two extra dots, sustain; release c 0.35
    SoundSpec v4Curves()
    {
        SoundSpec c = bd::legacy808();
        c.amp = { Dot { 0, 0, 0.2 }, Dot { 4, 0.9, -0.4 }, Dot { 60, 0.7, -0.3 }, Dot { 200, 0.4, 0.1 }, Dot { 300, 0.2, 0 } };
        c.ampHold = 4;
        c.release = { SoundSpec::Release::Mode::time, 640, 0.35 };
        c.env = 1;
        c.mix.present = true;
        c.length = 310;
        return c;
    }

    // the 21 rows of step 4 off their defaults (and matching v4Curves for the envelope)
    std::array<float, kParamCount> v4Values()
    {
        auto v = defaults();
        set (v, "mixBodyDb", -3);
        set (v, "mixBodyOn", 1);
        set (v, "mixHitDb", -12);
        set (v, "mixHitOn", 1);
        set (v, "mixSampleDb", 2.5);
        set (v, "mixSampleOn", 1);
        set (v, "mixNoiseDb", -20);
        set (v, "mixNoiseOn", 1);
        set (v, "mixSubDb", -60);
        set (v, "mixSubOn", 0);
        set (v, "envAttackMs", 4);
        set (v, "envAttackLevel", 0.9);
        set (v, "envSustainMs", 300);
        set (v, "envSustainLevel", 0.2);
        set (v, "envReleaseMs", 640);
        set (v, "waveBend", 0.5);
        set (v, "noiseLen", 1);
        set (v, "sampleOffset", 3);
        set (v, "sampleHp", 120);
        set (v, "sampleLp", 3000);
        set (v, "hitLp", 3000);
        return v;
    }

    double maxDiffFrom (const std::vector<float>& a, const std::vector<float>& b, std::size_t from)
    {
        double m = 0;
        for (std::size_t i = from; i < std::min (a.size(), b.size()); ++i)
            m = std::max (m, std::fabs (static_cast<double> (a[i]) - static_cast<double> (b[i])));
        return m;
    }
}

TEST_CASE ("plugin_mix_spec4_writes_every_step4_field")
{
    const SoundSpec c = v4Curves();
    const SoundSpec s = specFromValues4 (c, v4Values());
    CHECK (s.mix.present);
    CHECK (s.mix.body == SoundSpec::Mix::Lane { -3, true });
    CHECK (s.mix.hit == SoundSpec::Mix::Lane { -12, true });
    CHECK (s.mix.sample.db == 2.5);
    CHECK (s.mix.sample.on);
    CHECK (s.mix.sample.offset == 3);
    CHECK (s.mix.sample.hp == 120);
    CHECK (s.mix.sample.lp == 3000);
    CHECK (s.mix.noise == SoundSpec::Mix::Lane { -20, true });
    CHECK (s.mix.sub == SoundSpec::Mix::Lane { -60, false });
    CHECK (s.bend == 0.5);
    CHECK (s.layer.noise.len == SoundSpec::Layer::Noise::Len::note);
    CHECK (s.layer.hit.lp == 3000);
    CHECK (s.env == 1);
    CHECK (s.amp == c.amp);
    CHECK (s.ampHold == 4);
    CHECK (s.release == SoundSpec::Release { SoundSpec::Release::Mode::time, 640, 0.35 });
    CHECK (s.length == 310);

    // defaults of the 21 rows: the mix of C1 (body 0 on, tick -8 off, sample -8 off, noise -6 off, sub -6 on), no bend, short
    // noise, lp off, attack 0.5 ms at 1, hold 400 ms at 0.25, release 500 ms (step 5 defaults)
    const SoundSpec d = specFromValues4 (c, defaults());
    CHECK (d.mix == SoundSpec::Mix { true, { 0, true }, { -8, false }, { { -8, false }, 0, 20, 20000 }, { -6, false }, { -6, true } });
    CHECK (d.bend == 0);
    CHECK (d.layer.noise.len == SoundSpec::Layer::Noise::Len::short_);
    CHECK (d.layer.hit.lp == 20000);
    CHECK (d.amp.front() == Dot { 0, 0, 0.2 });
    CHECK (d.amp[1] == Dot { 0.5, 1, -0.4 });
    CHECK (d.amp.back() == Dot { 400, 0.25, 0 });
    CHECK (d.release.ms == 500);
    CHECK (d.length == 410);
}

TEST_CASE ("plugin_mix_round_trip_values_spec_values")
{
    const auto values = v4Values();
    const SoundSpec s = specFromValues4 (v4Curves(), values);
    const Spec4 back = fromSpec4 (s);   // env mark: as it is
    CHECK (specText (back.curves) == specText (s));
    for (std::size_t i = 52; i < kParamCount; ++i)
    {
        INFO (paramDefs()[i].id);
        CHECK (back.values[i] == values[i]);
    }
    CHECK (specText (specFromValues4 (back.curves, back.values)) == specText (s));

    // and through the JSON (the preset and the state carry the spec as JSON)
    const SoundSpec j = parsed (specText (s));
    CHECK (specText (j) == specText (s));
    const Spec4 fromJ = fromSpec4 (j);
    CHECK (fromJ.values == back.values);
}

TEST_CASE ("plugin_mix_round_trip_spec_values_spec_of_old_sounds")
{
    for (const auto& p : bd::factoryPresets())
    {
        INFO (p.name);
        const Spec4 f = fromSpec4 (p.spec);
        const SoundSpec s = specFromValues4 (f.curves, f.values);
        // the envelope as fitted; the rest of the spec is snapped to the steps once (mix dB of mixFromLegacy, knee, ...)
        CHECK (s.amp == f.curves.amp);
        CHECK (s.ampHold == f.curves.ampHold);
        CHECK (s.release == f.curves.release);
        CHECK (s.length == f.curves.length);
        CHECK (s.mix.present);
        CHECK (s.env == 1);
        const Spec4 again = fromSpec4 (s);
        CHECK (again.values == f.values);
        CHECK (specText (again.curves) == specText (s));
    }
}

TEST_CASE ("plugin_mix_legacy_knobs_do_not_reach_spec4")
{
    const SoundSpec c = v4Curves();
    const auto base = v4Values();
    const std::string want = specText (specFromValues4 (c, base));
    struct Move { const char* id; double plain; };
    const Move moves[] = { { "subOn", 0 }, { "subDb", -20 }, { "noiseLevel", 1.5 }, { "hitSource", 2 }, { "hitLevel", 1.2 },
                           { "ampRelMode", 0 }, { "ampRelMs", 1500 }, { "length", 400 } };
    auto all = base;
    for (const auto& m : moves)
    {
        INFO (m.id);
        auto one = base;
        set (one, m.id, m.plain);
        REQUIRE (one[at (m.id)] != base[at (m.id)]);
        CHECK (specText (specFromValues4 (c, one)) == want);
        set (all, m.id, m.plain);
    }
    CHECK (specText (specFromValues4 (c, all)) == want);

    // a live row still does (control)
    auto live = base;
    set (live, "mixBodyDb", -6);
    CHECK (specText (specFromValues4 (c, live)) != want);
}

TEST_CASE ("plugin_mix_parameter_wins_over_curves")
{
    SoundSpec c = v4Curves();
    c.amp = { Dot { 0, 0, 0.2 }, Dot { 10, 0.5, 0.3 }, Dot { 4.5, 0.8, 0 }, Dot { 100, 0.6, -0.2 }, Dot { 299.5, 0.3, 0 },
              Dot { 800, 0.3, 0 } };
    c.ampHold = 5;
    c.release = { SoundSpec::Release::Mode::curve, 50, 0.4 };
    auto v = v4Values();   // attack 4 ms at 0.9, sustain 300 ms at 0.2, release 640 ms
    const SoundSpec s = specFromValues4 (c, v);
    // attack and sustain from the parameters (curves_ said 10 ms at 0.5 and 800 ms at 0.3), the bends from the curves
    REQUIRE (s.amp.size() == 4);
    CHECK (s.amp[0] == Dot { 0, 0, 0.2 });
    CHECK (s.amp[1] == Dot { 4, 0.9, 0.3 });
    // extra dots outside (ta + 1, ts - 1) = (5, 299) are skipped: 4.5 and 299.5 go, 100 stays
    CHECK (s.amp[2] == Dot { 100, 0.6, -0.2 });
    CHECK (s.amp[3] == Dot { 300, 0.2, 0 });
    CHECK (s.ampHold == 3);
    CHECK (s.release == SoundSpec::Release { SoundSpec::Release::Mode::time, 640, 0.4 });
    CHECK (s.length == 310);
    CHECK (c.amp.size() == 6);   // the skipped dots stay in the curves

    // a short sustain: length max(ts + 10, the end of the pitch) (coordinator 2026-12-08: the length never cuts the pitch
    // curve, W3-A): the pitch of legacy808 ends at 200 ms
    set (v, "envSustainMs", 5);
    const SoundSpec shortS = specFromValues4 (c, v);
    CHECK (shortS.amp.size() == 3);
    CHECK (shortS.amp.back() == Dot { 5, 0.2, 0 });
    CHECK (shortS.length == 200);
    // with a pitch that ends early: ts + 10 (fromJson clamps it up to 30, sound_spec.cpp:250)
    SoundSpec shortPitch = c;
    shortPitch.pitch = { Dot { 0, 110, 0 }, Dot { 8, 55, 0 } };
    const SoundSpec shortP = specFromValues4 (shortPitch, v);
    CHECK (shortP.length == 15);
    CHECK (parsed (specText (shortP)).length == 30);

    // a long sustain: length at most 3000
    set (v, "envSustainMs", 3000);
    CHECK (specFromValues4 (c, v).length == 3000);

    // a sustain before the attack (two independent host rows): 1 ms after the attack
    set (v, "envAttackMs", 100);
    set (v, "envSustainMs", 50);
    const SoundSpec crossed = specFromValues4 (c, v);
    REQUIRE (crossed.amp.size() == 3);
    CHECK (crossed.amp[1].t == 100);
    CHECK (crossed.amp[2].t == 101);
}

TEST_CASE ("plugin_mix_old_spec_goes_through_fit_env_and_mix_from_legacy")
{
    SoundSpec old = bd::legacy808();
    old.layer.noise.level = 0.5;
    old.layer.hit.source = SoundSpec::Layer::Hit::Source::click;
    old.layer.hit.level = 0.8;
    old.sub.db = -9;
    REQUIRE (old.env == 0);
    REQUIRE_FALSE (old.mix.present);

    const Spec4 f = fromSpec4 (old);
    const bd::EnvFit fit = bd::fitEnv (old);
    CHECK (f.curves.amp == fit.amp);
    CHECK (f.curves.ampHold == fit.hold);
    CHECK (f.curves.release == fit.release);
    CHECK (f.curves.mix == bd::mixFromLegacy (old));
    CHECK (f.curves.env == 1);
    CHECK (f.curves.length == std::min (3000.0, fit.amp.back().t + 10));
    // the rest is untouched
    CHECK (f.curves.pitch == old.pitch);
    CHECK (f.curves.layer.noise.level == old.layer.noise.level);
    CHECK (f.curves.sub.db == old.sub.db);
    // the values read the new rows back
    CHECK (f.values[at ("envAttackMs")] == static_cast<float> (fit.amp[1].t));
    CHECK (f.values[at ("envSustainMs")] == static_cast<float> (fit.amp.back().t));
    CHECK (f.values[at ("envReleaseMs")] == static_cast<float> (fit.release.ms));
    CHECK (f.values[at ("mixNoiseOn")] == 1.0f);
    CHECK (f.values[at ("mixHitOn")] == 1.0f);

    // with the mark: as it is
    const SoundSpec s4 = specFromValues4 (v4Curves(), v4Values());
    CHECK (specText (fromSpec4 (s4).curves) == specText (s4));
}

// PLAN v3.1 C4: the old factory presets through fromSpec4 sound as before except the start. "Before" = the old processor path
// (specFromValues of valuesFromSpec). Compared before the master (oMain, oSub), from 1 ms on: the 0.5 ms fade-in of the plugin
// path is spread by the decimation filter up to sample 46 at 48 kHz (spec_mix_from_legacy_sounds_as_page_path). The dirt is off
// on both sides: the dirt is scaled by the clean peak, and that peak is the click at sample 0 of the old path (the factory amp
// starts at 1 at 0 ms), so the dirty buffer would move as a whole (the same reason as in test_spec_mix). The old buffer is
// compared up to 10 ms before its end: the new one is 10 ms longer (length = ts + 10), so the render sees a different edge
// there (measured: the first |diff| > 1e-5 is 4.8 ms before the old end, <= 5.8e-4 in the last 2 ms, where the level is ~0).
//
// Measured (48 kHz, semi 0 and 5):
// 1. Everything but the envelope dots (mix from legacy, length ts + 10, hold on the last dot, release time) changes nothing:
//    with the drawn old amp put back into the fitted curves the buffers are equal (|diff| < 1e-4, measured 0).
// 2. The envelope of fitEnv starts at 0 and reaches the old first level at the attack, 0.5 ms (C2: attack >= 0.5 ms, C4: the
//    first dot becomes the attack). So 1..2 ms carries that ramp (measured <= 0.0076), and the first segment [0, T] is re-timed
//    to [0.5, T]: |level diff| <= |g1 - g0| * 0.5 / T (One Shot: 0.2 * 0.5 / 80 = 1.25e-3; measured <= 1.3e-3 from 2 ms on,
//    with the mix dB snapped to the 0.1 dB step). That is <= 0.012 dB on the level.
// Longboat is not a drum for fitEnv's guess rule (its old hold mark, 1700 ms, is after 35 % of 2400 ms): the sustain is that dot
// at 0.5. Its length is max(1710, the end of its pitch curve) = 2400 ms (coordinator 2026-12-08, W3-A: the length never cuts the
// pitch; with 1710 applyLength cut the pitch and reshaped the bend of the cut segment, 70..2400 ms). It is compared up to 70 ms
// here as before (the take after the old hold mark is not what the voice plays; the held sound is test_plugin_legacy_ref).
TEST_CASE ("plugin_mix_factory_presets_through_fit_env_sound_as_before")
{
    REQUIRE (bd::factoryPresets().size() == 7);
    std::size_t drums = 0;
    for (const auto& p : bd::factoryPresets())
    {
        INFO (p.name);
        SoundSpec old = specFromValues (p.spec, valuesFromSpec (p.spec));
        old.dirt.amount = 0;
        const Spec4 f = fromSpec4 (old);
        const SoundSpec s4 = specFromValues4 (f.curves, f.values);
        const bd::LengthResult drawn = bd::applyLength (old, old.length);
        const bool drum = p.name != "Longboat";
        CHECK (s4.ampHold == static_cast<int> (s4.amp.size()) - 1);
        if (drum)
        {
            // drum: the sustain is the last dot of the drawn curve at level 0
            CHECK (s4.amp.back() == Dot { drawn.amp.back().t, 0, 0 });
            ++drums;
        }
        else
        {
            CHECK (s4.amp.back() == Dot { 1700, 0.5, 0 });
            CHECK (drawn.amp.back().t == 2400);
            CHECK (s4.length == 2400);
        }

        SoundSpec oldAmp = f.curves;   // the fitted curves (not snapped to the steps) with the drawn old amp
        oldAmp.amp = drawn.amp;
        oldAmp.ampHold = static_cast<int> (drawn.amp.size()) - 1;

        for (int semi : { 0, 5 })
        {
            INFO ("semi " << semi);
            const bd::PreMaster a = bd::buildPreMaster (old, semi), b = bd::buildPreMaster (s4, semi);
            const std::size_t end = drum ? a.oMain.size() - 480 : 70 * 48;
            const auto upTo = [] (const std::vector<float>& x, std::size_t n) {
                return std::vector<float> (x.begin(), x.begin() + static_cast<std::ptrdiff_t> (std::min (n, x.size())));
            };
            if (drum)
            {
                const bd::PreMaster e = bd::buildPreMaster (oldAmp, semi);
                CHECK (maxDiffFrom (upTo (a.oMain, end), e.oMain, 48) < 1e-4);
                CHECK (maxDiffFrom (upTo (a.oSub, end), e.oSub, 48) < 1e-4);
            }
            const double h = maxDiffFrom (upTo (a.oMain, 96), b.oMain, 48), hs = maxDiffFrom (upTo (a.oSub, 96), b.oSub, 48);
            const double r = maxDiffFrom (upTo (a.oMain, end), b.oMain, 96), rs = maxDiffFrom (upTo (a.oSub, end), b.oSub, 96);
            INFO ("max |diff| 1..2 ms main " << h << " sub " << hs << ", from 2 ms main " << r << " sub " << rs);
            CHECK (h < 1e-2);
            CHECK (hs < 1e-2);
            CHECK (r < 2e-3);
            CHECK (rs < 2e-3);
        }
    }
    CHECK (drums == 6);
}
