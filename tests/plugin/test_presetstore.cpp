// presetstore_: SpecParams (the 73 host values <-> a SoundSpec, the v4 pair since W3-A), toSnapshot / fromSnapshot and the PresetStore (files, import,
// export, put back). Every file test works in its own temp folder (never the user's preset folder) and removes it.
#include <sys/stat.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "core/env_fit.h"
#include "core/json.h"
#include "core/preset.h"
#include "core/sample.h"
#include "core/sound_spec.h"
#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"
#include "plugin/PresetStore.h"
#include "plugin/SpecParams.h"
#include "plugin/StateCodec.h"

using namespace bd::test::plugin_support;
using bd::Preset;
using bd::SoundSpec;
using namespace bd::plugin;

namespace
{
    std::string specText (const SoundSpec& s) { return bd::json::write (bd::toJson (s)); }

    struct TempDir
    {
        juce::File root;
        TempDir()
        {
            root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("zz_presetstore_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
            REQUIRE (root.createDirectory().wasOk());
        }
        ~TempDir() { root.deleteRecursively(); }
        juce::File presets() const { return root.getChildFile ("presets"); }
    };

    std::array<float, kParamCount> rawValues (Processor& p)
    {
        std::array<float, kParamCount> v {};
        for (std::size_t i = 0; i < kParamCount; ++i)
            v[i] = p.apvts.getRawParameterValue (paramDefs()[i].id)->load();
        return v;
    }

    // The raw float of a host parameter carries JUCE's own rounding (0.7 comes as 0.700000048), so two values are the same
    // when they are the same after snapping to the parameter step: what currentSpec, the render and the state codec all use.
    bool sameValue (std::size_t i, float a, float b)
    {
        return snapToStep (paramDefs()[i], static_cast<double> (a)) == snapToStep (paramDefs()[i], static_cast<double> (b));
    }

    state::Snapshot snapshotOf (Processor& p)
    {
        state::Snapshot s;
        s.curves = p.curves();
        const auto v = rawValues (p);
        for (std::size_t i = 0; i < kParamCount; ++i)
            s.values.push_back ({ &paramDefs()[i], static_cast<double> (v[i]) });
        return s;
    }

    // The 8 rows that are registered but no longer reach the sound (PLAN v3.1 C5): the v4 pair does not read them back.
    bool legacyRow (const std::string& id)
    {
        for (const char* l : { "subOn", "subDb", "noiseLevel", "hitSource", "hitLevel", "ampRelMode", "ampRelMs", "length" })
            if (id == l)
                return true;
        return false;
    }

    // Every one of the 73 parameters off its default, own curves, a sample. The curves are in the v4 form (PLAN v3.1 C2: zero
    // dot, attack, an extra dot, the sustain with the mark) and agree with the four env rows, so what plays is what is drawn.
    void makeInteresting (Processor& p)
    {
        setPlain (p, "length", 777);
        setPlain (p, "wave", 2);
        setPlain (p, "subOn", 0);
        setPlain (p, "subDb", -17.3);
        setPlain (p, "subOct", 1);
        setPlain (p, "glideMode", 2);
        setPlain (p, "glideMs", 333);
        setPlain (p, "dirtAmount", 47.7);
        setPlain (p, "dirtChar", 4);
        setPlain (p, "dirtFine", 1);
        setPlain (p, "dirtTone", -0.321);
        setPlain (p, "dirtBite", 0.123);
        setPlain (p, "dirtBias", 0.987);
        setPlain (p, "dirtBreakup", 0.456);
        setPlain (p, "dirtSub", 0.789);
        setPlain (p, "outDb", 2.5);
        setPlain (p, "playStyle", 0);
        setPlain (p, "glideSync", 1);
        setPlain (p, "glideNote", 3);
        setPlain (p, "filterAmount", -0.357);
        setPlain (p, "filterSlope", 1);
        setPlain (p, "filterRes", 0.43);
        setPlain (p, "filterKeepSub", 1);
        setPlain (p, "wideAmount", 0.77);
        setPlain (p, "wideXover", 2750);
        setPlain (p, "wideMonoCheck", 1);
        setPlain (p, "outPush", 0.61);
        setPlain (p, "outMode", 2);
        setPlain (p, "outKnee", 0.82);
        setPlain (p, "outRelease", 215);
        setPlain (p, "outCeiling", -3.4);
        setPlain (p, "ampRelMode", 0);
        setPlain (p, "ampRelMs", 456.7);
        setPlain (p, "noiseLevel", 1.37);
        setPlain (p, "noiseType", 2);
        setPlain (p, "noiseFreq", 5400);
        setPlain (p, "noiseFreqEnd", 880);
        setPlain (p, "noiseSweep", 123);
        setPlain (p, "noiseQ", 2.34);
        setPlain (p, "noiseAttack", 7.7);
        setPlain (p, "noiseHold", 55);
        setPlain (p, "noiseDecay", 240);
        setPlain (p, "hitSource", 2);
        setPlain (p, "hitLevel", 0.93);
        setPlain (p, "hitOffset", 3.3);
        setPlain (p, "hitHp", 410);
        setPlain (p, "clickNoise", 0.21);
        setPlain (p, "clickBlip", 0.84);
        setPlain (p, "clickDecay", 12.5);
        setPlain (p, "clickTone", 7300);
        setPlain (p, "clickPitch", 2600);
        setPlain (p, "hitFollow", 1);
        // the 21 rows of step 4
        setPlain (p, "mixBodyDb", -1.5);
        setPlain (p, "mixBodyOn", 0);
        setPlain (p, "mixHitDb", -3.2);
        setPlain (p, "mixHitOn", 1);
        setPlain (p, "mixSampleDb", -4.4);
        setPlain (p, "mixSampleOn", 1);
        setPlain (p, "mixNoiseDb", 1.5);
        setPlain (p, "mixNoiseOn", 1);
        setPlain (p, "mixSubDb", -9.1);
        setPlain (p, "mixSubOn", 0);
        setPlain (p, "envAttackMs", 150);
        setPlain (p, "envAttackLevel", 0.6);
        setPlain (p, "envSustainMs", 700);
        setPlain (p, "envSustainLevel", 0.3);   // not 0.25: that is the default of step 5, and the test moves every row
        setPlain (p, "envReleaseMs", 456.7);
        setPlain (p, "waveBend", 0.5);
        setPlain (p, "noiseLen", 1);
        setPlain (p, "sampleOffset", 2.5);
        setPlain (p, "sampleHp", 120);
        setPlain (p, "sampleLp", 9000);
        setPlain (p, "hitLp", 6000);
        p.setCurves ({ { 0, 200, -0.4 }, { 80, 90, 0.25 }, { 300, 41, 0 } },
                     { { 0, 0, 0.2 }, { 150, 0.6, -0.5 }, { 400, 0.4, 0.1 }, { 700, 0.3, 0 } }, 3, 0.35);
        p.setLayerSample (bd::makeSample (48000, bd::f32ToB64 ({ 0.1f, -0.2f, 0.3f, -0.4f, 0.5f }), "snap", bd::kMaxSampleFrames));
    }

