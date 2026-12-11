#include "plugin/PresetStore.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>
#include <cstddef>
#include <unordered_map>

#include "core/env_fit.h"
#include "plugin/SpecParams.h"

namespace bd::plugin
{

namespace
{
    constexpr std::size_t kNameMax = 32;     // the page's PNAME (cleanPresetName cuts to it)
    constexpr std::size_t kSlugMax = 40;

    std::string lower (const std::string& s)
    {
        return juce::String::fromUTF8 (s.data(), static_cast<int> (s.size())).toLowerCase().toStdString();
    }

    bool sameName (const std::string& a, const std::string& b) { return lower (a) == lower (b); }

    const PresetEntry* findEntry (const std::vector<PresetEntry>& entries, const std::string& name, bool userOnly)
    {
        for (const auto& e : entries)
            if ((! userOnly || ! e.factory) && sameName (e.preset.name, name))
                return &e;
        return nullptr;
    }

    // A name nobody has: base, base 2, base 3 ... (the page's pFree; the base is cut so that the tag fits in 32 characters).
    // A free name by "taken(name)" (the page's "name 2" ...). Where the list is big the caller passes a set lookup.
    template <typename Taken>
    std::string freeNameBy (const std::string& base, const Taken& taken)
    {
        std::string b = cleanPresetName (base);
        if (b.empty())
            b = "preset";
        if (! taken (b))
            return b;
        const juce::String jb = juce::String::fromUTF8 (b.data(), static_cast<int> (b.size()));
        for (int i = 2; i < 1000; ++i)
        {
            const juce::String tag = " " + juce::String (i);
            const std::string n = (jb.substring (0, static_cast<int> (kNameMax) - tag.length()).trimEnd() + tag).toStdString();
            if (! taken (n))
                return n;
        }
        return b;
    }

    std::string freeName (const std::string& base, const std::vector<PresetEntry>& entries)
    {
        return freeNameBy (base, [&entries] (const std::string& n) { return findEntry (entries, n, false) != nullptr; });
    }

    bool readText (const juce::File& f, std::string& text, std::string& why)
    {
        if (! f.existsAsFile())
        {
            why = "not a file";
            return false;
        }
        const juce::int64 size = f.getSize();
        if (size < 0 || static_cast<std::uint64_t> (size) > kMaxPresetBytes)
        {
            why = "too big (over 16 MiB)";
            return false;
        }
        juce::MemoryBlock block;
        if (! f.loadFileAsData (block))
        {
            why = "cannot be read";
            return false;
        }
        text.assign (static_cast<const char*> (block.getData()), block.getSize());
        return true;
    }

    // The text a preset is stored as. It must read back: a snapshot that would write an unreadable file is refused here.
    bool encodePreset (const Preset& p, std::string& text, std::string& why)
    {
        text = presetToJson (p);
        if (text.size() > kMaxPresetBytes)
        {
            why = "the preset is too big (over 16 MiB)";
            return false;
        }
        const PresetResult back = parsePresets (text, true);
        if (! back.err.empty() || back.presets.size() != 1)
        {
            why = "the preset cannot be stored: " + back.err;
            return false;
        }
        return true;
    }

    std::string inQuotes (const std::string& name) { return "\"" + name + "\""; }

