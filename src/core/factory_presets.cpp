// The 7 factory presets of the page (synth-fine.html:2177-2192, pMk + pCanon) as the texts pCanon gives for them: every key the
// page fills in (glide sync false, note 1/16, bpm 120, filter, wide and clip at their defaults, outDb 0) is written out. They
// are read once with the strict reader, so a typo here is a test failure, not a quiet default.
#include "core/preset.h"

namespace bd {

const std::vector<const char*>& factoryPresetTexts() {
    static const std::vector<const char*> texts = {
        // Start 808 (synth-fine.html:2178-2179)
        R"json({"format":"badoom-preset","version":1,"name":"Start 808","pitch":[{"t":0,"f":110,"c":-0.55},{"t":60,"f":60,"c":-0.35},{"t":200,"f":55,"c":0}],"amp":[{"t":0,"g":1,"c":0},{"t":200,"g":0.9,"c":-0.2},{"t":820,"g":0.32,"c":-0.3},{"t":1200,"g":0,"c":0}],"length":1200,"wave":"sine","sub":{"on":true,"db":-6,"octave":0},"dirt":{"amount":0,"character":"torn","fine":null},"glide":{"mode":"legato","ms":90,"sync":false,"note":"1/16","bpm":120},"playStyle":"note","filter":{"amount":0,"slope":12,"res":0,"keepSub":false},"wide":{"amount":0,"xover":1500},"clip":{"push":0,"mode":"limit","knee":0.35,"release":60,"ceiling":-0.3},"outDb":0})json",
        // Knock (synth-fine.html:2180-2181)
        R"json({"format":"badoom-preset","version":1,"name":"Knock","pitch":[{"t":0,"f":240,"c":-0.6},{"t":35,"f":62,"c":-0.3},{"t":120,"f":49,"c":0}],"amp":[{"t":0,"g":1,"c":0},{"t":60,"g":0.85,"c":-0.2},{"t":170,"g":0.25,"c":-0.3},{"t":260,"g":0,"c":0}],"length":260,"wave":"sine","sub":{"on":false,"db":-6,"octave":0},"dirt":{"amount":0.18,"character":"ember","fine":null},"glide":{"mode":"off","ms":90,"sync":false,"note":"1/16","bpm":120},"playStyle":"trigger","filter":{"amount":0,"slope":12,"res":0,"keepSub":false},"wide":{"amount":0,"xover":1500},"clip":{"push":0.17,"mode":"clip","knee":0.5,"release":60,"ceiling":-0.3},"outDb":0})json",
        // Longboat (synth-fine.html:2182-2183)
        R"json({"format":"badoom-preset","version":1,"name":"Longboat","pitch":[{"t":0,"f":98,"c":-0.5},{"t":70,"f":49,"c":-0.3},{"t":2400,"f":43.65,"c":0.25}],"amp":[{"t":0,"g":1,"c":0},{"t":300,"g":0.92,"c":-0.15},{"t":1700,"g":0.5,"c":-0.25},{"t":2400,"g":0,"c":0}],"length":2400,"wave":"sine","sub":{"on":true,"db":-3,"octave":0},"dirt":{"amount":0.15,"character":"ember","fine":null},"glide":{"mode":"always","ms":220,"sync":false,"note":"1/16","bpm":120},"playStyle":"note","filter":{"amount":0,"slope":12,"res":0,"keepSub":false},"wide":{"amount":0,"xover":1500},"clip":{"push":0,"mode":"limit","knee":0.35,"release":60,"ceiling":-0.3},"outDb":0})json",
        // Blown Cone (synth-fine.html:2184-2185)
        R"json({"format":"badoom-preset","version":1,"name":"Blown Cone","pitch":[{"t":0,"f":130,"c":-0.55},{"t":55,"f":58,"c":-0.35},{"t":220,"f":51.91,"c":0}],"amp":[{"t":0,"g":1,"c":0},{"t":240,"g":0.95,"c":-0.1},{"t":900,"g":0.5,"c":-0.3},{"t":1400,"g":0,"c":0}],"length":1400,"wave":"sine","sub":{"on":true,"db":-6,"octave":0},"dirt":{"amount":0.62,"character":"torn","fine":null},"glide":{"mode":"legato","ms":90,"sync":false,"note":"1/16","bpm":120},"playStyle":"note","filter":{"amount":0,"slope":12,"res":0,"keepSub":false},"wide":{"amount":0,"xover":1500},"clip":{"push":0,"mode":"limit","knee":0.35,"release":60,"ceiling":-0.3},"outDb":0})json",
        // Concrete (synth-fine.html:2186-2187)
        R"json({"format":"badoom-preset","version":1,"name":"Concrete","pitch":[{"t":0,"f":320,"c":-0.7},{"t":28,"f":70,"c":-0.4},{"t":140,"f":51,"c":0}],"amp":[{"t":0,"g":1,"c":0},{"t":90,"g":1,"c":0},{"t":300,"g":0.55,"c":-0.35},{"t":430,"g":0,"c":0}],"length":430,"wave":"sine","sub":{"on":false,"db":-6,"octave":0},"dirt":{"amount":0.3,"character":"fist","fine":null},"glide":{"mode":"off","ms":90,"sync":false,"note":"1/16","bpm":120},"playStyle":"trigger","filter":{"amount":0,"slope":12,"res":0,"keepSub":false},"wide":{"amount":0,"xover":1500},"clip":{"push":0.55,"mode":"clip","knee":0.08,"release":60,"ceiling":-0.3},"outDb":0})json",
        // Wide Rust (synth-fine.html:2188-2189)
        R"json({"format":"badoom-preset","version":1,"name":"Wide Rust","pitch":[{"t":0,"f":180,"c":-0.5},{"t":45,"f":60,"c":-0.3},{"t":160,"f":46.25,"c":0}],"amp":[{"t":0,"g":1,"c":0},{"t":120,"g":0.9,"c":-0.2},{"t":420,"g":0.4,"c":-0.3},{"t":640,"g":0,"c":0}],"length":640,"wave":"sine","sub":{"on":true,"db":-9,"octave":0},"dirt":{"amount":0.6,"character":"damn","fine":{"tone":0.8}},"glide":{"mode":"legato","ms":60,"sync":false,"note":"1/16","bpm":120},"playStyle":"note","filter":{"amount":0,"slope":12,"res":0,"keepSub":false},"wide":{"amount":1,"xover":300},"clip":{"push":0.2,"mode":"both","knee":0.35,"release":60,"ceiling":-0.3},"outDb":0})json",
        // One Shot (synth-fine.html:2190-2191)
        R"json({"format":"badoom-preset","version":1,"name":"One Shot","pitch":[{"t":0,"f":200,"c":-0.6},{"t":40,"f":65,"c":-0.3},{"t":150,"f":55,"c":0}],"amp":[{"t":0,"g":1,"c":0},{"t":80,"g":0.8,"c":-0.25},{"t":320,"g":0.3,"c":-0.3},{"t":520,"g":0,"c":0}],"length":520,"wave":"triangle","sub":{"on":true,"db":-12,"octave":0},"dirt":{"amount":0.22,"character":"damn","fine":null},"glide":{"mode":"off","ms":90,"sync":false,"note":"1/16","bpm":120},"playStyle":"trigger","filter":{"amount":-0.3,"slope":12,"res":0.15,"keepSub":false},"wide":{"amount":0,"xover":1500},"clip":{"push":0,"mode":"limit","knee":0.35,"release":60,"ceiling":-0.3},"outDb":0})json",
    };
    return texts;
}

const std::vector<Preset>& factoryPresets() {
    static const std::vector<Preset> list = [] {
        std::vector<Preset> out;
        for (const char* text : factoryPresetTexts()) {
            PresetResult r = parsePresets(text, true);
            if (!r.err.empty() || r.presets.size() != 1) continue;  // never: the tests read every text and count the result
            out.push_back(std::move(r.presets[0]));
        }
        return out;
    }();
    return list;
}

}  // namespace bd