    // PRESETS.md example (Knock) with non-default filter / wide / clip at the root
    const char* kPage = R"({ "format": "badoom-preset", "version": 1, "name": "Page One",
      "pitch": [{"t":0,"f":240,"c":-0.6},{"t":35,"f":62,"c":-0.3},{"t":120,"f":49,"c":0}],
      "amp":   [{"t":0,"g":1,"c":0},{"t":60,"g":0.85,"c":-0.2},{"t":170,"g":0.25,"c":-0.3},{"t":260,"g":0,"c":0}],
      "length": 260, "wave": "sine",
      "sub":  {"on": false, "db": -6, "octave": 0},
      "dirt": {"amount": 0.18, "character": "ember", "fine": {"bite": 0.9}},
      "glide": {"mode": "off", "ms": 90, "sync": false, "note": "1/16", "bpm": 120},
      "playStyle": "trigger",
      "filter": {"amount": -0.4, "slope": 24, "res": 0.3, "keepSub": true},
      "wide":   {"amount": 0.5, "xover": 2000},
      "clip":   {"push": 0.17, "mode": "both", "knee": 0.5, "release": 80, "ceiling": -1.5},
      "outDb": 0 })";

    Preset pageOne()
    {
        const auto r = bd::parsePresets (kPage, true);
        REQUIRE (r.err.empty());
        REQUIRE (r.presets.size() == 1);
        return r.presets[0];
    }

    // A different sound under a name: the page preset with its first pitch dot moved.
    Preset variant (const std::string& name, double f0 = 250)
    {
        Preset p = pageOne();
        p.name = name;
        p.spec.pitch[0].v = f0;
        return p;
    }

    void writeText (const juce::File& f, const std::string& text)
    {
        REQUIRE (f.getParentDirectory().createDirectory().wasOk());
        std::ofstream o (f.getFullPathName().toStdString(), std::ios::binary);
        o << text;
    }

    // A stored preset reads back as the sound it was, with the two things the page format decides itself: a synced glide time
    // is worked out from the note (at 120 bpm) and the mono check is not in it. Since W3-A both sides are v4 specs (env mark):
    // the values are read back by fromSpec4, the 8 legacy rows are not compared (the sound does not read them), the length
    // is the derived one (ts + 10, PLAN v3.1 C2) on both sides.
    void requireSameSoundAsSaved (const SoundSpec& stored, const SoundSpec& saved)
    {
        CHECK (stored.env == 1);
        CHECK (saved.env == 1);
        const auto a = fromSpec4 (stored).values;
        const auto b = fromSpec4 (saved).values;
        for (std::size_t i = 0; i < kParamCount; ++i)
        {
            const std::string id = paramDefs()[i].id;
            if (legacyRow (id) || id == "glideMs" || id == "wideMonoCheck")
                continue;
            INFO (id);
            CHECK (sameValue (i, a[i], b[i]));
        }
        CHECK (stored.pitch == saved.pitch);
        CHECK (stored.amp == saved.amp);
        CHECK (stored.ampHold == saved.ampHold);
        CHECK (stored.release.c == saved.release.c);
        const auto ja = bd::toJson (stored), jb = bd::toJson (saved);
        REQUIRE (ja.find ("layer") != nullptr);
        REQUIRE (jb.find ("layer") != nullptr);
        CHECK (bd::json::write (*ja.find ("layer")) == bd::json::write (*jb.find ("layer")));
        CHECK (stored.mix == saved.mix);
        CHECK (stored.bend == saved.bend);
        CHECK (stored.release == saved.release);
        CHECK (stored.length == saved.length);
    }

    std::vector<std::string> names (const PresetListing& l)
    {
        std::vector<std::string> n;
        for (const auto& e : l.entries)
            n.push_back (e.preset.name);
        return n;
    }

    std::size_t userCount (const PresetListing& l)
    {
        std::size_t n = 0;
        for (const auto& e : l.entries)
            n += e.factory ? 0 : 1;
        return n;
    }

    // What the store may have left next to its files: nothing but badoom-*.json.
    void requireOnlyPresetFiles (const juce::File& dir)
    {
        for (const auto& f : dir.findChildFiles (juce::File::findFilesAndDirectories, false))
        {
            INFO (f.getFileName().toStdString());
            CHECK (f.getFileName().startsWith ("badoom-"));
            CHECK (f.getFileName().endsWith (".json"));
        }
    }
}

// ---- SpecParams -----------------------------------------------------------------------------------------------------

