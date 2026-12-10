#pragma once
// The amp envelope of v4 (PLAN C2, C4): a port of fitEnv / envInsert / envRemove of the mockup (part2.html:49-67).
// The envelope is stored in the existing SoundSpec fields: amp = [{0,0,ca}, attack{ta,ga,c}, extra dots 0..5 {t,g,c},
// sustain{ts,gs,0}] (2..8 dots, v = gain, c = the bend of the segment that leaves the dot), ampHold = the last index,
// release = {time, ms 0.5..4000, c = the bend of the release}. Pure std, no JUCE.
#include <vector>

#include "core/kick_params.h"
#include "core/sound_spec.h"

namespace bd {

constexpr int kEnvMid = 5;          // extra dots between attack and sustain (the mockup has 6, normalize cuts amp to 8 dots)
// Extra dots in all (the fall plus the release slope) of the three-node model: 6. The fall alone keeps max 5 (kEnvMid),
// because the amp list is capped at 8 dots (zero, attack, 5 extra, hold).
constexpr int kEnvMaxExtra = 6;
constexpr double kEnvGap = 1.0;     // ms between neighbouring dots
constexpr std::size_t kEnvMaxDots = 8;
constexpr double kEnvAttackMin = 0.5, kEnvAttackMax = 2000, kEnvAttackLevelMin = 0.01;
constexpr double kEnvSustainMin = 1.5, kEnvSustainMax = 3000;
constexpr double kEnvReleaseMin = 0.5, kEnvReleaseMax = 4000, kEnvReleaseDefault = 100, kEnvReleaseCDefault = -0.3;

enum class EnvFitMode { guess, drum, sustain };  // guess: the rule of the mockup (drum = ends at 0 with the old mark early)

struct EnvFit {
    std::vector<Dot> amp;  // see above
    int hold = 1;          // amp.size() - 1
    SoundSpec::Release release;  // mode time
};

// The old model (amp dots, the index of the hold dot, the release time and bend; relMs <= 0 / relC > 1 = not given: 100 ms,
// -0.3) -> the new one. hold is clamped to 1..n-1. Rules: the first dot becomes the attack (>= 0.5 ms; a first dot with g < 0.01
// and a dot after it: the next dot is the attack and the first one's c becomes ca); the dots up to the old mark are extra dots;
// drum (mode drum, or guess: the last g < 0.02 and the mark before 35 % of the end): the sustain dot is the LAST dot at level 0
// and the old mark becomes an extra dot; otherwise the sustain dot is the old mark dot (c 0). Dots over 5 extra are removed by
// the smallest deviation from the straight line through the neighbours (the bends add up).
EnvFit fitEnv(const std::vector<Dot>& amp, int hold, double relMs, double relC, EnvFitMode mode = EnvFitMode::guess);

// From a spec: applyLength(spec, spec.length) (the dots only moved), the hold = spec.ampHold, or (no mark) the last dot not
// after the old holdPoint rule (the page rule on the amp curve alone); release = the time mode ms and c, else 100 ms and -0.3.
EnvFit fitEnv(const SoundSpec& spec, EnvFitMode mode = EnvFitMode::guess);

// The level of the amp curve at t (ms): 0 at t <= 0 (the curve starts at 0), then the dots with their bends (evalRaw).
double envLevel(const std::vector<Dot>& amp, double t);

// A dot at time t on the line between two dots after the attack: the bend of the segment is split EXACTLY (cL = c*x,
// cR = c*(1-x), x = how far along in time) and the level is the line's, so the line does not move (< 1e-9). No rounding here
// (the editor rounds t). Returns the new index, or -1 (8 dots already, t not inside a segment with 1 ms to both neighbours,
// the first segment 0 -> attack never gets a dot).
int envInsert(std::vector<Dot>& amp, double t);

// Removes the extra dot i (2..size-2: never the zero dot, the attack, the sustain dot): the two bends add up, clamped to -1..1.
bool envRemove(std::vector<Dot>& amp, int i);

// Any amp curve -> the three nodes (the mockup envFit3, part2.html:82-86), on the v4 layout amp = [zero, attack, extras..., hold]
// (ampHold = the last). The attack and hold dots stay as they are, every dot between them goes, and ONE bend c of the attack dot
// (amp[1].c) is fitted by least squares over 95 places (x = j/96, j = 1..95: the old level against a + (h - a) * curveY(x, c),
// c from -1 to 1 step 0.01). Afterwards ampHold = 2. The zero dot bend (before the attack) and the release stay. A spec with no
// extra dots (fewer than 4 dots) is not changed at all. Used for the factory presets only.
void envFit3(SoundSpec& spec);

}  // namespace bd