    // The index of the factory preset this is (the same name, case ignored, and the same sound), or -1. A factory preset has no
    // env mark; a user preset saved from the plugin has it. A page file of another name is a user preset (fitEnv, its dots stay).
    int factoryIndexOf (const Preset& preset)
    {
        if (preset.spec.env >= 1)
            return -1;
        const auto& f = factoryPresets();
        for (std::size_t i = 0; i < f.size(); ++i)
            if (sameName (preset.name, f[i].name) && sameSound (preset, f[i]))
                return static_cast<int> (i);
        return -1;
    }
}

// ---------------------------------------------------------------------------------------------------------------------

state::Snapshot toSnapshot (const Preset& preset, const state::Snapshot& current)
{
    std::size_t monoIx = 0;
    double mono = 0.0;
    {
        const ParamDef* d = findParam ("wideMonoCheck");
        monoIx = static_cast<std::size_t> (d - paramDefs().data());
        mono = d->def;
        for (const auto& v : current.values)
            if (v.def != nullptr && std::string_view (v.def->id) == "wideMonoCheck")
                mono = v.plain;
    }

    // PLAN v3.1 C4: a preset without the env mark (factory, page, step 1-3) gets the envelope by fitEnv and the mix as it
    // sounded; a preset with the mark is taken as it is (fromSpec4).
    SoundSpec spec = preset.spec;
    spec.master.wide.monoCheck = mono >= 0.5;
    Spec4 v4 = fromSpec4 (spec);
    // Step 5 (three nodes): a FACTORY preset of the page opens with attack, hold and release and no extra dots. Start 808
    // takes the envelope of defaultSpec4; the others are fitted to three nodes (envFit3). User presets and the owner's
    // factory presets (with the env mark, factoryIndexOf -1) keep their dots.
    if (const int fi = factoryIndexOf (preset); fi >= 0)
    {
        SoundSpec& c = v4.curves;
        if (sameName (factoryPresets()[static_cast<std::size_t> (fi)].name, "Start 808"))
        {
            const SoundSpec d = defaultSpec4();
            c.amp = d.amp;
            c.ampHold = d.ampHold;
            c.release = d.release;
            c.length = d.length;
        }
        else
            envFit3 (c);
        v4 = fromSpec4 (c);   // env is 1 now: taken as it is, the 73 values are made from the three nodes
    }
    state::Snapshot out;
    out.curves = std::move (v4.curves);
    auto& values = v4.values;
    values[monoIx] = mono >= 0.5 ? 1.0f : 0.0f;
    out.values.reserve (kParamCount);
    for (std::size_t i = 0; i < kParamCount; ++i)
        out.values.push_back ({ &paramDefs()[i], static_cast<double> (values[i]) });
    out.ui = current.ui;
    return out;
}

Preset fromSnapshot (const std::string& name, const state::Snapshot& snapshot)
{
    std::array<float, kParamCount> values {};
    for (std::size_t i = 0; i < kParamCount; ++i)
        values[i] = static_cast<float> (paramDefs()[i].def);
    for (const auto& v : snapshot.values)
        if (v.def != nullptr)
            if (const ParamDef* d = findParam (v.def->id))
                values[static_cast<std::size_t> (d - paramDefs().data())] = static_cast<float> (v.plain);

    Preset p;
    p.name = cleanPresetName (name);
    p.spec = specFromValues4 (snapshot.curves, values);   // the v4 plugin path: env mark, mix, bend (PLAN v3.1 C5)
    return p;
}

// ---------------------------------------------------------------------------------------------------------------------

juce::File PresetStore::defaultDirectory()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Badoom").getChildFile ("Presets");
}

PresetStore::PresetStore (juce::File directory) : dir_ (std::move (directory)) {}

std::string PresetStore::slug (const std::string& name)
{
    std::string out;
    bool dash = false;
    for (const char ch : name)
    {
        const auto c = static_cast<unsigned char> (ch);
        char k = 0;
        if (c >= 'a' && c <= 'z') k = static_cast<char> (c);
        else if (c >= 'A' && c <= 'Z') k = static_cast<char> (c - 'A' + 'a');
        else if (c >= '0' && c <= '9') k = static_cast<char> (c);
        if (k != 0)
        {
            out.push_back (k);
            dash = false;
        }
        else if (! dash && ! out.empty())
        {
            out.push_back ('-');
            dash = true;
        }
    }
    if (out.size() > kSlugMax)
        out.resize (kSlugMax);
    while (! out.empty() && out.back() == '-')
        out.pop_back();
    return out.empty() ? std::string ("preset") : out;
}

std::string PresetStore::exportFileName (const std::string& presetName)
{
    return "badoom-" + slug (presetName) + ".json";
}

PresetListing PresetStore::list() const
{
    PresetListing out;
    for (const Preset& p : factoryPresets())
        out.entries.push_back ({ p, true, {} });
    if (! dir_.isDirectory())
        return out;

    auto files = dir_.findChildFiles (juce::File::findFiles, false, "badoom-*.json");
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName() < b.getFileName(); });

    std::vector<PresetEntry> user;
    for (const juce::File& f : files)
    {
        const std::string fname = f.getFileName().toStdString();
        std::string text, why;
        if (! readText (f, text, why))
        {
            out.warnings.push_back (fname + ": " + why);
            continue;
        }
        PresetResult r = parsePresets (text, true, fname);
        if (! r.err.empty())
        {
            out.warnings.push_back (fname + ": " + r.err);
            continue;
        }
        if (r.presets.size() != 1)
        {
            out.warnings.push_back (fname + ": holds " + std::to_string (r.presets.size()) + " presets, a preset file holds one");
            continue;
        }
        Preset& p = r.presets[0];
        if (findEntry (out.entries, p.name, false) != nullptr || findEntry (user, p.name, false) != nullptr)
        {
            out.warnings.push_back (fname + ": the name " + inQuotes (p.name) + " is taken, the file is not listed");
            continue;
        }
        user.push_back ({ std::move (p), false, f });
    }
    std::stable_sort (user.begin(), user.end(), [] (const PresetEntry& a, const PresetEntry& b) {
        const int c = juce::String (a.preset.name).compareIgnoreCase (juce::String (b.preset.name));
        return c < 0;
    });
    for (auto& e : user)
        out.entries.push_back (std::move (e));
    return out;
}