// Since W3-A (PLAN v3.1 C5) the processor plays specFromValues4 and fromSpec4 reads its values back. The 8 legacy rows are not
// read back from a sound (they do not reach it); every other row is.
TEST_CASE_METHOD (PluginTestFixture, "presetstore_values_from_spec_inverts_current_spec_of_the_factory_sound")
{
    auto p = makeProcessor();
    const auto raw = rawValues (*p);
    const auto spec = p->currentSpec();
    const Spec4 back = fromSpec4 (spec);
    for (std::size_t i = 0; i < kParamCount; ++i)
    {
        INFO (paramDefs()[i].id);
        if (! legacyRow (paramDefs()[i].id))
            CHECK (sameValue (i, back.values[i], raw[i]));
    }
    CHECK (specText (specFromValues4 (p->curves(), raw)) == specText (spec));
    CHECK (specText (specFromValues4 (back.curves, back.values)) == specText (spec));
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_values_from_spec_inverts_current_spec_of_an_interesting_sound_all_73")
{
    // was "..._all_52" (steps 1-3): since W3-A the 21 rows of step 4 are moved too and read back by fromSpec4
    auto p = makeProcessor();
    makeInteresting (*p);
    const auto raw = rawValues (*p);
    std::size_t moved = 0;
    for (std::size_t i = 0; i < kParamCount; ++i)
        moved += raw[i] != static_cast<float> (paramDefs()[i].def) ? 1 : 0;
    CHECK (moved == kParamCount);   // the test touches every one of the 73

    const auto spec = p->currentSpec();
    const Spec4 back = fromSpec4 (spec);
    for (std::size_t i = 0; i < kParamCount; ++i)
    {
        INFO (paramDefs()[i].id << " raw " << raw[i] << " back " << back.values[i]);
        if (! legacyRow (paramDefs()[i].id))
            CHECK (sameValue (i, back.values[i], raw[i]));
    }
    // the other way: the same text as currentSpec (sample, extra dots and shapes come from the curves)
    CHECK (specText (specFromValues4 (p->curves(), raw)) == specText (spec));
    CHECK (specText (specFromValues4 (p->curves(), back.values)) == specText (spec));
    CHECK (specText (specFromValues4 (back.curves, back.values)) == specText (spec));
    CHECK (spec.layer.hit.sample != nullptr);
    CHECK (spec.ampHold == 3);
    CHECK (spec.amp == p->curves().amp);   // drawn = heard: the curves agree with the env rows
}

TEST_CASE ("presetstore_values_from_spec_fine_rules_and_choices")
{
    const auto at = [] (const std::array<float, kParamCount>& v, const char* id) {
        return v[static_cast<std::size_t> (findParam (id) - paramDefs().data())];
    };
    SoundSpec s = bd::factory808();

    // no fine: off, the five are the character's defaults (fist here)
    s.dirt.character = bd::dirt::Character::Fist;
    const auto& def = bd::dirt::characterDef (bd::dirt::Character::Fist).def;
    auto v = valuesFromSpec (s);
    CHECK (at (v, "dirtFine") == 0.0f);
    CHECK (at (v, "dirtBite") == Catch::Approx (def.bite).margin (1e-3));
    CHECK (at (v, "dirtTone") == Catch::Approx (def.tone).margin (1e-3));
    CHECK (at (v, "dirtChar") == 1.0f);

    // a partial fine: on, the missing ones are the character's defaults
    bd::DirtFineSpec f;
    f.bite = 0.9;
    s.dirt.fine = f;
    v = valuesFromSpec (s);
    CHECK (at (v, "dirtFine") == 1.0f);
    CHECK (at (v, "dirtBite") == Catch::Approx (0.9).margin (1e-6));
    CHECK (at (v, "dirtBias") == Catch::Approx (def.bias).margin (1e-3));
    CHECK (at (v, "dirtSub") == Catch::Approx (def.sub).margin (1e-3));

    // an empty fine object counts as no fine
    s.dirt.fine = bd::DirtFineSpec {};
    CHECK (at (valuesFromSpec (s), "dirtFine") == 0.0f);

    // dirt amount x100, sub octave index, release mode, slope, glide note, play style
    s.dirt.amount = 0.18;
    s.sub.octave = -2;
    s.release.mode = SoundSpec::Release::Mode::time;
    s.master.filter.slope = 24;
    s.glide.note = 4;
    s.playStyle = bd::PlayStyle::trigger;
    v = valuesFromSpec (s);
    CHECK (at (v, "dirtAmount") == Catch::Approx (18.0).margin (1e-4));
    CHECK (at (v, "subOct") == 2.0f);
    CHECK (at (v, "ampRelMode") == 1.0f);
    CHECK (at (v, "filterSlope") == 1.0f);
    CHECK (at (v, "glideNote") == 4.0f);
    CHECK (at (v, "playStyle") == 0.0f);

    // a spec from the outside is clamped to the ranges
    s.length = 99999;
    s.outDb = -90;
    v = valuesFromSpec (s);
    CHECK (at (v, "length") == 3000.0f);
    CHECK (at (v, "outDb") == -24.0f);
}

// ---- toSnapshot / fromSnapshot ----------------------------------------------------------------------------------------

TEST_CASE_METHOD (PluginTestFixture, "presetstore_every_factory_preset_keeps_its_sound_through_a_snapshot")
{
    auto p = makeProcessor();
    const auto current = snapshotOf (*p);
    const auto& factory = bd::factoryPresets();
    REQUIRE (factory.size() == 7);
    // (a value is snapped to its step on the way, 0.35 -> 0.35000000000000003: 1 ulp, so the doubles compare with a margin)
    for (std::size_t fi = 0; fi < factory.size(); ++fi)
    {
        const Preset& f = factory[fi];
        INFO (f.name);
        const auto snap = toSnapshot (f, current);
        REQUIRE (snap.values.size() == kParamCount);
        const Preset back = fromSnapshot (f.name, snap);
        const SoundSpec& a = f.spec;
        const SoundSpec& b = back.spec;
        // PLAN v3.1 C4 (W3-A): a factory preset has no env mark, so it is moved to v4 on load (fitEnv over its curve, the mix
        // as it sounded, release by time); what comes back is that v4 form. That it sounds as before but the start is
        // plugin_mix_factory_presets_through_fit_env_sound_as_before.
        // Step 5 (three nodes): then the envelope is cut to attack, hold, release (envFit3); Start 808 takes the envelope of a
        // fresh plugin (defaultSpec4).
        Spec4 want = fromSpec4 (a);
        if (fi == 0)
        {
            const SoundSpec d = defaultSpec4();
            want.curves.amp = d.amp;
            want.curves.ampHold = d.ampHold;
            want.curves.release = d.release;
            want.curves.length = d.length;
        }
        else
            bd::envFit3 (want.curves);
        CHECK (back.name == f.name);
        CHECK (b.amp.size() == 3);
        CHECK (b.ampHold == 2);
        CHECK (b.release.pts.empty());
        CHECK (a.pitch == b.pitch);
        CHECK (b.env == 1);
        CHECK (b.amp == want.curves.amp);
        CHECK (b.length == want.curves.length);
        // the mix lanes as it sounded, the dB snapped to the 0.1 dB step of the rows
        const auto sameLane = [] (const SoundSpec::Mix::Lane& x, const SoundSpec::Mix::Lane& y) {
            return x.on == y.on && std::abs (x.db - y.db) <= 0.05 + 1e-9;
        };
        CHECK (b.mix.present);
        CHECK (sameLane (b.mix.body, want.curves.mix.body));
        CHECK (sameLane (b.mix.hit, want.curves.mix.hit));
        CHECK (sameLane (b.mix.sample, want.curves.mix.sample));
        CHECK (sameLane (b.mix.noise, want.curves.mix.noise));
        CHECK (sameLane (b.mix.sub, want.curves.mix.sub));
        CHECK (a.wave == b.wave);
        CHECK (a.sub.on == b.sub.on);
        CHECK (a.sub.db == b.sub.db);
        CHECK (a.sub.octave == b.sub.octave);
        CHECK (a.dirt.amount == Catch::Approx (b.dirt.amount).margin (1e-9));
        CHECK (a.dirt.character == b.dirt.character);
        CHECK (a.glide.mode == b.glide.mode);
        CHECK (a.glide.ms == b.glide.ms);
        CHECK (a.glide.sync == b.glide.sync);
        CHECK (a.glide.note == b.glide.note);
        CHECK (a.playStyle == b.playStyle);
        CHECK (a.outDb == b.outDb);
        CHECK (a.master.filter.amount == Catch::Approx (b.master.filter.amount).margin (1e-9));
        CHECK (a.master.filter.slope == b.master.filter.slope);
        CHECK (a.master.filter.res == Catch::Approx (b.master.filter.res).margin (1e-9));
        CHECK (a.master.filter.keepSub == b.master.filter.keepSub);
        CHECK (a.master.wide.amount == Catch::Approx (b.master.wide.amount).margin (1e-9));
        CHECK (a.master.wide.xover == Catch::Approx (b.master.wide.xover).margin (1e-9));
        CHECK (a.master.out.push == Catch::Approx (b.master.out.push).margin (1e-9));
        CHECK (a.master.out.mode == b.master.out.mode);
        CHECK (a.master.out.knee == Catch::Approx (b.master.out.knee).margin (1e-9));
        CHECK (a.master.out.release == Catch::Approx (b.master.out.release).margin (1e-9));
        CHECK (a.master.out.ceiling == Catch::Approx (b.master.out.ceiling).margin (1e-9));
        CHECK (b.release.mode == SoundSpec::Release::Mode::time);
        CHECK (b.release.ms == want.curves.release.ms);
        CHECK (a.layer.noise.level == b.layer.noise.level);
        CHECK (a.layer.hit.source == b.layer.hit.source);
        CHECK (b.layer.hit.sample == nullptr);
        // the snapshot is a good state: it encodes and decodes
        const std::string bytes = state::encode (snap);
        state::Snapshot dec;
        CHECK (state::decode (bytes.data(), bytes.size(), dec));
        CHECK (dec.values.size() == kParamCount);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_start_808_from_the_list_is_the_fresh_plugin_envelope")
{
    auto p = makeProcessor();
    const auto snap = toSnapshot (bd::factoryPresets()[0], snapshotOf (*p));
    const SoundSpec d = defaultSpec4();
    REQUIRE (snap.curves.amp.size() == 3);
    CHECK (snap.curves.amp == d.amp);
    CHECK (snap.curves.ampHold == 2);
    CHECK (snap.curves.release.ms == d.release.ms);
    CHECK (snap.curves.release.c == d.release.c);
    CHECK (snap.curves.release.pts.empty());
    const Preset back = fromSnapshot ("Start 808", snap);
    CHECK (back.spec.amp == d.amp);
    CHECK (back.spec.release.ms == 500.0);
    // the host rows are those of a fresh plugin
    for (const char* id : { "envAttackMs", "envAttackLevel", "envSustainMs", "envSustainLevel", "envReleaseMs" })
        for (const auto& v : snap.values)
            if (std::string_view (v.def->id) == id)
            {
                INFO (id);
                CHECK (getPlain (*p, id) == Catch::Approx (v.plain).margin (1e-6));
            }
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_user_preset_keeps_its_extra_points_and_a_long_release")
{
    auto p = makeProcessor();
    // a user preset (env mark 1): attack, 2 extra dots on the fall, hold; a release of 3500 ms with 2 points
    Preset u;
    u.name = "My Long Tail";
    u.spec = fromSpec4 (bd::factoryPresets()[1].spec).curves;
    u.spec.amp = { bd::Dot { 0, 0, 0 }, bd::Dot { 2, 1, -0.3 }, bd::Dot { 40, 0.7, 0.1 }, bd::Dot { 120, 0.4, -0.2 }, bd::Dot { 600, 0.2, 0 } };
    u.spec.ampHold = 4;
    u.spec.release.mode = SoundSpec::Release::Mode::time;
    u.spec.release.ms = 3500;
    u.spec.release.c = -0.35;
    u.spec.release.pts = { bd::RelPt { 0.25, 0.7, 0.1 }, bd::RelPt { 0.6, 0.3, -0.4 } };
    u.spec.env = 1;

    // through the text (the file of a user preset) and back
    const auto parsed = bd::parsePresets (bd::presetToJson (u), true);
    REQUIRE (parsed.err.empty());
    REQUIRE (parsed.presets.size() == 1);
    CHECK (parsed.presets[0].spec.release.ms == 3500);
    CHECK (parsed.presets[0].spec.release.pts == u.spec.release.pts);

    const auto snap = toSnapshot (parsed.presets[0], snapshotOf (*p));
    CHECK (snap.curves.amp.size() == 5);
    CHECK (snap.curves.ampHold == 4);
    CHECK (snap.curves.release.pts == u.spec.release.pts);
    const Preset back = fromSnapshot (u.name, snap);
    CHECK (back.spec.amp.size() == 5);
    CHECK (back.spec.amp[2].t == 40);
    CHECK (back.spec.amp[3].t == 120);
    CHECK (back.spec.release.ms == 3500);
    CHECK (back.spec.release.c == -0.35);
    CHECK (back.spec.release.pts == u.spec.release.pts);
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_page_preset_with_root_filter_wide_clip_keeps_them")
{
    auto p = makeProcessor();
    const Preset page = pageOne();
    const auto snap = toSnapshot (page, snapshotOf (*p));
    const SoundSpec s = fromSnapshot ("x", snap).spec;
    CHECK (s.master.filter.amount == Catch::Approx (-0.4).margin (1e-9));
    CHECK (s.master.filter.slope == 24);
    CHECK (s.master.filter.res == Catch::Approx (0.3).margin (1e-9));
    CHECK (s.master.filter.keepSub);
    CHECK (s.master.wide.amount == Catch::Approx (0.5).margin (1e-9));
    CHECK (s.master.wide.xover == 2000.0);
    CHECK (s.master.out.push == Catch::Approx (0.17).margin (1e-9));
    CHECK (s.master.out.mode == bd::master::MasterSettings::Mode::both);
    CHECK (s.master.out.knee == Catch::Approx (0.5).margin (1e-9));
    CHECK (s.master.out.release == 80.0);
    CHECK (s.master.out.ceiling == Catch::Approx (-1.5).margin (1e-9));
    // a partial fine: bite 0.9 stays, the rest are the character's (ember)
    CHECK (s.dirt.fine.has_value());
    CHECK (*s.dirt.fine->bite == Catch::Approx (0.9).margin (1e-9));
    CHECK (*s.dirt.fine->tone == Catch::Approx (bd::dirt::characterDef (bd::dirt::Character::Ember).def.tone).margin (1e-3));
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_legacy_rules_release_layer_mono_check_out_db")
{
    auto p = makeProcessor();
    makeInteresting (*p);   // everything set: release time-like values, layer on, a sample, mono check on, outDb 2.5
    auto cur = snapshotOf (*p);
    cur.ui.has = true;
    cur.ui.w = 1300;
    cur.ui.h = 812;
    cur.ui.snap = true;

    // page preset: no release, no layer, no hold, outDb 0. Since W3-A (PLAN v3.1 C4) it is moved to v4 by fromSpec4: the
    // legacy rules first (no release = Curve 100 ms, c -0.3; no layer = noise 0, hit off), then fitEnv: release by time 100 ms
    // with cr -0.3, the mark on the sustain, the layer lanes of the mix off.
    const Preset page = pageOne();
    const auto snap = toSnapshot (page, cur);
    const auto valueOf = [&] (const char* id) {
        for (const auto& v : snap.values)
            if (std::string (v.def->id) == id)
                return v.plain;
        FAIL (id);
        return 0.0;
    };
    CHECK (valueOf ("envReleaseMs") == 100.0);
    CHECK (snap.curves.release.mode == SoundSpec::Release::Mode::time);
    CHECK (snap.curves.ampHold == static_cast<int> (snap.curves.amp.size()) - 1);
    CHECK (snap.curves.release.c == Catch::Approx (-0.3).margin (1e-12));
    CHECK (valueOf ("noiseLevel") == 0.0);
    CHECK (valueOf ("hitSource") == 0.0);           // off
    CHECK (valueOf ("mixNoiseOn") == 0.0);
    CHECK (valueOf ("mixHitOn") == 0.0);
    CHECK (valueOf ("mixSampleOn") == 0.0);
    CHECK (snap.curves.layer.hit.sample == nullptr);
    CHECK (valueOf ("hitFollow") == 0.0);
    CHECK (valueOf ("wideMonoCheck") == 1.0);       // from current
    CHECK (valueOf ("outDb") == 0.0);               // the preset's
    CHECK (snap.ui.has);
    CHECK (snap.ui.w == 1300);
    CHECK (snap.ui.snap);

    // current without values: the defaults, mono check off
    const auto bare = toSnapshot (page, state::Snapshot {});
    for (const auto& v : bare.values)
        if (std::string (v.def->id) == "wideMonoCheck")
            CHECK (v.plain == 0.0);
    CHECK_FALSE (bare.ui.has);

    // a preset that has a release, a layer and a sample keeps them (saved by the plugin)
    Preset mine = fromSnapshot ("Mine", cur);
    const auto text = bd::presetToJson (mine);
    const auto back = bd::parsePresets (text, true);
    REQUIRE (back.err.empty());
    const auto snap2 = toSnapshot (back.presets[0], state::Snapshot {});
    CHECK (snap2.curves.ampHold == 3);   // the v4 sustain (W3-A)
    CHECK (snap2.curves.release.c == Catch::Approx (0.35).margin (1e-9));
    CHECK (snap2.curves.layer.hit.sample != nullptr);
    const auto round = fromSnapshot ("Mine", snap2);
    CHECK (round.spec.mix.noise == SoundSpec::Mix::Lane { 1.5, true });   // the noise lane (noiseLevel is legacy since W3-A)
    CHECK (round.spec.release.mode == SoundSpec::Release::Mode::time);
    CHECK (round.spec.release.ms == Catch::Approx (456.7).margin (1e-9));
}

// ---- PresetStore ----------------------------------------------------------------------------------------------------

TEST_CASE ("presetstore_slug_is_safe")
{
    CHECK (PresetStore::slug ("Hello World") == "hello-world");
    CHECK (PresetStore::slug ("  --Kick!! 808--  ") == "kick-808");
    CHECK (PresetStore::slug ("../x") == "x");
    CHECK (PresetStore::slug ("/a") == "a");
    CHECK (PresetStore::slug (".hidden") == "hidden");
    CHECK (PresetStore::slug ("a/b\\c:d") == "a-b-c-d");
    CHECK (PresetStore::slug ("") == "preset");
    CHECK (PresetStore::slug ("...") == "preset");
    CHECK (PresetStore::slug ("\xD0\x91\xD0\xB0\xD1\x81") == "preset");
    CHECK (PresetStore::slug (std::string (100, 'a')).size() == 40);
    CHECK (PresetStore::exportFileName ("Start 808") == "badoom-start-808.json");
    CHECK (std::string (PresetStore::kBankFileName) == "badoom-presets.json");
}

TEST_CASE ("presetstore_default_directory_is_the_application_support_badoom_presets_folder")
{
    const auto d = PresetStore::defaultDirectory();
    CHECK (d.getFileName() == "Presets");
    CHECK (d.getParentDirectory().getFileName() == "Badoom");
    CHECK (d.getParentDirectory().getParentDirectory() == juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory));
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_save_list_rename_remove_put_back_round_trip")
{
    TempDir t;
    PresetStore store (t.presets());
    auto p = makeProcessor();
    makeInteresting (*p);
    const auto snap = snapshotOf (*p);

    // a missing folder: the 7 factory presets, no warning, nothing made
    auto l = store.list();
    CHECK (l.entries.size() == 7);
    CHECK (l.warnings.empty());
    CHECK_FALSE (t.presets().exists());
    for (const auto& e : l.entries)
        CHECK (e.factory);

    // save (the folder is made on the first save)
    auto r = store.save ("Zeta", snap, false);
    INFO (r.message);
    CHECK (r.ok);
    CHECK (r.name == "Zeta");
    CHECK (t.presets().isDirectory());
    CHECK (t.presets().getChildFile ("badoom-zeta.json").existsAsFile());
    CHECK (store.save ("alpha", snap, false).ok);
    CHECK (store.save ("Beta", snap, false).ok);
    l = store.list();
    CHECK (l.warnings.empty());
    REQUIRE (l.entries.size() == 10);
    // factory first (page order), then the user's sorted, case ignored
    for (std::size_t i = 0; i < 7; ++i)
    {
        CHECK (l.entries[i].factory);
        CHECK (l.entries[i].preset.name == bd::factoryPresets()[i].name);
    }
    CHECK (names (l)[7] == "alpha");
    CHECK (names (l)[8] == "Beta");
    CHECK (names (l)[9] == "Zeta");

    // what is stored is the sound of the snapshot, the sample included
    const auto& z = l.entries[9];
    CHECK_FALSE (z.factory);
    CHECK (z.file == t.presets().getChildFile ("badoom-zeta.json"));
    requireSameSoundAsSaved (z.preset.spec, specFromValues4 (snap.curves, rawValues (*p)));
    CHECK (z.preset.spec.layer.hit.sample != nullptr);
    CHECK (z.preset.spec.layer.hit.sample->b64 == snap.curves.layer.hit.sample->b64);

    // rename (file moves to the new slug)
    r = store.rename ("Zeta", "Gamma");
    INFO (r.message);
    CHECK (r.ok);
    CHECK_FALSE (t.presets().getChildFile ("badoom-zeta.json").exists());
    CHECK (t.presets().getChildFile ("badoom-gamma.json").existsAsFile());
    CHECK (names (store.list())[9] == "Gamma");
    // letter case of its own name is fine, a taken name is not, a factory name is not
    CHECK (store.rename ("Gamma", "GAMMA").ok);
    CHECK (names (store.list())[9] == "GAMMA");
    CHECK_FALSE (store.rename ("GAMMA", "beta").ok);
    CHECK_FALSE (store.rename ("GAMMA", "start 808").ok);
    CHECK_FALSE (store.rename ("GAMMA", "  ").ok);
    CHECK_FALSE (store.rename ("Start 808", "Mine").ok);   // factory is not renamable
    CHECK_FALSE (store.rename ("nope", "Mine").ok);

    // remove + put back
    CHECK_FALSE (store.canPutBack());
    r = store.remove ("Beta");
    CHECK (r.ok);
    CHECK (store.canPutBack());
    CHECK (userCount (store.list()) == 2);
    CHECK_FALSE (store.remove ("Beta").ok);
    CHECK_FALSE (store.remove ("Start 808").ok);
    CHECK (userCount (store.list()) == 2);
    r = store.putBack();
    INFO (r.message);
    CHECK (r.ok);
    CHECK (r.name == "Beta");
    CHECK_FALSE (store.canPutBack());
    CHECK (userCount (store.list()) == 3);
    CHECK_FALSE (store.putBack().ok);

    // put back when its name is taken now: name 2; only the last removed one is kept
    CHECK (store.remove ("alpha").ok);
    CHECK (store.save ("alpha", snap, false).ok);
    CHECK (store.remove ("Beta").ok);
    r = store.putBack();
    CHECK (r.ok);
    CHECK (r.name == "Beta");
    CHECK (store.remove ("alpha").ok);
    CHECK (store.save ("alpha", snap, false).ok);
    CHECK (store.remove ("Beta").ok);
    CHECK (store.save ("Beta", snap, false).ok);
    r = store.putBack();
    CHECK (r.ok);
    CHECK (r.name == "Beta 2");

    requireOnlyPresetFiles (t.presets());
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_name_collisions")
{
    TempDir t;
    PresetStore store (t.presets());
    auto p = makeProcessor();
    const auto snap = snapshotOf (*p);

    CHECK_FALSE (store.save ("", snap, false).ok);
    CHECK_FALSE (store.save ("  \t ", snap, false).ok);
    auto r = store.save ("Start 808", snap, false);
    CHECK_FALSE (r.ok);
    CHECK_FALSE (r.taken);
    CHECK_FALSE (store.save ("start 808", snap, true).ok);   // replace does not open a factory preset
    CHECK_FALSE (t.presets().exists());

    CHECK (store.save ("Kick", snap, false).ok);
    r = store.save ("kick", snap, false);                    // case ignored
    CHECK_FALSE (r.ok);
    CHECK (r.taken);
    CHECK (r.name == "Kick");
    CHECK (userCount (store.list()) == 1);

    // replace writes over the same file
    auto q = makeProcessor();
    makeInteresting (*q);
    r = store.save ("kick", snapshotOf (*q), true);
    INFO (r.message);
    CHECK (r.ok);
    CHECK (r.name == "kick");
    const auto l = store.list();
    CHECK (userCount (l) == 1);
    CHECK (l.entries.back().preset.spec.length == 710.0);   // v4 (W3-A, PLAN v3.1 C2): sustain 700 + 10 ms
    CHECK (t.presets().findChildFiles (juce::File::findFiles, false, "*").size() == 1);

    // two names with the same slug: two files
    CHECK (store.save ("A B", snap, false).ok);
    CHECK (store.save ("a-b", snap, false).ok);
    CHECK (t.presets().getChildFile ("badoom-a-b.json").existsAsFile());
    CHECK (t.presets().getChildFile ("badoom-a-b-2.json").existsAsFile());
    CHECK (userCount (store.list()) == 3);
    CHECK (store.remove ("A B").ok);
    CHECK (store.list().warnings.empty());
    CHECK (store.save ("A  B", snap, false).ok);   // the name is cleaned: "A B"
    CHECK (userCount (store.list()) == 3);

    // a name is cut to 32 characters
    r = store.save (std::string (60, 'x'), snap, false);
    CHECK (r.ok);
    CHECK (r.name.size() == 32);
    requireOnlyPresetFiles (t.presets());
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_path_traversal_names_stay_inside_the_folder")
{
    TempDir t;
    const juce::File base = t.root.getChildFile ("base");
    PresetStore store (base.getChildFile ("presets"));
    auto p = makeProcessor();
    const auto snap = snapshotOf (*p);

    const juce::File out = t.root.getChildFile ("out");
    REQUIRE (out.createDirectory().wasOk());
    for (const char* n : { "../x", "/a", ".hidden", "..", "a/../../b", "../../etc/passwd", "~/x", "C:\\evil" })
    {
        INFO (n);
        CHECK (store.save (n, snap, false).ok);
        CHECK (store.exportOne (n, out).ok);
    }
    CHECK (PresetStore::exportFileName ("../x") == "badoom-x.json");
    // nothing outside the presets folder and the export folder
    CHECK (base.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 1);
    CHECK (t.root.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 2);   // base, out
    requireOnlyPresetFiles (base.getChildFile ("presets"));
    requireOnlyPresetFiles (out);
    CHECK (userCount (store.list()) == 8);
    CHECK (store.list().warnings.empty());
    CHECK (store.rename ("../x", "/a2").ok);
    CHECK (store.remove ("/a2").ok);
    CHECK (base.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 1);
    requireOnlyPresetFiles (base.getChildFile ("presets"));
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_bad_files_are_warnings_and_never_throw")
{
    TempDir t;
    PresetStore store (t.presets());
    auto p = makeProcessor();
    CHECK (store.save ("Good", snapshotOf (*p), false).ok);

    writeText (t.presets().getChildFile ("badoom-garbage.json"), "this is not json {{{");
    writeText (t.presets().getChildFile ("badoom-empty.json"), "");
    writeText (t.presets().getChildFile ("badoom-binary.json"), std::string ("\x00\xff\xfe\x01", 4));
    writeText (t.presets().getChildFile ("badoom-wrong.json"), R"({"format":"other","version":1})");
    writeText (t.presets().getChildFile ("notmine.txt"), "x");
    writeText (t.presets().getChildFile ("other.json"), "{}");
    // a file of 2 presets is not a single preset file
    {
        std::vector<Preset> two { variant ("Two A"), variant ("Two B", 260) };
        writeText (t.presets().getChildFile ("badoom-two.json"), bd::bankToJson (two));
    }
    // the same name as a factory preset
    {
        Preset f = bd::factoryPresets()[0];
        writeText (t.presets().getChildFile ("badoom-fake.json"), bd::presetToJson (f));
    }
    // a file that cannot be read (no permission)
    const juce::File locked = t.presets().getChildFile ("badoom-locked.json");
    writeText (locked, bd::presetToJson (variant ("Locked")));
    struct Unlock
    {
        juce::File f;
        ~Unlock() { ::chmod (f.getFullPathName().toRawUTF8(), 0600); }   // before the folder is removed
    } unlock { locked };
    ::chmod (locked.getFullPathName().toRawUTF8(), 0);

    PresetListing l;
    REQUIRE_NOTHROW (l = store.list());
    CHECK (userCount (l) == 1);
    CHECK (names (l).back() == "Good");
    CHECK (l.warnings.size() >= 7);
    for (const auto& w : l.warnings)
        CHECK (w.find ("badoom-") == 0);
    // the store still works around them
    CHECK (store.save ("Fine", snapshotOf (*p), false).ok);
    CHECK (store.remove ("Good").ok);
    CHECK (userCount (store.list()) == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_a_file_over_16_mib_is_refused")
{
    TempDir t;
    PresetStore store (t.presets());
    const juce::File big = t.presets().getChildFile ("badoom-big.json");
    REQUIRE (t.presets().createDirectory().wasOk());
    {
        std::string text = bd::presetToJson (variant ("Big"));
        text.append (bd::kMaxPresetBytes + 1 - text.size(), ' ');   // exactly kMaxPresetBytes + 1 bytes
        writeText (big, text);
    }
    REQUIRE (big.getSize() == static_cast<juce::int64> (bd::kMaxPresetBytes + 1));
    const auto l = store.list();
    CHECK (userCount (l) == 0);
    REQUIRE (l.warnings.size() == 1);
    CHECK (l.warnings[0].find ("badoom-big.json") == 0);
    CHECK (l.warnings[0].find ("too big") != std::string::npos);

    const auto r = store.importFile (big);
    CHECK_FALSE (r.ok);
    CHECK (r.message.find ("too big") != std::string::npos);
    CHECK (userCount (store.list()) == 0);

    // one byte less and the same text is read
    {
        std::string text = bd::presetToJson (variant ("Big"));
        text.append (bd::kMaxPresetBytes - text.size(), ' ');
        writeText (big, text);
    }
    const auto ok = store.list();
    CHECK (userCount (ok) == 1);
    CHECK (ok.warnings.empty());
    CHECK (store.importFile (big).same == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_import_stops_when_asked")
{
    TempDir t;
    PresetStore store (t.presets());
    const juce::File in = t.root.getChildFile ("in");
    REQUIRE (in.createDirectory().wasOk());
    std::vector<Preset> bank { variant ("S1", 510), variant ("S2", 520), variant ("S3", 530) };
    writeText (in.getChildFile ("bank.json"), bd::bankToJson (bank));

    store.setStop (true);
    auto r = store.importFile (in.getChildFile ("bank.json"));
    CHECK_FALSE (r.ok);
    CHECK (r.added == 0);
    CHECK (r.message.find ("stopped") != std::string::npos);
    CHECK (userCount (store.list()) == 0);

    store.setStop (false);   // the flag does not stay: the next import runs to the end
    r = store.importFile (in.getChildFile ("bank.json"));
    CHECK (r.ok);
    CHECK (r.added == 3);
    CHECK (userCount (store.list()) == 3);
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_import_single_and_bank_name_rules")
{
    TempDir t;
    PresetStore store (t.presets());
    const juce::File in = t.root.getChildFile ("in");
    REQUIRE (in.createDirectory().wasOk());

    // one new preset: added, and it comes back to load
    writeText (in.getChildFile ("one.json"), bd::presetToJson (variant ("Imp")));
    auto r = store.importFile (in.getChildFile ("one.json"));
    INFO (r.message);
    CHECK (r.ok);
    CHECK (r.added == 1);
    REQUIRE (r.toLoad.has_value());
    CHECK (r.toLoad->name == "Imp");
    CHECK (userCount (store.list()) == 1);

    // the same sound, same name: not added again, still returned to load
    r = store.importFile (in.getChildFile ("one.json"));
    CHECK (r.ok);
    CHECK (r.added == 0);
    CHECK (r.same == 1);
    REQUIRE (r.toLoad.has_value());
    CHECK (r.toLoad->name == "Imp");
    CHECK (userCount (store.list()) == 1);

    // another sound under the same name: name 2, then name 3
    writeText (in.getChildFile ("two.json"), bd::presetToJson (variant ("imp", 300)));
    r = store.importFile (in.getChildFile ("two.json"));
    CHECK (r.added == 1);
    REQUIRE (r.toLoad.has_value());
    CHECK (r.toLoad->name == "imp 2");
    writeText (in.getChildFile ("three.json"), bd::presetToJson (variant ("Imp", 310)));
    r = store.importFile (in.getChildFile ("three.json"));
    CHECK (r.toLoad->name == "Imp 3");
    CHECK (userCount (store.list()) == 3);

    // a factory name with another sound: name 2; with the factory sound itself: the same
    Preset f = bd::factoryPresets()[1];
    f.spec.length = 100;
    writeText (in.getChildFile ("f.json"), bd::presetToJson (f));
    r = store.importFile (in.getChildFile ("f.json"));
    CHECK (r.added == 1);
    CHECK (r.toLoad->name == f.name + " 2");
    writeText (in.getChildFile ("f0.json"), bd::presetToJson (bd::factoryPresets()[1]));
    r = store.importFile (in.getChildFile ("f0.json"));
    CHECK (r.added == 0);
    CHECK (r.same == 1);
    REQUIRE (r.toLoad.has_value());
    CHECK (r.toLoad->name == bd::factoryPresets()[1].name);
    CHECK (userCount (store.list()) == 4);

    // a bank fills the list and loads nothing; a name twice in it gets name 2; the name is cut to 32 with its tag
    const std::string long32 (32, 'q');
    std::vector<Preset> bank { variant ("B1", 410), variant ("B1", 420), variant ("B1", 410), variant (long32, 430), variant (long32, 440) };
    writeText (in.getChildFile ("bank.json"), bd::bankToJson (bank));
    r = store.importFile (in.getChildFile ("bank.json"));
    INFO (r.message);
    CHECK (r.ok);
    CHECK (r.added == 4);
    CHECK (r.same == 1);
    CHECK_FALSE (r.toLoad.has_value());
    const auto l = store.list();
    CHECK (userCount (l) == 8);
    bool tagged = false;
    for (const auto& n : names (l))
    {
        CHECK (n.size() <= 32);
        tagged = tagged || n == std::string (30, 'q') + " 2";
    }
    CHECK (tagged);
    CHECK (l.warnings.empty());

    // a bank with one bad preset changes nothing; garbage changes nothing; a missing file
    const std::size_t before = userCount (store.list());
    writeText (in.getChildFile ("bad.json"), R"({"format":"badoom-presets","version":1,"presets":[{"format":"badoom-preset","version":1,"name":"X"}]})");
    r = store.importFile (in.getChildFile ("bad.json"));
    CHECK_FALSE (r.ok);
    CHECK (r.message.find ("nothing changed") != std::string::npos);
    writeText (in.getChildFile ("junk.json"), "hello");
    CHECK_FALSE (store.importFile (in.getChildFile ("junk.json")).ok);
    CHECK_FALSE (store.importFile (in.getChildFile ("missing.json")).ok);
    CHECK (userCount (store.list()) == before);
    requireOnlyPresetFiles (t.presets());
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_export_one_and_all_round_trip")
{
    TempDir t;
    PresetStore store (t.presets());
    const juce::File out = t.root.getChildFile ("out");
    REQUIRE (out.createDirectory().wasOk());
    auto p = makeProcessor();
    makeInteresting (*p);
    const auto snap = snapshotOf (*p);

    // nothing of the user's: export all is refused
    CHECK_FALSE (store.exportAll (out).ok);
    CHECK (out.findChildFiles (juce::File::findFiles, false).isEmpty());

    CHECK (store.save ("Hi Hat", snap, false).ok);
    CHECK (store.save ("Snare", snap, false).ok);

    // one: into a folder (page file name) and to a file name of its own choice
    auto r = store.exportOne ("hi hat", out);
    INFO (r.message);
    CHECK (r.ok);
    CHECK (r.name == "Hi Hat");
    const juce::File one = out.getChildFile ("badoom-hi-hat.json");
    REQUIRE (one.existsAsFile());
    const auto own = out.getChildFile ("my name.json");
    CHECK (store.exportOne ("Snare", own).ok);
    CHECK (own.existsAsFile());
    CHECK (store.exportOne ("Start 808", out).ok);   // a factory preset can be exported
    CHECK (out.getChildFile ("badoom-start-808.json").existsAsFile());
    CHECK_FALSE (store.exportOne ("nope", out).ok);

    // all: the user's as one bank, not the factory ones
    r = store.exportAll (out);
    CHECK (r.ok);
    const juce::File bank = out.getChildFile ("badoom-presets.json");
    REQUIRE (bank.existsAsFile());
    const auto parsed = bd::parsePresets (bank.loadFileAsString().toStdString(), true);
    REQUIRE (parsed.err.empty());
    CHECK (parsed.bank);
    REQUIRE (parsed.presets.size() == 2);
    CHECK (parsed.presets[0].name == "Hi Hat");
    CHECK (parsed.presets[1].name == "Snare");

    // into a second store: the one comes back as it was (sound and sample), the bank adds the other
    TempDir t2;
    PresetStore store2 (t2.presets());
    auto ir = store2.importFile (one);
    CHECK (ir.ok);
    CHECK (ir.added == 1);
    REQUIRE (ir.toLoad.has_value());
    CHECK (ir.toLoad->name == "Hi Hat");
    requireSameSoundAsSaved (ir.toLoad->spec, specFromValues4 (snap.curves, rawValues (*p)));
    ir = store2.importFile (bank);
    CHECK (ir.added == 1);
    CHECK (ir.same == 1);
    CHECK (userCount (store2.list()) == 2);

    // an export over an existing file replaces it; a target in a folder that is not there is made
    CHECK (store.exportOne ("Snare", one).ok);
    CHECK (bd::parsePresets (one.loadFileAsString().toStdString(), true).presets[0].name == "Snare");
    CHECK (store.exportOne ("Snare", out.getChildFile ("sub").getChildFile ("s.json")).ok);
    // no temp files left
    for (const auto& f : out.findChildFiles (juce::File::findFilesAndDirectories, true))
        CHECK (! f.getFileName().startsWith (".badoom-tmp"));
    for (const auto& f : t.presets().findChildFiles (juce::File::findFilesAndDirectories, false))
        CHECK (! f.getFileName().startsWith ("."));
}

TEST_CASE_METHOD (PluginTestFixture, "presetstore_save_then_toSnapshot_gives_the_saved_sound_back")
{
    TempDir t;
    PresetStore store (t.presets());
    auto p = makeProcessor();
    makeInteresting (*p);
    const auto snap = snapshotOf (*p);
    REQUIRE (store.save ("Round", snap, false).ok);

    const auto l = store.list();
    const auto snap2 = toSnapshot (l.entries.back().preset, snap);
    CHECK (snap2.curves.pitch == snap.curves.pitch);
    CHECK (snap2.curves.amp == snap.curves.amp);
    CHECK (snap2.curves.ampHold == snap.curves.ampHold);
    REQUIRE (snap2.values.size() == snap.values.size());
    for (std::size_t i = 0; i < snap.values.size(); ++i)
    {
        const std::string id = snap.values[i].def->id;
        INFO (id);
        // a synced glide time is worked out from the note at 120 bpm (the plugin uses the host tempo and ignores it). Since
        // W3-A the preset is the v4 spec (env mark) and the legacy rows are read back from it as the sound has them: length
        // = sustain + 10 ms (PLAN v3.1 C2), release by time from envReleaseMs; sub, noise level and hit source/level from the
        // curves (the curves of the snapshot, the sound does not read them).
        if (id == "length")
            CHECK (snap2.values[i].plain == snap.curves.amp.back().t + 10);
        else if (id == "ampRelMode")
            CHECK (snap2.values[i].plain == 1.0);
        else if (id == "ampRelMs")
            CHECK (snap2.values[i].plain == Catch::Approx (456.7).margin (1e-4));
        else if (legacyRow (id))
            CHECK (snap2.values[i].plain == Catch::Approx (valuesFromSpec (snap.curves)[i]).margin (1e-4));
        else if (id == "glideMs")
            CHECK (snap2.values[i].plain == 667.0);
        else
            CHECK (snap2.values[i].plain == Catch::Approx (snap.values[i].plain).margin (1e-4));
    }
}

// W3-A (PLAN v3.1 C5): a preset saved by the v4 plugin keeps what only the v4 path has (the mix lanes, the bend, a sustain
// under 30 ms) through the file: loaded into another instance, the values and the sound are the same.
TEST_CASE_METHOD (PluginTestFixture, "presetstore_plugin_preset_with_mix_bend_and_short_sustain_round_trips_through_a_file")
{
    TempDir t;
    PresetStore store (t.presets());
    auto p = makeProcessor();
    setPlain (*p, "mixBodyDb", -12);
    setPlain (*p, "waveBend", 0.5);
    setPlain (*p, "envSustainMs", 5);
    p->pollParams();
    const auto snap = snapshotOf (*p);
    const SoundSpec saved = p->currentSpec();
    REQUIRE (saved.mix.body.db == -12);
    REQUIRE (saved.bend == 0.5);
    REQUIRE (saved.amp.back().t == 5);
    REQUIRE (store.save ("Short", snap, false).ok);

    // read back from the file by a new store, loaded into a new instance
    PresetStore again (t.presets());
    const auto l = again.list();
    REQUIRE (userCount (l) == 1);
    const Preset& stored = l.entries.back().preset;
    CHECK (stored.name == "Short");
    CHECK (stored.spec.env == 1);
    auto q = makeProcessor();
    q->applySnapshot (toSnapshot (stored, snapshotOf (*q)));
    for (std::size_t i = 0; i < kParamCount; ++i)
    {
        const std::string id = paramDefs()[i].id;
        INFO (id);
        if (! legacyRow (id))
            CHECK (sameValue (i, rawValues (*q)[i], rawValues (*p)[i]));
    }
    CHECK (getPlain (*q, "mixBodyDb") == Catch::Approx (-12.0).margin (1e-4));
    CHECK (getPlain (*q, "waveBend") == Catch::Approx (0.5).margin (1e-4));
    CHECK (getPlain (*q, "envSustainMs") == Catch::Approx (5.0).margin (1e-4));
    CHECK (specText (q->currentSpec()) == specText (saved));
}
