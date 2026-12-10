// Preset codec (PLAN 3.3): the page's preset JSON (format 'badoom-preset' v1, bank 'badoom-presets') <-> Preset (a name, a
// SoundSpec and the page-only keys the spec has no place for). The reader is a port of the page's pCanon (synth-fine.html
// 2133-2163) and pImport (2262-2287); the writer keeps the page key order and appends the plugin keys. Pure C++ + std.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "core/json.h"
#include "core/sound_spec.h"

namespace bd {

// extras is null or an object with the page keys the SoundSpec has no place for (all kept as read, written back as they were):
//   "tail"      array of {t, g, c}   the loudness dots before the end was pulled in (page tail)
//   "fineOther" object character id -> {tone, bite, bias, breakup, sub}   dirt.fineOther of the page
//   "bpm"       number 40..240       glide.bpm of the page (the tempo glide.ms was worked out at when glide.sync is on)
struct Preset {
    std::string name;
    SoundSpec spec;
    json::Value extras;
};

constexpr std::size_t kMaxPresetBytes = 16u << 20;  // a text longer than this is refused before it is parsed

struct PresetResult {
    std::vector<Preset> presets;
    std::string err;  // empty = ok; else the reason (page wording), presets is empty
    bool bank = false;  // the text was a list (a bank), also when it holds one preset
};

// A file, an import or a factory text. strict (files, import, factory): the refusals of the page (another format, version
// other than 1, a curve with fewer than 2 or more than 8 dots, a number that is text, a dot or length out of range, times not
// rising, first t not 0, an unknown wave / dirt character / glide mode / glide note / sub octave / play style, a bank with one
// bad preset: "preset N: ...") with the plugin's pitch range 20..5000 Hz instead of the page's 20..2000. Scalar settings inside
// their type but out of range are clamped, as the page does. Not strict: the same structure is needed (an object with a curve
// pitch and a curve amp of 2+ dots), everything else is taken as SoundSpec fromJson takes it (clamp, sort, cut to 8, unknown
// names = defaults, no version check). A JSON with no 'format' that has pitch and amp is a plain SoundSpec named after fileName
// (page: file name without extension and without a 'badoom-' start). Page keys filter / wide / clip at the root go to
// spec.master.filter / wide / out; a 'master' block is read too (the root keys win). A missing release / layer is what
// fromJson gives for them (curve 100 ms -0.3, no hold mark, layer off). The plugin keys mix (object), bend and env (numbers) are
// kept; a wrong type is an error in strict reading.
// With env != 0 the last amp dot is the sustain time (from 1.5 ms): no 30 ms check, length may be longer than that dot.
PresetResult parsePresets(std::string_view text, bool strict, std::string_view fileName = {});

// Page format, key order of pCanon: format, version 1, name, pitch, amp, length, wave, sub, dirt, glide, playStyle, filter,
// wide, clip, outDb; then tail (if in extras), then the plugin keys release and layer, and (only when the spec has them) mix, bend (!= 0) and env (!= 0).
// An amp dot carries "hold": true on the marked dot. The text is compact, the canonical json::write.
std::string presetToJson(const Preset&);
// {format 'badoom-presets', version 1, presets [...]}
std::string bankToJson(const std::vector<Preset>&);

// The 7 factory presets of the page (synth-fine.html:2175-2200) in page order, parsed strictly once.
const std::vector<Preset>& factoryPresets();

// Page pName (:2109): control characters become spaces, runs of spaces become one, trimmed, cut to 32 characters (code points
// here, UTF-16 units on the page), trimmed again. Empty in = empty out.
std::string cleanPresetName(std::string_view);

// Page pKey (:2161): the same sound = the same canonical JSON without the name.
bool sameSound(const Preset&, const Preset&);

// The factory preset texts (factory_presets.cpp): one JSON text per preset, page order. Used by factoryPresets() and tests.
const std::vector<const char*>& factoryPresetTexts();

}  // namespace bd
