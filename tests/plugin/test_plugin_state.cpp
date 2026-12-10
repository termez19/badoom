#include <algorithm>
#include <array>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <string_view>
#include <random>
#include <string>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "core/json.h"
#include "core/sample.h"
#include "core/env_fit.h"
#include "core/sound.h"
#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"
#include "plugin/SpecParams.h"
#include "plugin/StateCodec.h"
#include "Step2States.h"

using namespace bd::test::plugin_support;

namespace
{
    // A processor with something to lose: every parameter off its default and own curves.
    void makeInteresting (bd::plugin::Processor& p)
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
        auto s = p.curves();
        s.pitch = { { 0, 200, -0.4 }, { 80, 90, 0.25 }, { 300, 41, 0 } };
        s.amp = { { 0, 1, 0 }, { 150, 0.6, -0.5 }, { 700, 0, 0 } };
        p.setCurves (s.pitch, s.amp);
    }

    std::string stateXml (const std::string& specJson, const std::string& version, const std::string& rows)
    {
        return "<Badoom version=\"" + version + "\"><Spec json=\"" + specJson + "\"/>" + rows + "</Badoom>";
    }

    std::string canonicalSpecAttr (bd::plugin::Processor& p)
    {
        // The Spec attribute of a state written by p, XML-escaped as it stands in the file.
        const auto xml = stateBytes (p);
        const auto a = xml.find ("json=\"") + 6;
        return xml.substr (a, xml.find ('"', a) - a);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state_save_load_save_is_byte_identical")
{
    auto a = makeProcessor();
    makeInteresting (*a);
    const auto first = stateBytes (*a);

    auto b = makeProcessor();
    loadBytes (*b, first);
    CHECK (stateBytes (*b) == first);

    // Values really arrived (not just the same text).
    CHECK (getPlain (*b, "length") == 777.0);
    CHECK (getPlain (*b, "subOn") == 0.0);
    CHECK (getPlain (*b, "dirtChar") == 4.0);
    CHECK (getPlain (*b, "subDb") == Catch::Approx (-17.3).margin (1e-4));
    CHECK (getPlain (*b, "playStyle") == 0.0);
    CHECK (getPlain (*b, "glideSync") == 1.0);
    CHECK (getPlain (*b, "glideNote") == 3.0);
    CHECK (getPlain (*b, "filterAmount") == Catch::Approx (-0.357).margin (1e-4));
    CHECK (getPlain (*b, "filterSlope") == 1.0);
    CHECK (getPlain (*b, "wideXover") == Catch::Approx (2750.0).margin (1e-3));
    CHECK (getPlain (*b, "outMode") == 2.0);
    CHECK (getPlain (*b, "outRelease") == Catch::Approx (215.0).margin (1e-3));
    CHECK (getPlain (*b, "outCeiling") == Catch::Approx (-3.4).margin (1e-4));
    CHECK (b->currentSpec().master.out.mode == bd::master::MasterSettings::Mode::both);
    CHECK (b->curves().pitch.size() == 3);
    CHECK (b->curves().amp[1].v == 0.6);
    // length is a legacy row since step 4 (PLAN v3.1 C5): the row came back above; the sound is the same spec.
    CHECK (bd::json::write (bd::toJson (b->currentSpec())) == bd::json::write (bd::toJson (a->currentSpec())));

    // Default state too.
    auto c = makeProcessor();
    auto d = makeProcessor();
    const auto def = stateBytes (*c);
    loadBytes (*d, def);
    CHECK (stateBytes (*d) == def);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state_format_is_stable_xml")
{
    auto p = makeProcessor();
    const auto xml = stateBytes (*p);

    CHECK (xml.rfind ("<Badoom version=\"4\">", 0) == 0);
    CHECK (xml.find ("<Spec json=\"") != std::string::npos);

    // Rows sorted by id, one per parameter.
    std::vector<std::string> ids;
    for (std::size_t at = xml.find ("<P id=\""); at != std::string::npos; at = xml.find ("<P id=\"", at + 1))
    {
        const auto s = at + 7;
        ids.push_back (xml.substr (s, xml.find ('"', s) - s));
    }
    CHECK (ids.size() == bd::plugin::kParamCount);
    CHECK (std::is_sorted (ids.begin(), ids.end()));

    // Defaults as short plain text, never a float tail.
    CHECK (xml.find ("<P id=\"subDb\" v=\"-6\"/>") != std::string::npos);
    CHECK (xml.find ("<P id=\"length\" v=\"1200\"/>") != std::string::npos);
    CHECK (xml.find ("<P id=\"dirtBite\" v=\"0.7\"/>") != std::string::npos);
    CHECK (xml.find ("<P id=\"playStyle\" v=\"1\"/>") != std::string::npos);
    CHECK (xml.find ("<P id=\"wave\" v=\"0\"/>") != std::string::npos);
    CHECK (xml.find ("<P id=\"glideNote\" v=\"10\"/>") != std::string::npos);
    CHECK (xml.find ("<P id=\"wideXover\" v=\"1500\"/>") != std::string::npos);
    CHECK (xml.find ("<P id=\"outMode\" v=\"1\"/>") != std::string::npos);
    CHECK (xml.find ("<P id=\"outKnee\" v=\"0.35\"/>") != std::string::npos);
    CHECK (xml.find ("<P id=\"outCeiling\" v=\"-0.3\"/>") != std::string::npos);
    CHECK (xml.find ("<P id=\"outRelease\" v=\"60\"/>") != std::string::npos);
    CHECK (xml.find ("e-") == std::string::npos);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state_off_step_values_snap_and_settle")
{
    auto probe = makeProcessor();
    const auto spec = canonicalSpecAttr (*probe);

    const std::string rows =
        "<P id=\"length\" v=\"1234.5678\"/><P id=\"subDb\" v=\"-6.04\"/><P id=\"dirtTone\" v=\"0.12345\"/>"
        "<P id=\"dirtAmount\" v=\"33.349\"/><P id=\"glideMs\" v=\"90.4\"/><P id=\"outDb\" v=\"-0.04\"/>"
        "<P id=\"wave\" v=\"1.4\"/><P id=\"dirtBite\" v=\"7\"/>";
    const auto xml = stateXml (spec, "1", rows);

    auto a = makeProcessor();
    loadBytes (*a, xml);
    const auto first = stateBytes (*a);
    CHECK (first.find ("<P id=\"length\" v=\"1235\"/>") != std::string::npos);
    CHECK (first.find ("<P id=\"subDb\" v=\"-6\"/>") != std::string::npos);
    CHECK (first.find ("<P id=\"dirtTone\" v=\"0.123\"/>") != std::string::npos);
    CHECK (first.find ("<P id=\"dirtAmount\" v=\"33.3\"/>") != std::string::npos);
    CHECK (first.find ("<P id=\"glideMs\" v=\"90\"/>") != std::string::npos);
    CHECK (first.find ("<P id=\"outDb\" v=\"0\"/>") != std::string::npos);   // not "-0"
    CHECK (first.find ("<P id=\"wave\" v=\"1\"/>") != std::string::npos);
    CHECK (first.find ("<P id=\"dirtBite\" v=\"1\"/>") != std::string::npos);   // clamped
    CHECK (first.find ("-0\"") == std::string::npos);

    // load -> save -> load -> save settles at once.
    auto b = makeProcessor();
    loadBytes (*b, first);
    const auto second = stateBytes (*b);
    CHECK (second == first);
    auto c = makeProcessor();
    loadBytes (*c, second);
    CHECK (stateBytes (*c) == first);

    // A parameter that is not listed goes to its default.
    auto d = makeProcessor();
    makeInteresting (*d);
    loadBytes (*d, stateXml (spec, "1", "<P id=\"length\" v=\"500\"/><P id=\"futureParam\" v=\"3\"/>"));
    CHECK (getPlain (*d, "length") == 500.0);
    CHECK (getPlain (*d, "glideMs") == 90.0);
    CHECK (getPlain (*d, "playStyle") == 1.0);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state_version_1_state_loads_with_new_params_at_default")
{
    auto probe = makeProcessor();
    const auto spec = canonicalSpecAttr (*probe);

    // A literal state of step 1: version 1 and the 17 old rows, sorted by id, values off their defaults.
    const std::string rows =
        "<P id=\"dirtAmount\" v=\"47.7\"/><P id=\"dirtBias\" v=\"0.987\"/><P id=\"dirtBite\" v=\"0.123\"/>"
        "<P id=\"dirtBreakup\" v=\"0.456\"/><P id=\"dirtChar\" v=\"4\"/><P id=\"dirtFine\" v=\"1\"/>"
        "<P id=\"dirtSub\" v=\"0.789\"/><P id=\"dirtTone\" v=\"-0.321\"/><P id=\"glideMode\" v=\"2\"/>"
        "<P id=\"glideMs\" v=\"333\"/><P id=\"length\" v=\"777\"/><P id=\"outDb\" v=\"2.5\"/>"
        "<P id=\"playStyle\" v=\"0\"/><P id=\"subDb\" v=\"-17.3\"/><P id=\"subOct\" v=\"1\"/>"
        "<P id=\"subOn\" v=\"0\"/><P id=\"wave\" v=\"2\"/>";
    const auto v1 = stateXml (spec, "1", rows);
    CHECK (v1.rfind ("<Badoom version=\"1\">", 0) == 0);

    auto p = makeProcessor();
    for (const char* id : { "glideSync", "glideNote", "filterAmount", "wideAmount", "wideXover", "outMode", "outRelease" })
        setPlain (*p, id, bd::plugin::findParam (id)->max);   // something to be reset by the load
    loadBytes (*p, v1);

    // Old values intact.
    CHECK (getPlain (*p, "length") == 777.0);
    CHECK (getPlain (*p, "wave") == 2.0);
    CHECK (getPlain (*p, "subOn") == 0.0);
    CHECK (getPlain (*p, "subDb") == Catch::Approx (-17.3).margin (1e-4));
    CHECK (getPlain (*p, "subOct") == 1.0);
    CHECK (getPlain (*p, "glideMode") == 2.0);
    CHECK (getPlain (*p, "glideMs") == 333.0);
    CHECK (getPlain (*p, "dirtAmount") == Catch::Approx (47.7).margin (1e-4));
    CHECK (getPlain (*p, "dirtChar") == 4.0);
    CHECK (getPlain (*p, "dirtFine") == 1.0);
    CHECK (getPlain (*p, "dirtTone") == Catch::Approx (-0.321).margin (1e-4));
    CHECK (getPlain (*p, "dirtBite") == Catch::Approx (0.123).margin (1e-4));
    CHECK (getPlain (*p, "dirtBias") == Catch::Approx (0.987).margin (1e-4));
    CHECK (getPlain (*p, "dirtBreakup") == Catch::Approx (0.456).margin (1e-4));
    CHECK (getPlain (*p, "dirtSub") == Catch::Approx (0.789).margin (1e-4));
    CHECK (getPlain (*p, "outDb") == Catch::Approx (2.5).margin (1e-4));
    CHECK (getPlain (*p, "playStyle") == 0.0);

    // Every parameter of steps 2-3 at its default, except the amp release: an old state plays the release of its curve
    // (owner A1). The 21 rows of step 4 are what the move to v4 gives (PLAN v3.1 C4; plugin_state3_old_states_* checks them
    // all): here the sub lane of MIX is the old sub as it sounded (off, -17.3 dB).
    const auto& defs = bd::plugin::paramDefs();
    const auto first4 = static_cast<std::size_t> (bd::plugin::findParam ("mixBodyDb") - defs.data());
    CHECK (getPlain (*p, "mixSubOn") == 0.0);
    CHECK (getPlain (*p, "mixSubDb") == Catch::Approx (-17.3).margin (1e-4));
    for (std::size_t i = 17; i < first4; ++i)
    {
        INFO (defs[i].id);
        if (std::string_view (defs[i].id) == "ampRelMode" || std::string_view (defs[i].id) == "ampRelMs")
            continue;
        CHECK (getPlain (*p, defs[i].id) == Catch::Approx (defs[i].def).margin (1e-5));
    }

    // the old Curve release (v1 has no rows) becomes the time release of v4 (W3-A, coordinator 2026-12-08)
    CHECK (getPlain (*p, "ampRelMode") == 1.0);
    CHECK (getPlain (*p, "ampRelMs") == 100.0);

    // Saving writes version 4 with all rows.
    const auto saved = stateBytes (*p);
    CHECK (saved.rfind ("<Badoom version=\"4\">", 0) == 0);
    std::size_t rowsCount = 0;
    for (auto at = saved.find ("<P id=\""); at != std::string::npos; at = saved.find ("<P id=\"", at + 1))
        ++rowsCount;
    CHECK (rowsCount == bd::plugin::kParamCount);
    auto q = makeProcessor();
    loadBytes (*q, saved);
    CHECK (stateBytes (*q) == saved);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state_every_param_at_min_max_and_random_round_trips")
{
    std::mt19937 rng (20261206);
    const auto& defs = bd::plugin::paramDefs();

    auto check = [&] (const char* what, const std::vector<double>& plain) {
        auto a = makeProcessor();
        for (std::size_t i = 0; i < defs.size(); ++i)
            setPlain (*a, defs[i].id, plain[i]);
        const auto bytes = stateBytes (*a);

        auto b = makeProcessor();
        loadBytes (*b, bytes);
        INFO (what);
        CHECK (stateBytes (*b) == bytes);
        for (std::size_t i = 0; i < defs.size(); ++i)
        {
            INFO (defs[i].id);
            CHECK (getPlain (*b, defs[i].id) == Catch::Approx (bd::plugin::snapToStep (defs[i], plain[i])).margin (1e-4));
        }
    };

    std::vector<double> lo, hi;
    for (const auto& d : defs)
    {
        lo.push_back (d.min);
        hi.push_back (d.max);
    }
    check ("all at min", lo);
    check ("all at max", hi);

    // One parameter at a time at its extremes, the rest at default.
    for (std::size_t i = 0; i < defs.size(); ++i)
    {
        std::vector<double> v;
        for (const auto& d : defs)
            v.push_back (d.def);
        v[i] = defs[i].min;
        check (defs[i].id, v);
        v[i] = defs[i].max;
        check (defs[i].id, v);
    }

    for (int round = 0; round < 12; ++round)
    {
        std::vector<double> v;
        for (const auto& d : defs)
            v.push_back (std::uniform_real_distribution<double> (d.min, d.max) (rng));
        check ("random", v);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state_one_ulp_drift_of_the_host_value_changes_no_byte")
{
    auto p = makeProcessor();
    makeInteresting (*p);
    const auto before = stateBytes (*p);

    for (const auto& d : bd::plugin::paramDefs())
    {
        auto* param = p->apvts.getParameter (d.id);
        const float v = param->getValue();
        for (const float drifted : { std::nextafter (v, 2.0f), std::nextafter (v, -1.0f) })
        {
            param->setValueNotifyingHost (std::clamp (drifted, 0.0f, 1.0f));
            INFO (d.id);
            CHECK (stateBytes (*p) == before);
        }
        param->setValueNotifyingHost (v);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state_bad_data_changes_nothing")
{
    auto p = makeProcessor();
    makeInteresting (*p);
    const auto before = stateBytes (*p);
    const auto spec = canonicalSpecAttr (*p);
    const auto genBefore = p->takeStore().generation();

    const std::string rows = "<P id=\"length\" v=\"100\"/><P id=\"wave\" v=\"3\"/>";
    const std::vector<std::pair<const char*, std::string>> bad = {
        { "empty", "" },
        { "garbage", std::string ("\x01\x02\xff\xfe not xml at all") },
        { "truncated xml", "<Badoom version=\"1\"><Spec json=\"" },
        { "other root", "<Other version=\"1\"></Other>" },
        { "version 5", stateXml (spec, "5", rows) },
        { "version 99", stateXml (spec, "99", rows) },
        { "version 0", stateXml (spec, "0", rows) },
        { "version -1", stateXml (spec, "-1", rows) },
        { "no version", "<Badoom><Spec json=\"" + spec + "\"/>" + rows + "</Badoom>" },
        { "bad json", stateXml ("{bad", "1", rows) },
        { "json not object", stateXml ("[1,2]", "1", rows) },
        { "json without curves", stateXml ("{}", "1", rows) },
        { "no Spec", "<Badoom version=\"1\">" + rows + "</Badoom>" },
        { "non numeric value", stateXml (spec, "1", "<P id=\"length\" v=\"100\"/><P id=\"wave\" v=\"abc\"/>") },
        { "empty value", stateXml (spec, "1", "<P id=\"length\" v=\"100\"/><P id=\"wave\" v=\"\"/>") },
        { "infinite value", stateXml (spec, "1", "<P id=\"length\" v=\"100\"/><P id=\"wave\" v=\"inf\"/>") },
    };

    for (const auto& [name, bytes] : bad)
    {
        INFO (name);
        loadBytes (*p, bytes);
        CHECK (stateBytes (*p) == before);
        CHECK (p->takeStore().generation() == genBefore);
    }

    // Null data and a negative size are no state either.
    p->setStateInformation (nullptr, 0);
    p->setStateInformation (before.data(), -5);
    CHECK (stateBytes (*p) == before);

    // And the same bytes with the version fixed do load (the test rows are good).
    loadBytes (*p, stateXml (spec, "1", rows));
    CHECK (getPlain (*p, "length") == 100.0);
    CHECK (getPlain (*p, "wave") == 3.0);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state_curves_round_trip_and_reach_the_store")
{
    auto a = makeProcessor();
    makeInteresting (*a);
    const auto bytes = stateBytes (*a);

    auto b = makeProcessor();
    const auto gen = b->takeStore().generation();
    loadBytes (*b, bytes);
    CHECK (b->curves().pitch == a->curves().pitch);
    CHECK (b->curves().amp == a->curves().amp);
    CHECK (b->takeStore().generation() > gen);   // setState ended with pollParams
    // The v4 path (PLAN v3.1 C2): amp = the attack and the sustain of the parameters around the extra dots of the curves.
    CHECK (b->currentSpec().amp == a->currentSpec().amp);
}

// ---- state version 3 (W3-C): hold mark, release shape c and layer sample ----

namespace
{
    namespace st = bd::plugin::state;

    st::Snapshot defaultSnapshot()
    {
        st::Snapshot snap;
        for (const auto& d : bd::plugin::paramDefs())
            snap.values.push_back ({ &d, d.def });
        return snap;
    }

    double valueOf (const st::Snapshot& snap, const char* id)
    {
        for (const auto& v : snap.values)
            if (std::string_view (v.def->id) == id)
                return v.plain;
        FAIL ("no such parameter: " << id);
        return 0.0;
    }

    // One sine burst of seconds at sr, as a layer sample at its own rate (no cap, so a long one stays long).
    std::shared_ptr<const bd::LayerSample> makeTestSample (int sr, double seconds, const char* name = "hit")
    {
        std::vector<float> pcm (static_cast<std::size_t> (std::lround (sr * seconds)));
        for (std::size_t i = 0; i < pcm.size(); ++i)
            pcm[i] = 0.5f * std::sin (0.05f * static_cast<float> (i));
        return bd::makeSample (sr, bd::f32ToB64 (pcm), name, 0);
    }

    // A Spec attribute for a literal state: the JSON text with its quotes escaped as in the file.
    std::string attr (std::string jsonText)
    {
        std::string out;
        for (const char c : jsonText)
        {
            if (c == '"')
                out += "&quot;";
            else
                out += c;
        }
        return out;
    }

    const char* kCurves = "\"pitch\":[{\"t\":0,\"f\":210,\"c\":-0.4},{\"t\":120,\"f\":60,\"c\":0}],"
                          "\"amp\":[{\"t\":0,\"g\":1,\"c\":0},{\"t\":200,\"g\":0.9,\"c\":-0.3},{\"t\":900,\"g\":0,\"c\":0}]";

    std::string specWith (const std::string& extra)
    {
        return std::string ("{") + kCurves + (extra.empty() ? "" : "," + extra) + "}";
    }

    std::string sampleLayer (const std::string& sampleJson)
    {
        return "\"layer\":{\"hit\":{\"sample\":" + sampleJson + "}}";
    }

    // ---- PLAN v3.1 C4, §3: a step 1-3 state is moved to v4 on load (StateCodec kVersion 4) ----

    // What the old (step 1-3) processor played from a state text: the step-3 rules of decode (v1/v2: no mark, c -0.3, no
    // sample, ampRelMode Curve + ampRelMs 100 when missing), then the old specFromValues. Written out here on purpose:
    // StateCodec no longer hands out the old form.
    bd::SoundSpec oldSpecOf (const std::string& text)
    {
        const auto xml = juce::XmlDocument::parse (juce::String::fromUTF8 (text.data(), static_cast<int> (text.size())));
        REQUIRE (xml != nullptr);
        const int version = xml->getIntAttribute ("version", 0);
        REQUIRE (version >= 1);
        REQUIRE (version <= 3);
        std::string error;
        const auto* spec = xml->getChildByName ("Spec");
        REQUIRE (spec != nullptr);
        bd::SoundSpec c = bd::fromJson (bd::json::parse (spec->getStringAttribute ("json").toStdString(), error));
        REQUIRE (error.empty());
        if (version < 3)
        {
            c.ampHold = -1;
            c.release.c = bd::legacy808().release.c;
            c.layer.hit.sample = nullptr;
        }
        const auto& defs = bd::plugin::paramDefs();
        std::array<float, bd::plugin::kParamCount> v {};
        for (std::size_t i = 0; i < defs.size(); ++i)
            v[i] = static_cast<float> (defs[i].def);
        const auto at = [&] (const char* id) { return static_cast<std::size_t> (bd::plugin::findParam (id) - defs.data()); };
        if (version < 3)
        {
            v[at ("ampRelMode")] = 0.0f;
            v[at ("ampRelMs")] = 100.0f;
        }
        for (const auto* row : xml->getChildWithTagNameIterator ("P"))
            if (const auto* d = bd::plugin::findParam (row->getStringAttribute ("id").toStdString()))
                v[static_cast<std::size_t> (d - defs.data())] = static_cast<float> (
                    bd::plugin::snapToStep (*d, std::strtod (row->getStringAttribute ("v").toRawUTF8(), nullptr)));
        return bd::plugin::specFromValues (c, v);
    }

    std::array<float, bd::plugin::kParamCount> valuesOfSnapshot (const bd::plugin::state::Snapshot& snap)
    {
        std::array<float, bd::plugin::kParamCount> v {};
        for (std::size_t i = 0; i < bd::plugin::kParamCount; ++i)
            v[i] = static_cast<float> (snap.values[i].plain);
        return v;
    }

    // The spec text without what the v4 path does not play: the format version and the legacy fields (sub on/db, noise level,
    // hit source/level), which specFromValues4 takes from the curves (PLAN v3.1 C5) and the processor's curves keep from
    // factory808 (setCurves sets only pitch, amp, the mark and c).
    std::string soundText (bd::SoundSpec s)
    {
        s.version = 0;
        s.sub.on = false;
        s.sub.db = 0;
        s.layer.noise.level = 0;
        s.layer.hit.source = bd::SoundSpec::Layer::Hit::Source::off;
        s.layer.hit.level = 0;
        return bd::json::write (bd::toJson (s));
    }

    // The first of the 21 rows of step 4 (the tail of the table).
    std::size_t firstStep4Row() { return static_cast<std::size_t> (bd::plugin::findParam ("mixBodyDb") - bd::plugin::paramDefs().data()); }

    double maxDiffFrom (const std::vector<float>& a, const std::vector<float>& b, std::size_t from, std::size_t to)
    {
        double m = 0;
        for (std::size_t i = from; i < std::min ({ a.size(), b.size(), to }); ++i)
            m = std::max (m, std::fabs (static_cast<double> (a[i]) - static_cast<double> (b[i])));
        return m;
    }

    // The decode of an old state is fromSpec4 of what the old processor played: the envelope by fitEnv, the mix as it
    // sounded; the 21 rows of step 4 are its values, the older rows stay as stored (the 8 legacy ones no longer reach the sound).
    void requireMovedToV4 (const std::string& text, const bd::plugin::state::Snapshot& snap)
    {
        const bd::SoundSpec old = oldSpecOf (text);
        const bd::plugin::Spec4 want = bd::plugin::fromSpec4 (old);
        const bd::EnvFit fit = bd::fitEnv (old);
        CHECK (snap.curves.amp == fit.amp);
        CHECK (snap.curves.ampHold == static_cast<int> (snap.curves.amp.size()) - 1);
        CHECK (snap.curves.release.c == fit.release.c);
        CHECK (snap.curves.pitch == old.pitch);
        REQUIRE (firstStep4Row() == 52);
        for (std::size_t i = firstStep4Row(); i < bd::plugin::kParamCount; ++i)
        {
            const auto& d = bd::plugin::paramDefs()[i];
            INFO (d.id);
            CHECK (snap.values[i].plain == bd::plugin::snapToStep (d, static_cast<double> (want.values[i])));
        }
        // ... and the sound of the decoded state is the sound of fromSpec4 (the older rows give the same spec).
        CHECK (bd::json::write (bd::toJson (bd::plugin::specFromValues4 (snap.curves, valuesOfSnapshot (snap))))
               == bd::json::write (bd::toJson (bd::plugin::specFromValues4 (want.curves, want.values))));
        CHECK (valueOf (snap, "envReleaseMs") == bd::plugin::snapToStep (*bd::plugin::findParam ("envReleaseMs"), fit.release.ms));
    }

    // "Sounds as before, except the first 0.5 ms" (PLAN v3.1 §3, C4; the same measure as plugin_mix_factory_presets_*):
    // before the master (oMain, oSub), 1..2 ms |diff| < 1e-2 (the 0.5 ms attack ramp of fitEnv, spread by the decimation
    // filter), from 2 ms on < 2e-3 (the first segment re-timed from [0, T] to [0.5, T]), up to 10 ms before the old end (the
    // new length is ts + 10, the render sees another edge there). Not after the master: the master's limiter remembers the
    // click of the old start (x[0] ~ 0.6) for tens of ms, the new start has none, so the level after it moves by up to
    // ~0.5 dB in the first 10 ms (measured; journal of W3-A). Dirt off on both sides: the dirt is scaled by the clean peak, and
    // that peak is the old click (the reason of test_plugin_mix). Semi 0 and 5.
    void requireSoundsAsBefore (bd::SoundSpec old, bd::SoundSpec now)
    {
        old.dirt.amount = 0;
        now.dirt.amount = 0;
        for (int semi : { 0, 5 })
        {
            INFO ("semi " << semi);
            const bd::PreMaster a = bd::buildPreMaster (old, semi), b = bd::buildPreMaster (now, semi);
            REQUIRE (a.oMain.size() > 960);
            const std::size_t end = a.oMain.size() - 480;
            const double h = maxDiffFrom (a.oMain, b.oMain, 48, 96), hs = maxDiffFrom (a.oSub, b.oSub, 48, 96);
            const double r = maxDiffFrom (a.oMain, b.oMain, 96, end), rs = maxDiffFrom (a.oSub, b.oSub, 96, end);
            INFO ("max |diff| 1..2 ms main " << h << " sub " << hs << ", from 2 ms main " << r << " sub " << rs);
            CHECK (h < 1e-2);
            CHECK (hs < 1e-2);
            CHECK (r < 2e-3);
            CHECK (rs < 2e-3);
        }
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state3_processor_round_trip_keeps_mark_and_release_shape")
{
    auto a = makeProcessor();
    makeInteresting (*a);
    auto s = a->curves();
    s.amp = { { 0, 1, 0 }, { 150, 0.8, -0.5 }, { 400, 0.6, 0.2 }, { 900, 0, 0 } };
    a->setCurves (s.pitch, s.amp, 2, 0.55);
    REQUIRE (a->curves().ampHold == 2);
    REQUIRE (a->curves().release.c == 0.55);

    const auto first = stateBytes (*a);
    CHECK (first.rfind ("<Badoom version=\"4\">", 0) == 0);
    CHECK (first.find ("<P id=\"ampRelMode\"") != std::string::npos);   // a v3 (and v4) state always has both rows
    CHECK (first.find ("<P id=\"ampRelMs\"") != std::string::npos);

    auto b = makeProcessor();
    loadBytes (*b, first);
    CHECK (stateBytes (*b) == first);
    CHECK (b->curves().ampHold == 2);
    CHECK (b->curves().release.c == 0.55);
    CHECK (b->curves().amp == a->curves().amp);
    CHECK (b->curves().pitch == a->curves().pitch);

    // The old 2-arg form means no mark and the default shape, and round-trips that way.
    auto c = makeProcessor();
    c->setCurves (s.pitch, s.amp);
    const auto plain = stateBytes (*c);
    auto d = makeProcessor();
    loadBytes (*d, plain);
    CHECK (stateBytes (*d) == plain);
    CHECK (d->curves().ampHold == -1);
    CHECK (d->curves().release.c == -0.3);
}

TEST_CASE ("plugin_state3_codec_sample_round_trip_is_byte_identical")
{
    const auto sample = makeTestSample (44100, 0.1, "snare hit");
    REQUIRE (sample != nullptr);
    REQUIRE (sample->srcSr == 44100);

    auto snap = defaultSnapshot();
    snap.curves.layer.hit.sample = sample;
    snap.curves.ampHold = 1;
    snap.curves.release.c = 0.4;
    const auto text = st::encode (snap);

    st::Snapshot back;
    REQUIRE (st::decode (text.data(), text.size(), back));
    REQUIRE (back.curves.layer.hit.sample != nullptr);
    CHECK (back.curves.layer.hit.sample->srcSr == 44100);
    CHECK (back.curves.layer.hit.sample->b64 == sample->b64);
    CHECK (back.curves.layer.hit.sample->name == "snare hit");
    CHECK (back.curves.layer.hit.sample->hash == sample->hash);
    CHECK (back.curves.layer.hit.sample->pcm == sample->pcm);
    CHECK (back.curves.ampHold == 1);
    CHECK (back.curves.release.c == 0.4);
    CHECK (st::encode (back) == text);

    // Without a sample the key is null and stays null.
    auto none = defaultSnapshot();
    const auto noneText = st::encode (none);
    st::Snapshot noneBack;
    REQUIRE (st::decode (noneText.data(), noneText.size(), noneBack));
    CHECK (noneBack.curves.layer.hit.sample == nullptr);
    CHECK (st::encode (noneBack) == noneText);
}

TEST_CASE ("plugin_state3_codec_broken_sample_refuses_the_state")
{
    const auto good = makeTestSample (44100, 0.05);
    REQUIRE (good != nullptr);
    const std::string b64 = "\"" + good->b64 + "\"";
    const auto sampleOf = [&] (const std::string& sr, const std::string& data) {
        return "{\"name\":\"x\",\"sr\":" + sr + ",\"b64\":" + data + "}";
    };

    const std::vector<std::pair<const char*, std::string>> bad = {
        { "b64 without data", sampleOf ("44100", "\"!!!!\"") },
        { "b64 empty", sampleOf ("44100", "\"\"") },
        { "b64 shorter than a frame", sampleOf ("44100", "\"AAA\"") },
        { "b64 not a string", sampleOf ("44100", "5") },
        { "sr below range", sampleOf ("7999", b64) },
        { "sr above range", sampleOf ("384001", b64) },
        { "sr zero", sampleOf ("0", b64) },
        { "sr negative", sampleOf ("-44100", b64) },
        { "sr a string", sampleOf ("\"44100\"", b64) },
        { "sr missing", "{\"name\":\"x\",\"b64\":" + b64 + "}" },
        { "b64 missing", "{\"name\":\"x\",\"sr\":44100}" },
        { "empty object", "{}" },
        { "a string", "\"abc\"" },
        { "a number", "7" },
        { "a bool", "true" },
        { "an array", "[1,2]" },
    };
    for (const auto& [name, sampleJson] : bad)
    {
        INFO (name);
        const std::string text = stateXml (attr (specWith (sampleLayer (sampleJson))), "3", "");
        st::Snapshot out = defaultSnapshot();
        const auto sentinel = st::encode (out);
        CHECK_FALSE (st::decode (text.data(), text.size(), out));
        CHECK (st::encode (out) == sentinel);   // a refusal leaves the output alone
    }

    // The same state with a good sample, with null, and with no layer at all loads.
    const std::string goodSample = sampleOf ("44100", b64);
    for (const auto& [name, extra] : std::vector<std::pair<const char*, std::string>> {
             { "good sample", sampleLayer (goodSample) },
             { "null sample", sampleLayer ("null") },
             { "no sample key", "\"layer\":{\"hit\":{}}" },
             { "no layer", "" } })
    {
        INFO (name);
        const std::string text = stateXml (attr (specWith (extra)), "3", "");
        st::Snapshot out;
        CHECK (st::decode (text.data(), text.size(), out));
    }
    const std::string text = stateXml (attr (specWith (sampleLayer (goodSample))), "3", "");
    st::Snapshot out;
    REQUIRE (st::decode (text.data(), text.size(), out));
    CHECK (out.curves.layer.hit.sample != nullptr);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state3_broken_sample_changes_nothing_in_the_processor")
{
    auto p = makeProcessor();
    makeInteresting (*p);
    const auto before = stateBytes (*p);
    const auto gen = p->takeStore().generation();
    const std::string rows = "<P id=\"length\" v=\"100\"/>";
    for (const std::string sampleJson : { "{\"name\":\"x\",\"sr\":44100,\"b64\":\"!!\"}", "{\"name\":\"x\",\"sr\":100,\"b64\":\"AAAAAAAA\"}", "5" })
    {
        loadBytes (*p, stateXml (attr (specWith (sampleLayer (sampleJson))), "3", rows));
        CHECK (stateBytes (*p) == before);
        CHECK (p->takeStore().generation() == gen);
    }
}

// Rewritten in step 4 (W3-A, PLAN v3.1 C4 and §3): a v1/v2/v3 state is moved to v4 on load. It no longer keeps the step-2
// form (no mark, Curve release); its envelope is fitEnv over the old curve, the mark and the release, the mix is the old one as
// it sounded, and it sounds as step 2 played it except the first 0.5 ms (before the master, see requireSoundsAsBefore).
TEST_CASE_METHOD (PluginTestFixture, "plugin_state3_old_states_load_as_step_2_played_them")
{
    auto expectPlayedAsStep2 = [] (const std::string& text, double length) {
        st::Snapshot snap;
        REQUIRE (st::decode (text.data(), text.size(), snap));
        requireMovedToV4 (text, snap);
        CHECK (snap.curves.layer.hit.sample == nullptr);
        // the old Curve release (100 ms) becomes the time release of v4 (coordinator 2026-12-08): the legacy release rows follow
        CHECK (valueOf (snap, "ampRelMode") == 1.0);
        CHECK (valueOf (snap, "ampRelMs") == valueOf (snap, "envReleaseMs"));
        CHECK (valueOf (snap, "length") == length);

        auto p = makeProcessor();
        loadBytes (*p, text);
        const bd::SoundSpec now = p->currentSpec();
        CHECK (soundText (now) == soundText (bd::plugin::specFromValues4 (snap.curves, valuesOfSnapshot (snap))));
        CHECK (now.release.mode == bd::SoundSpec::Release::Mode::time);   // C5: the release is always by time
        CHECK (now.ampHold == static_cast<int> (now.amp.size()) - 1);
        requireSoundsAsBefore (oldSpecOf (text), now);

        // Saved again it is a v4 state, and that one is stable.
        const auto saved = stateBytes (*p);
        CHECK (saved.rfind ("<Badoom version=\"4\">", 0) == 0);
        auto q = makeProcessor();
        loadBytes (*q, saved);
        CHECK (stateBytes (*q) == saved);
        CHECK (bd::json::write (bd::toJson (q->currentSpec())) == bd::json::write (bd::toJson (now)));
    };

    // The real states saved by the step-2 build (Step2States.h).
    {
        INFO ("real step-2 state: a new instance");
        expectPlayedAsStep2 (bd::test::step2_states::kFresh, 1200);
    }
    {
        INFO ("real step-2 state: every parameter moved, 4 pitch and 5 amp dots");
        expectPlayedAsStep2 (bd::test::step2_states::kInteresting, 777);
    }

    // Extra case: the same by hand, a Spec with curves only and two rows, as version 1 and as version 2.
    const std::string rows = "<P id=\"length\" v=\"777\"/><P id=\"wave\" v=\"2\"/>";
    const std::string v2Spec = "{\"version\":1," + std::string (kCurves) + ",\"length\":777,\"wave\":\"sine\"}";
    for (const char* version : { "1", "2" })
    {
        INFO (version);
        expectPlayedAsStep2 (stateXml (attr (v2Spec), version, rows), 777);
    }

    // A v1/v2 Spec that carries v3 keys anyway: the mark, the shape and the sample are ignored (fitEnv sees no mark and the
    // default shape c -0.3, which becomes the release bend cr).
    const auto sample = makeTestSample (48000, 0.02);
    const std::string stray = specWith ("\"release\":{\"mode\":\"time\",\"ms\":500,\"c\":0.9},"
                                        + sampleLayer ("{\"name\":\"x\",\"sr\":48000,\"b64\":\"" + sample->b64 + "\"}"));
    const std::string strayAmp = "{\"pitch\":[{\"t\":0,\"f\":210,\"c\":0},{\"t\":50,\"f\":60,\"c\":0}],"
                                 "\"amp\":[{\"t\":0,\"g\":1,\"c\":0},{\"t\":200,\"g\":0.9,\"c\":0,\"hold\":true},{\"t\":900,\"g\":0,\"c\":0}],"
                                 "\"release\":{\"mode\":\"time\",\"ms\":500,\"c\":0.9}}";
    for (const auto& specText : { stray, strayAmp })
    {
        const std::string text = stateXml (attr (specText), "2", rows);
        st::Snapshot snap;
        REQUIRE (st::decode (text.data(), text.size(), snap));
        requireMovedToV4 (text, snap);
        CHECK (snap.curves.release.c == -0.3);
        CHECK (valueOf (snap, "envReleaseMs") == 100.0);
        CHECK (snap.curves.layer.hit.sample == nullptr);
    }

    // A v3 state without rows takes the parameter defaults (Time), only v1/v2 are special; moved to v4 as well.
    const std::string v3 = stateXml (attr (v2Spec), "3", "");
    st::Snapshot snap3;
    REQUIRE (st::decode (v3.data(), v3.size(), snap3));
    CHECK (valueOf (snap3, "ampRelMode") == bd::plugin::findParam ("ampRelMode")->def);
    CHECK (valueOf (snap3, "ampRelMs") == bd::plugin::findParam ("ampRelMs")->def);
    requireMovedToV4 (v3, snap3);
}

TEST_CASE ("plugin_state3_codec_big_sample_loads_cut_to_three_seconds_and_resaves_stable")
{
    const auto big = makeTestSample (48000, 5.0, "long");
    REQUIRE (big != nullptr);
    REQUIRE (big->pcm.size() == 240000);

    auto snap = defaultSnapshot();
    snap.curves.layer.hit.sample = big;
    const auto text = st::encode (snap);

    st::Snapshot back;
    REQUIRE (st::decode (text.data(), text.size(), back));
    REQUIRE (back.curves.layer.hit.sample != nullptr);
    CHECK (back.curves.layer.hit.sample->pcm.size() == bd::kMaxSampleFrames);
    CHECK (back.curves.layer.hit.sample->srcSr == 48000);

    const auto again = st::encode (back);
    st::Snapshot back2;
    REQUIRE (st::decode (again.data(), again.size(), back2));
    CHECK (st::encode (back2) == again);
    CHECK (back2.curves.layer.hit.sample->pcm == back.curves.layer.hit.sample->pcm);

    // A long sample at 44.1 kHz is cut after the resample to 48 kHz.
    const auto big44 = makeTestSample (44100, 4.0, "long44");
    auto snap44 = defaultSnapshot();
    snap44.curves.layer.hit.sample = big44;
    const auto text44 = st::encode (snap44);
    st::Snapshot b44;
    REQUIRE (st::decode (text44.data(), text44.size(), b44));
    CHECK (b44.curves.layer.hit.sample->pcm.size() == bd::kMaxSampleFrames);
    const auto again44 = st::encode (b44);
    st::Snapshot b44b;
    REQUIRE (st::decode (again44.data(), again44.size(), b44b));
    CHECK (st::encode (b44b) == again44);
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_state3_fuzz")
{
    auto snap = defaultSnapshot();
    snap.curves.amp = { { 0, 1, 0 }, { 150, 0.8, -0.5 }, { 400, 0.6, 0.2 }, { 900, 0, 0 } };
    snap.curves.ampHold = 2;
    snap.curves.release.c = 0.35;
    snap.curves.layer.hit.sample = makeTestSample (44100, 0.01);
    REQUIRE (snap.curves.layer.hit.sample != nullptr);
    const std::string good = st::encode (snap);

    auto p = makeProcessor();
    makeInteresting (*p);
    const auto before = stateBytes (*p);
    auto q = makeProcessor();

    std::mt19937 rng (20261206);
    std::size_t refused = 0, loaded = 0;
    for (int i = 0; i < 1000; ++i)
    {
        std::string bytes = good;
        const int kind = static_cast<int> (rng() % 4);
        if (kind == 0 || kind == 3)
        {
            const int flips = 1 + static_cast<int> (rng() % 3);
            for (int f = 0; f < flips; ++f)
                bytes[rng() % bytes.size()] = static_cast<char> (rng() & 0xff);
        }
        if (kind == 1 || kind == 3)
            bytes.resize (rng() % bytes.size());
        if (kind == 2)   // flips only inside the Spec attribute (the sample text lives there)
        {
            const auto a = bytes.find ("json=\"") + 6;
            const auto b = bytes.find ("\"/>", a);
            bytes[a + rng() % (b - a)] = static_cast<char> (' ' + rng() % 95);
        }
        INFO ("iteration " << i << " kind " << kind);

        st::Snapshot decoded;
        const bool ok = st::decode (bytes.data(), bytes.size(), decoded);
        if (! ok)
        {
            ++refused;
            if (i % 4 == 0)   // the processor side of a refusal: nothing changes
            {
                loadBytes (*p, bytes);
                REQUIRE (stateBytes (*p) == before);
            }
            continue;
        }
        ++loaded;

        // Codec level: whatever loaded re-saves to a text that loads and re-saves to itself.
        const auto saved = st::encode (decoded);
        st::Snapshot again;
        REQUIRE (st::decode (saved.data(), saved.size(), again));
        REQUIRE (st::encode (again) == saved);

        if (i % 8 == 0)   // processor level: save-load-save is stable
        {
            loadBytes (*q, bytes);
            const auto first = stateBytes (*q);
            auto r = makeProcessor();
            loadBytes (*r, first);
            REQUIRE (stateBytes (*r) == first);
        }
    }
    CHECK (refused > 0);
    CHECK (loaded > 0);
}

// ---- Real step-2 states (Step2States.h: saved by the step-2 build, commit 8282eca) ------------------------------------------

namespace
{
    struct RealState
    {
        const char* name;
        const char* text;
    };

    const RealState kRealStates[] = { { "fresh", bd::test::step2_states::kFresh },
                                      { "interesting", bd::test::step2_states::kInteresting } };

    bool step2Wrote (const std::string& text, const char* id)
    {
        return text.find (std::string ("<P id=\"") + id + "\"") != std::string::npos;
    }

    bool sameCurves (const bd::SoundSpec& a, const bd::SoundSpec& b)
    {
        return a.pitch == b.pitch && a.amp == b.amp && a.ampHold == b.ampHold && a.release.c == b.release.c
               && (a.layer.hit.sample == nullptr) == (b.layer.hit.sample == nullptr);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_step2real_both_states_load")
{
    // What the step-2 build had: 31 parameter rows, nothing of the release and of the layer.
    int rowsOf2 = 0;
    for (const auto& d : bd::plugin::paramDefs())
        rowsOf2 += step2Wrote (bd::test::step2_states::kFresh, d.id) ? 1 : 0;
    REQUIRE (rowsOf2 == 31);

    // The step-2 parameters as step 2 set them (the same values makeInteresting sets in this file).
    auto moved = makeProcessor();
    makeInteresting (*moved);
    auto untouched = makeProcessor();   // the defaults as the host reads them (the atomic is a float)

    for (const auto& real : kRealStates)
    {
        INFO (real.name);
        const std::string text = real.text;
        REQUIRE (text.rfind ("<Badoom version=\"2\">", 0) == 0);
        for (const auto& d : bd::plugin::paramDefs())
            REQUIRE (step2Wrote (text, d.id) == step2Wrote (bd::test::step2_states::kFresh, d.id));

        auto p = makeProcessor();
        loadBytes (*p, text);

        // PLAN v3.1 C4 (W3-A): the state is moved to v4 on load. The 21 rows of step 4 come from fromSpec4 of what step 2
        // played (requireMovedToV4), the curves are the fitted envelope with the mark on the sustain, the release is by time.
        st::Snapshot snap;
        REQUIRE (st::decode (text.data(), text.size(), snap));
        requireMovedToV4 (text, snap);
        const std::size_t first4 = firstStep4Row();

        for (const auto& d : bd::plugin::paramDefs())
        {
            INFO (d.id);
            const auto i = static_cast<std::size_t> (&d - bd::plugin::paramDefs().data());
            if (i >= first4)
                CHECK (getPlain (*p, d.id) == Catch::Approx (snap.values[i].plain).margin (1e-4));
            else if (step2Wrote (text, d.id))
                CHECK (getPlain (*p, d.id) == (std::string_view (real.name) == "fresh" ? getPlain (*untouched, d.id) : getPlain (*moved, d.id)));
            else if (std::string_view (d.id) == "ampRelMode")
                CHECK (getPlain (*p, d.id) == 1.0);   // the old Curve tail becomes time (W3-A, coordinator 2026-12-08)
            else if (std::string_view (d.id) == "ampRelMs")
                CHECK (getPlain (*p, d.id) == 100.0);
            else
                CHECK (getPlain (*p, d.id) == getPlain (*untouched, d.id));   // the layer: off, as in a new instance
        }

        const auto curves = p->curves();
        CHECK (curves.amp == snap.curves.amp);
        CHECK (curves.ampHold == static_cast<int> (curves.amp.size()) - 1);
        CHECK (curves.release.c == -0.3);
        CHECK (curves.layer.hit.sample == nullptr);
        CHECK (p->currentSpec().release.mode == bd::SoundSpec::Release::Mode::time);
    }

    // The distinct values really arrived (not defaults everywhere).
    auto p = makeProcessor();
    loadBytes (*p, bd::test::step2_states::kInteresting);
    CHECK (getPlain (*p, "length") == 777.0);
    CHECK (getPlain (*p, "wave") == 2.0);
    CHECK (getPlain (*p, "subOn") == 0.0);
    CHECK (getPlain (*p, "subDb") == Catch::Approx (-17.3).margin (1e-4));
    CHECK (getPlain (*p, "dirtChar") == 4.0);
    CHECK (getPlain (*p, "outCeiling") == Catch::Approx (-3.4).margin (1e-4));
    CHECK (p->curves().pitch.size() == 4);
    CHECK (p->curves().pitch[0] == bd::Dot { 0, 200, -0.4 });
    CHECK (p->curves().pitch[3] == bd::Dot { 350, 41, 0 });
    // the 5 amp dots of step 2 through fitEnv (v4: zero dot, attack, extra dots, sustain; W3-A)
    CHECK (p->curves().amp == bd::fitEnv (oldSpecOf (bd::test::step2_states::kInteresting)).amp);
}

// Step 4 (W3-A, PLAN v3.1 C4): was "reencoded_as_v3_keeps_all_52_values"; the codec writes version 4 now and a step-2 state is
// moved to v4 on its first load, so the re-encoded state is v4 and keeps all 73 values and the moved curves.
TEST_CASE_METHOD (PluginTestFixture, "plugin_step2real_reencoded_as_v4_keeps_all_values_and_curves")
{
    for (const auto& real : kRealStates)
    {
        INFO (real.name);
        const std::string text = real.text;
        st::Snapshot first;
        REQUIRE (st::decode (text.data(), text.size(), first));
        // A step-2 state decodes to every row of the table (the rows it lacks at their defaults): 73 since step 4.
        REQUIRE (first.values.size() == bd::plugin::kParamCount);

        const auto v3 = st::encode (first);   // the name stays from step 3: it is the v4 text
        CHECK (v3.rfind ("<Badoom version=\"4\">", 0) == 0);
        st::Snapshot second;
        REQUIRE (st::decode (v3.data(), v3.size(), second));
        REQUIRE (second.values.size() == bd::plugin::kParamCount);
        for (std::size_t i = 0; i < bd::plugin::kParamCount; ++i)
        {
            INFO (first.values[i].def->id);
            CHECK (second.values[i].def == first.values[i].def);
            CHECK (second.values[i].plain == first.values[i].plain);
        }
        CHECK (sameCurves (second.curves, first.curves));
        CHECK (st::encode (second) == v3);

        // The same through the processor: load v2, save (v4), load that, curves and the 73 values are the same.
        auto p = makeProcessor();
        loadBytes (*p, text);
        const auto saved = stateBytes (*p);
        CHECK (saved.rfind ("<Badoom version=\"4\">", 0) == 0);
        auto q = makeProcessor();
        loadBytes (*q, saved);
        for (const auto& d : bd::plugin::paramDefs())
        {
            INFO (d.id);
            CHECK (getPlain (*q, d.id) == getPlain (*p, d.id));
        }
        CHECK (sameCurves (q->curves(), p->curves()));
        CHECK (stateBytes (*q) == saved);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "plugin_step2real_fresh_state_plays_like_legacy808_in_curve_mode")
{
    // Step 4 (W3-A, PLAN v3.1 C4, §3): the fresh step-2 state is moved to v4 (fitEnv: a drum, the sustain is the last dot at
    // 0); it no longer plays the legacy808 take bit for bit. It plays exactly the take of its v4 spec, and that spec sounds as
    // legacy808 except the first 0.5 ms (requireSoundsAsBefore: before the master).
    auto p = makeProcessor (48000.0, 512);
    loadBytes (*p, bd::test::step2_states::kFresh);
    REQUIRE (getPlain (*p, "ampRelMode") == 1.0);   // the Curve release moved to time (coordinator 2026-12-08)
    REQUIRE (p->curves().ampHold == static_cast<int> (p->curves().amp.size()) - 1);
    setPlain (*p, "playStyle", 0.0);                // trigger: the whole take plays
    p->pollParams();
    REQUIRE (p->takeStore().renderNow (12));

    // Note 45 = 33 + 12 at sample 50, 1 s of 512-sample blocks.
    const int total = 48000, at = 50;
    std::vector<float> left;
    left.reserve (static_cast<std::size_t> (total));
    juce::AudioBuffer<float> buffer (2, 512);
    for (int pos = 0; pos < total; pos += 512)
    {
        const int len = std::min (512, total - pos);
        juce::MidiBuffer midi;
        if (at >= pos && at < pos + len)
            midi.addEvent (juce::MidiMessage::noteOn (1, 45, (juce::uint8) 100), at - pos);
        buffer.clear();
        juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), 2, len);
        p->processBlock (view, midi);
        left.insert (left.end(), view.getReadPointer (0), view.getReadPointer (0) + len);
    }

    // The take of its own v4 spec, bit for bit; that spec against the step-2 factory: as before but the start.
    requireSoundsAsBefore (bd::legacy808(), p->currentSpec());
    const auto take = bd::buildNoteTake (p->currentSpec(), 12);
    REQUIRE (take->o.size() + static_cast<std::size_t> (at) >= static_cast<std::size_t> (total));
    float worst = 0.0f, peak = 0.0f;
    for (int i = 0; i < total - at; ++i)
    {
        worst = std::max (worst, std::abs (left[static_cast<std::size_t> (at + i)] - take->o[static_cast<std::size_t> (i)]));
        peak = std::max (peak, std::abs (left[static_cast<std::size_t> (at + i)]));
    }
    CHECK (worst == 0.0f);
    CHECK (peak > 0.1f);
}