bool PresetStore::writeFile (const juce::File& target, const std::string& text, std::string& why) const
{
    if (target == juce::File())
    {
        why = "too many presets with this name";
        return false;
    }
    const juce::File parent = target.getParentDirectory();
    if (! parent.isDirectory() && ! parent.createDirectory().wasOk())
    {
        why = "cannot make the folder";
        return false;
    }
    if (target.isDirectory())
    {
        why = "that is a folder";
        return false;
    }
    const juce::File tmp = parent.getNonexistentChildFile (".badoom-tmp", ".part", false);
    bool written = false;
    {
        juce::FileOutputStream out (tmp);
        if (! out.openedOk())
        {
            why = "cannot write there";
            return false;
        }
        out.write (text.data(), text.size());
        out.flush();
        written = out.getStatus().wasOk();
    }
    if (! written)
    {
        tmp.deleteFile();
        why = "cannot write there (disk full?)";
        return false;
    }
    if (! tmp.replaceFileIn (target))
    {
        tmp.deleteFile();
        why = "cannot write there";
        return false;
    }
    return true;
}

juce::File PresetStore::freeFileFor (const std::string& name, const juce::File& own) const
{
    const std::string base = slug (name);
    juce::File f = dir_.getChildFile ("badoom-" + juce::String (base) + ".json");
    for (int i = 2; (f.exists() && f != own) && i < 10000; ++i)
        f = dir_.getChildFile ("badoom-" + juce::String (base) + "-" + juce::String (i) + ".json");
    if (f.exists() && f != own)
        return {};   // every name is taken: writeFile refuses an empty target, nothing is overwritten
    return f;
}

StoreResult PresetStore::save (const std::string& name, const state::Snapshot& snapshot, bool replace)
{
    StoreResult r;
    const std::string n = cleanPresetName (name);
    if (n.empty())
    {
        r.message = "type a name first";
        return r;
    }
    const PresetListing listing = list();
    if (const PresetEntry* f = findEntry (listing.entries, n, false); f != nullptr && f->factory)
    {
        r.message = inQuotes (f->preset.name) + " is a factory preset: those stay as they are. pick another name";
        return r;
    }
    const PresetEntry* mine = findEntry (listing.entries, n, true);
    if (mine != nullptr && ! replace)
    {
        r.taken = true;
        r.name = mine->preset.name;
        r.message = inQuotes (mine->preset.name) + " is taken: press again to replace it";
        return r;
    }
    const Preset p = fromSnapshot (n, snapshot);
    std::string text, why;
    if (! encodePreset (p, text, why))
    {
        r.message = why;
        return r;
    }
    const juce::File target = mine != nullptr ? mine->file : freeFileFor (p.name);
    if (! writeFile (target, text, why))
    {
        r.message = why;
        return r;
    }
    r.ok = true;
    r.name = p.name;
    r.message = std::string (mine != nullptr ? "replaced " : "saved ") + inQuotes (p.name);
    return r;
}

StoreResult PresetStore::rename (const std::string& from, const std::string& to)
{
    StoreResult r;
    const std::string n = cleanPresetName (to);
    const PresetListing listing = list();
    const PresetEntry* me = findEntry (listing.entries, from, true);
    if (me == nullptr)
    {
        r.message = inQuotes (from) + " is not one of yours";
        return r;
    }
    if (n.empty())
    {
        r.message = "type a name first";
        return r;
    }
    const PresetEntry* other = findEntry (listing.entries, n, false);
    if (other != nullptr && other != me)
    {
        r.message = inQuotes (other->preset.name) + " is taken: pick another name";
        return r;
    }
    r.name = n;
    if (me->preset.name == n)
    {
        r.ok = true;
        r.message = inQuotes (n) + " is the name already";
        return r;
    }
    Preset p = me->preset;
    p.name = n;
    std::string text, why;
    if (! encodePreset (p, text, why))
    {
        r.message = why;
        return r;
    }
    const juce::File target = freeFileFor (n, me->file);
    if (! writeFile (target, text, why))
    {
        r.message = why;
        return r;
    }
    if (target != me->file)
        me->file.deleteFile();
    r.ok = true;
    r.message = inQuotes (me->preset.name) + " is now " + inQuotes (n);
    return r;
}

StoreResult PresetStore::remove (const std::string& name)
{
    StoreResult r;
    const PresetListing listing = list();
    const PresetEntry* me = findEntry (listing.entries, name, true);
    if (me == nullptr)
    {
        r.message = inQuotes (name) + " is not one of yours";
        return r;
    }
    if (! me->file.deleteFile())
    {
        r.message = "cannot delete the file";
        return r;
    }
    lastRemoved_ = me->preset;
    r.ok = true;
    r.name = me->preset.name;
    r.message = "deleted " + inQuotes (me->preset.name);
    return r;
}

