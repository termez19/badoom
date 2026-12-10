// SpecParams (PLAN 3.10): the host parameters <-> a SoundSpec. The two functions are exact inverses of each other on
// everything the parameters carry; specFromValues does what Processor::currentSpec does, valuesFromSpec is its inverse.
// Pure functions, no processor, no message loop. Plain values (ms, dB, index for choices and switches), paramDefs() order.
#pragma once

#include <array>

#include "core/sound_spec.h"
#include "plugin/Params.h"

namespace bd::plugin
{

// The plain value of every parameter for a spec, each snapped to its step and clamped to its range (the same snapping
// the processor does when it reads a value). dirt: dirtAmount = amount x 100, dirtChar = the character index; dirtFine is
// on when at least one fine value is present, and a missing fine value (and every fine value while fine is off) is the
// default of the character (core dirt_params). subOct = index of -octave (0, 1, 2); glideNote = the note index;
// ampRelMode 1 = time, 0 = curve; filterSlope 1 = 24 dB; every enum is its index.
std::array<float, kParamCount> valuesFromSpec (const SoundSpec& spec);

// curves (pitch, amp, ampHold, release.c, release.pts, layer.hit.sample are kept from it) + the values: exactly what
// Processor::currentSpec builds from the atomics. dirt.fine is set (all five values) only when dirtFine >= 0.5.
SoundSpec specFromValues (const SoundSpec& curves, const std::array<float, kParamCount>& values);

// ---- v4 (PLAN v3.1 C2, C4, C5): the plugin path. The processor, the state and the presets use this pair (W3-A); the old
// pair above stays as the old (step 1-3) path: fromSpec4 reads the values with it, the tests compare old sounds with it. ----

// curves (pitch, the zero dot and its bend ca, the bend of the attack, the extra dots, release.c, layer.hit.sample, and
// sub.on/db, layer.noise.level, layer.hit.source/level, which are only legacy here) + the values. Every other row as in
// specFromValues, then: mix present with the 5 lanes of the MIX rows; bend = waveBend; layer.noise.len = noiseLen;
// layer.hit.lp = hitLp; mix.sample offset/hp/lp from the sample rows. The amp envelope: amp = [{0, 0, curves.amp[0].c},
// {envAttackMs, envAttackLevel, c of curves.amp[1]}, the extra dots of curves with ta + 1 < t < ts - 1 (the others are
// skipped, they stay in curves), {envSustainMs, envSustainLevel, 0}] (the parameter wins over curves), ampHold = the last
// index, release = {time, envReleaseMs, curves.release.c, curves.release.pts}, length = min(3000, max(ts + 10, the time of the last pitch dot))
// (fromJson clamps it up to 30; the length never cuts the pitch curve), env = 1.
// The legacy rows (subOn, subDb, noiseLevel, hitSource, hitLevel, ampRelMode, ampRelMs, length) do not change the result.
SoundSpec specFromValues4 (const SoundSpec& curves, const std::array<float, kParamCount>& values);

struct Spec4
{
    SoundSpec curves;                        // the curves of the processor (amp in the v4 form, env >= 1, mix present)
    std::array<float, kParamCount> values;   // plain values, snapped; specFromValues4 (curves, values) is the sound
};

// A spec -> what the processor holds. A spec without the env mark (an old state, a page or factory preset): the envelope by
// fitEnv (core/env_fit.h, the old curve, the hold mark and the release, applyLength done) and the mix by mixFromLegacy (as it
// sounded), env = 1, length = min(3000, max(ts + 10, the end of the pitch)), no release points. A spec with the mark is
// taken as it is (its release points too). The values: valuesFromSpec of that
// spec, plus the 21 rows of step 4 read back from it (mix lanes, amp[1], amp.back(), release.ms, bend, noise.len, the sample
// lane, hit.lp), so specFromValues4 (curves, values) gives back the spec (the legacy fields come from curves).
Spec4 fromSpec4 (const SoundSpec& spec);

// What a fresh plugin holds (step 5, owner 2026-12-10): fromSpec4 (factory808()) with the owner's envelope B (Start 808):
// amp = {0,0,0}, {0.5, 1, -0.35}, {400, 0.25, 0}, ampHold = 2, release mode time, 500 ms, c -0.3, length from the hold
// time. The pitch and the rest stay. factory808() itself is not touched (the legacy tests and the golden use it).
SoundSpec defaultSpec4();

} // namespace bd::plugin
