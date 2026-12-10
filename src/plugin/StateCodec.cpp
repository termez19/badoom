#include "plugin/StateCodec.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include <juce_core/juce_core.h>

#include "core/json.h"
#include "plugin/SpecParams.h"

namespace bd::plugin::state
{

std::string formatValue (double snapped)
{
    char buf[64];
    std::snprintf (buf, sizeof buf, "%.6g", snapped == 0.0 ? 0.0 : snapped);
    return buf;
}

std::string encode (const Snapshot& snapshot)
{
    // The curves travel alone: every other key of the spec stays at its default, the P rows carry the values.
    // Version 3 adds the hold mark, the release shape c and the layer sample (no row of a parameter holds them). Version 4:
    // amp is the v4 envelope (zero dot, attack, extra dots, sustain = the mark; PLAN v3.1 C2), the new rows carry the rest.
    SoundSpec curves = factory808();
    curves.pitch = snapshot.curves.pitch;
    curves.amp = snapshot.curves.amp;
    curves.ampHold = snapshot.curves.ampHold;
    curves.release.c = snapshot.curves.release.c;
    // Step 5 (decision D1, the version stays 4): the extra release points travel in the same JSON ("pts", written only when
    // there are some, so a state without points is the same bytes as before); decode reads them back through fromJson.
    curves.release.pts = snapshot.curves.release.pts;
    curves.layer.hit.sample = snapshot.curves.layer.hit.sample;

    juce::XmlElement root ("Badoom");
    root.setAttribute ("version", kVersion);
    root.createNewChildElement ("Spec")->setAttribute ("json", juce::String (json::write (toJson (curves))));

    if (snapshot.ui.has)
    {
        auto* ui = root.createNewChildElement ("Ui");
        ui->setAttribute ("w", snapshot.ui.w);
        ui->setAttribute ("h", snapshot.ui.h);
        ui->setAttribute ("snap", snapshot.ui.snap ? 1 : 0);
    }

    std::vector<Value> sorted = snapshot.values;
    std::sort (sorted.begin(), sorted.end(), [] (const Value& a, const Value& b) {
        return std::string_view (a.def->id) < std::string_view (b.def->id);
    });
    for (const auto& v : sorted)
    {
        auto* p = root.createNewChildElement ("P");
        p->setAttribute ("id", v.def->id);
        p->setAttribute ("v", juce::String (formatValue (snapToStep (*v.def, v.plain))));
    }

    return root.toString (juce::XmlElement::TextFormat().withoutHeader().singleLine()).toStdString();
}

bool decode (const void* data, std::size_t size, Snapshot& out)
{
    if (data == nullptr || size == 0 || size > kMaxStateBytes)
        return false;   // empty or over the limit: refused before any copy

    const auto text = juce::String::fromUTF8 (static_cast<const char*> (data), static_cast<int> (size));
    const auto xml = juce::XmlDocument::parse (text);
    if (xml == nullptr || ! xml->hasTagName ("Badoom"))
        return false;

    const int version = xml->getIntAttribute ("version", 0);
    if (version < 1 || version > kVersion)
        return false;

    const auto* spec = xml->getChildByName ("Spec");
    if (spec == nullptr)
        return false;
    std::string error;
    const json::Value raw = json::parse (spec->getStringAttribute ("json").toStdString(), error);
    const json::Value* pitch = raw.find ("pitch");
    const json::Value* amp = raw.find ("amp");
    if (! error.empty() || ! raw.isObject() || pitch == nullptr || ! pitch->isArray() || amp == nullptr || ! amp->isArray())
        return false;

    Snapshot result;
    result.curves = fromJson (raw);

    if (const auto* ui = xml->getChildByName ("Ui"))
    {
        const int w = ui->getIntAttribute ("w", 0), h = ui->getIntAttribute ("h", 0);
        if (ui->hasAttribute ("w") && ui->hasAttribute ("h") && w >= kUiMinW && w <= kUiMaxW && h >= kUiMinH && h <= kUiMaxH)
            result.ui = { true, w, h, ui->getIntAttribute ("snap", 0) != 0 };
    }

    if (version >= 3)
    {
        // A sample that is present but not usable (bad base64, rate out of range, no frames) refuses the whole state (D13).
        const json::Value* layer = raw.find ("layer");
        const json::Value* hit = layer != nullptr ? layer->find ("hit") : nullptr;
        const json::Value* sample = hit != nullptr ? hit->find ("sample") : nullptr;
        if (sample != nullptr && ! sample->isNull() && result.curves.layer.hit.sample == nullptr)
            return false;
    }
    else
    {
        // v1/v2 wrote only pitch and amp: no mark, the default release shape, no sample (as step 2 played them).
        const SoundSpec old = legacy808();
        result.curves.ampHold = -1;
        result.curves.release.c = old.release.c;
        result.curves.layer.hit.sample = nullptr;
    }

    std::vector<double> plain;
    plain.reserve (kParamCount);
    for (const auto& d : paramDefs())
        plain.push_back (d.def);

    if (version < 3)
    {
        // Step 2 had no release parameters: an old state plays the release of its curve, not the new default (owner A1).
        const ParamDef* mode = findParam ("ampRelMode");
        const ParamDef* ms = findParam ("ampRelMs");
        if (mode != nullptr)
            plain[static_cast<std::size_t> (mode - paramDefs().data())] = 0.0;
        if (ms != nullptr)
            plain[static_cast<std::size_t> (ms - paramDefs().data())] = 100.0;
    }

    for (const auto* p : xml->getChildWithTagNameIterator ("P"))
    {
        const ParamDef* def = findParam (p->getStringAttribute ("id").toStdString());
        if (def == nullptr)
            continue;  // a newer writer's parameter
        const std::string s = p->getStringAttribute ("v").trim().toStdString();
        char* end = nullptr;
        const double x = std::strtod (s.c_str(), &end);
        if (s.empty() || end != s.c_str() + s.size() || ! std::isfinite (x))
            return false;
        plain[static_cast<std::size_t> (def - paramDefs().data())] = snapToStep (*def, x);
    }

    if (version < 4)
    {
        // PLAN v3.1 C4: a step 1-3 state plays what the old processor built from it (specFromValues), moved to the v4 form by
        // fromSpec4: the envelope by fitEnv over the old curve, the hold mark and the release, the mix as it sounded. The 21
        // rows of step 4 (the tail of the table, from mixBodyDb on) come from it, and so do the two legacy release rows: a
        // Curve release becomes the time release of the v4 form (ampRelMode time, ampRelMs = envReleaseMs; coordinator
        // 2026-12-08, as a preset load does). Every other older row keeps its stored value (the legacy ones no longer reach
        // the sound, the fine dirt values stay even while dirtFine is off).
        result.curves.release.pts.clear();   // only a step 5 state (v4) holds release points
        std::array<float, kParamCount> old {};
        for (std::size_t i = 0; i < kParamCount; ++i)
            old[i] = static_cast<float> (plain[i]);
        const Spec4 v4 = fromSpec4 (specFromValues (result.curves, old));
        result.curves = v4.curves;
        const auto first4 = static_cast<std::size_t> (findParam ("mixBodyDb") - paramDefs().data());
        for (std::size_t i = first4; i < kParamCount; ++i)
            plain[i] = snapToStep (paramDefs()[i], static_cast<double> (v4.values[i]));   // the float back on its step
        for (const char* id : { "ampRelMode", "ampRelMs" })
        {
            const auto i = static_cast<std::size_t> (findParam (id) - paramDefs().data());
            plain[i] = snapToStep (paramDefs()[i], static_cast<double> (v4.values[i]));
        }
    }

    for (std::size_t i = 0; i < kParamCount; ++i)
        result.values.push_back ({ &paramDefs()[i], plain[i] });
    out = std::move (result);
    return true;
}

} // namespace bd::plugin::state