StoreResult PresetStore::putBack()
{
    StoreResult r;
    if (! lastRemoved_)
    {
        r.message = "nothing to put back";
        return r;
    }
    const PresetListing listing = list();
    Preset p = *lastRemoved_;
    p.name = freeName (p.name, listing.entries);
    std::string text, why;
    if (! encodePreset (p, text, why) || ! writeFile (freeFileFor (p.name), text, why))
    {
        r.message = why;
        return r;
    }
    lastRemoved_.reset();
    r.ok = true;
    r.name = p.name;
    r.message = inQuotes (p.name) + " is back";
    return r;
}

ImportResult PresetStore::importFile (const juce::File& file)
{
    ImportResult r;
    const std::string who = file.getFileName().toStdString() + ": ";
    std::string text, why;
    if (! readText (file, text, why))
    {
        r.message = who + why + ". nothing changed";
        return r;
    }
    PresetResult parsed = parsePresets (text, true, file.getFileName().toStdString());
    if (! parsed.err.empty())
    {
        r.message = who + parsed.err + ". nothing changed";
        return r;
    }

    std::vector<PresetEntry> known = list().entries;
    // lower case name -> place in known (the first one): a lookup per preset, not a walk over the whole list (a bank can be big)
    std::unordered_map<std::string, std::size_t> byName;
    byName.reserve (known.size() + parsed.presets.size());
    for (std::size_t i = 0; i < known.size(); ++i)
        byName.emplace (lower (known[i].preset.name), i);
    const auto taken = [&byName] (const std::string& n) { return byName.count (lower (n)) != 0; };

    std::optional<Preset> first;
    for (Preset& p : parsed.presets)
    {
        if (stop_.load (std::memory_order_relaxed))
        {
            r.message = who + "stopped" + (r.added > 0 ? ". " + std::to_string (r.added) + " came in before it" : std::string());
            return r;
        }
        if (const auto it = byName.find (lower (p.name)); it != byName.end())
        {
            const PresetEntry* twin = &known[it->second];
            if (sameSound (twin->preset, p))
            {
                ++r.same;
                if (! first)
                    first = twin->preset;
                continue;
            }
            p.name = freeNameBy (p.name, taken);
        }
        std::string text2, why2;
        const juce::File target = freeFileFor (p.name);
        if (! encodePreset (p, text2, why2) || ! writeFile (target, text2, why2))
        {
            r.message = who + why2 + (r.added > 0 ? ". " + std::to_string (r.added) + " came in before it" : std::string());
            return r;
        }
        byName.emplace (lower (p.name), known.size());
        known.push_back ({ p, false, target });
        ++r.added;
        if (! first)
            first = p;
    }
    r.ok = true;
    const bool single = ! parsed.bank;
    if (single && first)
        r.toLoad = first;
    if (single && first)
        r.message = who + (r.added > 0 ? "imported " + inQuotes (first->name) : inQuotes (first->name) + " is here already: loaded");
    else
        r.message = who + "imported " + std::to_string (r.added) + (r.same > 0 ? ", " + std::to_string (r.same) + " here already" : std::string());
    return r;
}

StoreResult PresetStore::exportOne (const std::string& name, const juce::File& target) const
{
    StoreResult r;
    const PresetListing listing = list();
    const PresetEntry* e = findEntry (listing.entries, name, false);
    if (e == nullptr)
    {
        r.message = inQuotes (name) + " is not in the list";
        return r;
    }
    const juce::File out = target.isDirectory() ? target.getChildFile (exportFileName (e->preset.name)) : target;
    std::string why;
    if (! writeFile (out, presetToJson (e->preset), why))
    {
        r.message = why;
        return r;
    }
    r.ok = true;
    r.name = e->preset.name;
    r.message = "exported " + inQuotes (e->preset.name) + " as a .json file";
    return r;
}

StoreResult PresetStore::exportAll (const juce::File& target) const
{
    StoreResult r;
    const PresetListing listing = list();
    std::vector<Preset> mine;
    for (const auto& e : listing.entries)
        if (! e.factory)
            mine.push_back (e.preset);
    if (mine.empty())
    {
        r.message = "nothing of yours to export yet: save a preset first";
        return r;
    }
    const juce::File out = target.isDirectory() ? target.getChildFile (kBankFileName) : target;
    std::string why;
    if (! writeFile (out, bankToJson (mine), why))
    {
        r.message = why;
        return r;
    }
    r.ok = true;
    r.message = "exported your " + std::to_string (mine.size()) + (mine.size() == 1 ? " preset" : " presets") + " as one .json file";
    return r;
}

} // namespace bd::plugin
