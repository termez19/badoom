// PresetStore (PLAN 3.10): the presets of the plugin. The 7 factory presets (core, read only) and the user's presets, one file
// each, badoom-<slug>.json, in a folder (default ~/Library/Application Support/Badoom/Presets, made on the first save). Also
// the two ways between a Preset and what the plugin holds (toSnapshot / fromSnapshot).
//
// Threads: one thread at a time (the message thread or one background job); the store keeps no locks. It does file IO, so the
// panel calls it from a background job where a folder may be big. Nothing here throws on a bad file: it is a warning.
// Messages are the text the panel shows (the page's wording, lower case, short).
#pragma once

#include <atomic>
#include <optional>
#include <string>
#include <vector>

#include <juce_core/juce_core.h>

#include "core/preset.h"
#include "plugin/StateCodec.h"

namespace bd::plugin
{

// toSnapshot: what loading a preset gives the processor (curves + the 73 values; Processor::applySnapshot takes it). Every
// parameter comes from the preset's spec by fromSpec4 (SpecParams, PLAN v3.1 C4): a preset without the env mark (factory,
// page, step 1-3) gets the envelope by fitEnv over its old curve and release, and the mix as it sounded (the legacy rules of
// the codec first: no release = curve 100 ms, c -0.3, no S mark; no layer = noise 0, hit off, no sample, follow off); a
// preset with the mark is taken as it is. The only
// value that stays as it is: wideMonoCheck (from current; a preset has none). outDb is the preset's (the page writes 0).
// The Ui part of the result is current's. current without values = the parameter defaults.
state::Snapshot toSnapshot (const Preset& preset, const state::Snapshot& current);
// What a save writes: the name (cleaned) with specFromValues4 of the snapshot (curves + values: env mark, mix, bend).
// extras stay empty.
Preset fromSnapshot (const std::string& name, const state::Snapshot& snapshot);

struct PresetEntry
{
    Preset preset;
    bool factory = true;
    juce::File file;           // user presets: the file; factory: not set
};

struct PresetListing
{
    std::vector<PresetEntry> entries;     // factory first (page order), then the user's, sorted by name, case ignored
    std::vector<std::string> warnings;    // "<file name>: <why>" for every file that could not be used
};

struct StoreResult
{
    bool ok = false;
    bool taken = false;     // save without replace: a preset of the user's has this name (the panel asks once, then saves with replace)
    std::string message;    // what to show (ok or not)
    std::string name;       // the preset the call ended with (save, rename, putBack)
};

struct ImportResult
{
    bool ok = false;
    int added = 0;          // presets that came in
    int same = 0;           // presets that were here already (same name, same sound)
    std::string message;
    std::optional<Preset> toLoad;   // a file with ONE preset: that preset (new, or the one that was here already); else empty
};

class PresetStore
{
public:
    // ~/Library/Application Support/Badoom/Presets (juce userApplicationDataDirectory).
    static juce::File defaultDirectory();
    explicit PresetStore (juce::File directory = defaultDirectory());

    const juce::File& directory() const noexcept { return dir_; }

    // The page file names: badoom-<slug>.json and badoom-presets.json. The slug is lower case a-z 0-9 and single dashes only
    // (no path separator, no dot), at most 40 characters; nothing left = "preset".
    static std::string slug (const std::string& name);
    static std::string exportFileName (const std::string& presetName);
    static constexpr const char* kBankFileName = "badoom-presets.json";

    // Reads the folder (a missing folder = only the factory presets, no warning). A file over kMaxPresetBytes is not read.
    PresetListing list() const;

    // Writes the preset of the snapshot under name. Refused: empty name, a factory name, a taken name (the user's, case
    // ignored) unless replace. Atomic (temp file in the folder, then moved over). Creates the folder.
    StoreResult save (const std::string& name, const state::Snapshot& snapshot, bool replace);
    // A preset of the user's only. The name must be free (a change of letter case of its own name is fine).
    StoreResult rename (const std::string& from, const std::string& to);
    // A preset of the user's only; the last removed one is kept in memory for putBack.
    StoreResult remove (const std::string& name);
    bool canPutBack() const noexcept { return lastRemoved_.has_value(); }
    // Writes the last removed preset again (a free name if its own is taken now: name 2).
    StoreResult putBack();

    // A file of one preset or a bank. Nothing changes when the file is bad (> kMaxPresetBytes, not readable, not a preset
    // file). A name taken by another sound = "name 2" ...; the same sound under the same name is not added again.
    ImportResult importFile (const juce::File& file);
    // Any thread: while on, an importFile stops before the next preset of its file (what came in stays).
    void setStop (bool on) noexcept { stop_.store (on, std::memory_order_relaxed); }

    // target is a file, or a folder (then the page file name is added). Factory presets can be exported too.
    StoreResult exportOne (const std::string& name, const juce::File& target) const;
    // The user's presets as one bank. Nothing of the user's = refused.
    StoreResult exportAll (const juce::File& target) const;

private:
    bool writeFile (const juce::File& target, const std::string& text, std::string& why) const;
    // badoom-<slug>.json, or badoom-<slug>-2.json ... when that file is there already; `own` (a file of the preset itself) counts as free.
    juce::File freeFileFor (const std::string& name, const juce::File& own = {}) const;

    juce::File dir_;
    std::optional<Preset> lastRemoved_;
    std::atomic<bool> stop_ { false };
};

} // namespace bd::plugin
