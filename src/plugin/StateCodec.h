// Plugin state (PLAN D13): XML <Badoom version="4"><Spec json="..."/><P id=".." v=".."/>...</Badoom>.
// The Spec holds the canonical SoundSpec JSON of the curves (pitch, amp with the hold mark, release.c and the release points, the layer sample); every other value lives in the P rows,
// sorted by id. A P value is the PLAIN value snapped to the parameter step and written with "%.6g" (never the raw
// float or the 0..1 value), so a 1-ulp drift after a load never changes a byte. Pure functions, no processor.
#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "core/sound_spec.h"
#include "plugin/Params.h"

namespace bd::plugin::state
{

// 4 (PLAN v3.1 C4): the amp of the Spec is the v4 envelope and the 73 rows; an older state is moved to it on decode.
inline constexpr int kVersion = 4;

// A state bigger than this is refused by decode before anything is copied (owner decision 2026-12-07). A legal state is < 1 MiB.
inline constexpr std::size_t kMaxStateBytes = 16u << 20;

// The editor size limits (the Ui row is read only inside them).
inline constexpr int kUiMinW = 960, kUiMaxW = 2560, kUiMinH = 600, kUiMaxH = 1792;   // 1792 = 896 x 2, as Editor::kMaxH

// One parameter value, plain units (index for choices and switches), already snapped.
struct Value
{
    const ParamDef* def = nullptr;
    double plain = 0.0;
};

// Everything a state holds. values: one entry per parameter, in paramDefs() order.
struct Snapshot
{
    SoundSpec curves = factory808();   // only pitch, amp, ampHold, release.c, release.pts and layer.hit.sample are used
    std::vector<Value> values;

    // The editor size and the snap switch. Written as <Ui w h snap/> after Spec only when has; a state without it is byte-identical to before.
    struct Ui
    {
        bool has = false;
        int w = 0, h = 0;
        bool snap = false;
    } ui;
};

// Deterministic: the same snapshot gives the same bytes. Values are snapped here, whatever they were.
std::string encode (const Snapshot& snapshot);

// Parses and validates without touching anything. false: not our XML, version < 1 or > kVersion, bad Spec JSON,
// a missing or non-numeric v, a version 3 sample that is present but unusable, a size over kMaxStateBytes. A Ui row with a
// missing or out of range w/h gives ui.has = false and the rest of the state loads. v1/v2: no mark, default c, no sample, and
// ampRelMode Curve + ampRelMs 100 when their rows are missing. Unknown ids are skipped; a parameter that is not listed gets its default.
// v1/v2/v3 (< 4): then moved to the v4 form (PLAN v3.1 C4): curves = fromSpec4 (specFromValues (curves, values)).curves, the
// rows of step 4 and ampRelMode/ampRelMs (a Curve release becomes time) from its values, the other rows as stored.
bool decode (const void* data, std::size_t size, Snapshot& out);

// "%.6g" of a snapped value (the text of the v attribute).
std::string formatValue (double snapped);

} // namespace bd::plugin::state
