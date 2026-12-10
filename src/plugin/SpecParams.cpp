#include "plugin/SpecParams.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "core/dirt_params.h"
#include "core/env_fit.h"
#include "core/voice/glide_sync.h"

namespace bd::plugin
{

namespace
{
    std::size_t indexOfId (const char* id)
    {
        const ParamDef* d = findParam (id);
        jassert (d != nullptr);
        return static_cast<std::size_t> (d - paramDefs().data());
    }

    // The same reading as Processor::currentSpec: the plain value snapped to its step, or the index of a choice.
    struct Reader
    {
        const std::array<float, kParamCount>& v;

        double snapped (const char* id) const
        {
            const std::size_t i = indexOfId (id);
            return snapToStep (paramDefs()[i], static_cast<double> (v[i]));
        }
        int index (const char* id, int count) const
        {
            return std::clamp (static_cast<int> (std::lround (v[indexOfId (id)])), 0, count - 1);
        }
        bool on (const char* id) const { return v[indexOfId (id)] >= 0.5f; }
    };

    struct Writer
    {
        std::array<float, kParamCount> v;

        void set (const char* id, double plain)
        {
            const std::size_t i = indexOfId (id);
            v[i] = static_cast<float> (snapToStep (paramDefs()[i], plain));
        }
        void setIndex (const char* id, int index) { set (id, static_cast<double> (index)); }
        void setOn (const char* id, bool on) { set (id, on ? 1.0 : 0.0); }
    };
}

std::array<float, kParamCount> valuesFromSpec (const SoundSpec& s)
{
    Writer w;
    for (std::size_t i = 0; i < kParamCount; ++i)
        w.v[i] = static_cast<float> (paramDefs()[i].def);

    w.set ("length", s.length);
    w.setIndex ("wave", static_cast<int> (s.wave));
    w.setOn ("subOn", s.sub.on);
    w.set ("subDb", s.sub.db);
    w.setIndex ("subOct", -s.sub.octave);
    w.set ("dirtAmount", s.dirt.amount * 100.0);
    w.setIndex ("dirtChar", static_cast<int> (s.dirt.character));

    const dirt::Fine& cd = dirt::characterDef (s.dirt.character).def;
    const DirtFineSpec none;
    const DirtFineSpec& f = s.dirt.fine ? *s.dirt.fine : none;
    const bool fineOn = f.tone || f.bite || f.bias || f.breakup || f.sub;
    w.setOn ("dirtFine", fineOn);
    w.set ("dirtTone", f.tone.value_or (cd.tone));
    w.set ("dirtBite", f.bite.value_or (cd.bite));
    w.set ("dirtBias", f.bias.value_or (cd.bias));
    w.set ("dirtBreakup", f.breakup.value_or (cd.breakup));
    w.set ("dirtSub", f.sub.value_or (cd.sub));

    w.setIndex ("glideMode", static_cast<int> (s.glide.mode));
    w.set ("glideMs", s.glide.ms);
    w.setOn ("glideSync", s.glide.sync);
    w.setIndex ("glideNote", s.glide.note);

    w.set ("filterAmount", s.master.filter.amount);
    w.setIndex ("filterSlope", s.master.filter.slope >= 18 ? 1 : 0);
    w.set ("filterRes", s.master.filter.res);
    w.setOn ("filterKeepSub", s.master.filter.keepSub);
    w.set ("wideAmount", s.master.wide.amount);
    w.set ("wideXover", s.master.wide.xover);
    w.setOn ("wideMonoCheck", s.master.wide.monoCheck);
    w.set ("outPush", s.master.out.push);
    w.setIndex ("outMode", static_cast<int> (s.master.out.mode));
    w.set ("outKnee", s.master.out.knee);
    w.set ("outRelease", s.master.out.release);
    w.set ("outCeiling", s.master.out.ceiling);
    w.set ("outDb", s.outDb);
    w.setIndex ("playStyle", static_cast<int> (s.playStyle));

    w.setIndex ("ampRelMode", s.release.mode == SoundSpec::Release::Mode::time ? 1 : 0);
    w.set ("ampRelMs", s.release.ms);

    w.set ("noiseLevel", s.layer.noise.level);
    w.setIndex ("noiseType", static_cast<int> (s.layer.noise.type));
    w.set ("noiseFreq", s.layer.noise.freq);
    w.set ("noiseFreqEnd", s.layer.noise.freqEnd);
    w.set ("noiseSweep", s.layer.noise.sweep);
    w.set ("noiseQ", s.layer.noise.q);
    w.set ("noiseAttack", s.layer.noise.attack);
    w.set ("noiseHold", s.layer.noise.hold);
    w.set ("noiseDecay", s.layer.noise.decay);
    w.setIndex ("hitSource", static_cast<int> (s.layer.hit.source));
    w.set ("hitLevel", s.layer.hit.level);
    w.set ("hitOffset", s.layer.hit.offset);
    w.set ("hitHp", s.layer.hit.hp);
    w.set ("clickNoise", s.layer.hit.click.noise);
    w.set ("clickBlip", s.layer.hit.click.blip);
    w.set ("clickDecay", s.layer.hit.click.decay);
    w.set ("clickTone", s.layer.hit.click.tone);
    w.set ("clickPitch", s.layer.hit.click.pitch);
    w.setOn ("hitFollow", s.layer.hit.follow);
    return w.v;
}

SoundSpec specFromValues (const SoundSpec& curves, const std::array<float, kParamCount>& values)
{
    const Reader r { values };
    SoundSpec s = curves;
    s.length = r.snapped ("length");
    s.wave = static_cast<Wave> (r.index ("wave", 4));
    s.sub.on = r.on ("subOn");
    s.sub.db = r.snapped ("subDb");
    s.sub.octave = -r.index ("subOct", 3);
    s.dirt.amount = r.snapped ("dirtAmount") / 100.0;
    s.dirt.character = static_cast<dirt::Character> (r.index ("dirtChar", dirt::kCharacterCount));
    if (r.on ("dirtFine"))
    {
        DirtFineSpec f;
        f.tone = r.snapped ("dirtTone");
        f.bite = r.snapped ("dirtBite");
        f.bias = r.snapped ("dirtBias");
        f.breakup = r.snapped ("dirtBreakup");
        f.sub = r.snapped ("dirtSub");
        s.dirt.fine = f;
    }
    else
    {
        s.dirt.fine.reset();
    }
    s.glide.mode = static_cast<GlideMode> (r.index ("glideMode", 3));
    s.glide.ms = r.snapped ("glideMs");
    s.glide.sync = r.on ("glideSync");
    s.glide.note = r.index ("glideNote", bd::kGlideNoteCount);
    s.master.filter.amount = r.snapped ("filterAmount");
    s.master.filter.slope = r.index ("filterSlope", 2) == 1 ? 24 : 12;
    s.master.filter.res = r.snapped ("filterRes");
    s.master.filter.keepSub = r.on ("filterKeepSub");
    s.master.wide.amount = r.snapped ("wideAmount");
    s.master.wide.xover = r.snapped ("wideXover");
    s.master.wide.monoCheck = r.on ("wideMonoCheck");
    s.master.out.push = r.snapped ("outPush");
    s.master.out.mode = static_cast<bd::master::MasterSettings::Mode> (r.index ("outMode", 3));
    s.master.out.knee = r.snapped ("outKnee");
    s.master.out.release = r.snapped ("outRelease");
    s.master.out.ceiling = r.snapped ("outCeiling");
    s.outDb = r.snapped ("outDb");
    s.playStyle = static_cast<PlayStyle> (r.index ("playStyle", 2));
    s.release.mode = r.index ("ampRelMode", 2) == 1 ? SoundSpec::Release::Mode::time : SoundSpec::Release::Mode::curve;
    s.release.ms = r.snapped ("ampRelMs");
    // release.c, the release points, the hold mark and the sample stay as the curves have them
    s.layer.noise.level = r.snapped ("noiseLevel");
    s.layer.noise.type = static_cast<NoiseType> (r.index ("noiseType", 3));
    s.layer.noise.freq = r.snapped ("noiseFreq");
    s.layer.noise.freqEnd = r.snapped ("noiseFreqEnd");
    s.layer.noise.sweep = r.snapped ("noiseSweep");
    s.layer.noise.q = r.snapped ("noiseQ");
    s.layer.noise.attack = r.snapped ("noiseAttack");
    s.layer.noise.hold = r.snapped ("noiseHold");
    s.layer.noise.decay = r.snapped ("noiseDecay");
    s.layer.hit.source = static_cast<SoundSpec::Layer::Hit::Source> (r.index ("hitSource", 3));
    s.layer.hit.level = r.snapped ("hitLevel");
    s.layer.hit.offset = r.snapped ("hitOffset");
    s.layer.hit.hp = r.snapped ("hitHp");
    s.layer.hit.click.noise = r.snapped ("clickNoise");
    s.layer.hit.click.blip = r.snapped ("clickBlip");
    s.layer.hit.click.decay = r.snapped ("clickDecay");
    s.layer.hit.click.tone = r.snapped ("clickTone");
    s.layer.hit.click.pitch = r.snapped ("clickPitch");
    s.layer.hit.follow = r.on ("hitFollow");
    return s;
}

namespace
{
    using Lane = SoundSpec::Mix::Lane;

    Lane laneOf (const Reader& r, const char* dbId, const char* onId) { return Lane { r.snapped (dbId), r.on (onId) }; }

    void putLane (Writer& w, const char* dbId, const char* onId, const Lane& lane)
    {
        w.set (dbId, lane.db);
        w.setOn (onId, lane.on);
    }

    // The render length of the v4 form: 10 ms after the sustain, but never shorter than the pitch curve (applyLength would
    // cut the pitch and bend its cut segment: an old sound with a long pitch and an early hold mark would change; coordinator
    // 2026-12-08), at most 3000.
    double lengthOf (double ts, const std::vector<Dot>& pitch)
    {
        const double pitchEnd = pitch.empty() ? 0.0 : pitch.back().t;
        return std::min (kEnvSustainMax, std::max (ts + 10.0, pitchEnd));
    }

    // The 21 rows of step 4 from a spec whose amp is in the v4 form (amp[1] = attack, amp.back() = sustain).
    void putStep4 (Writer& w, const SoundSpec& s)
    {
        putLane (w, "mixBodyDb", "mixBodyOn", s.mix.body);
        putLane (w, "mixHitDb", "mixHitOn", s.mix.hit);
        putLane (w, "mixSampleDb", "mixSampleOn", s.mix.sample);
        putLane (w, "mixNoiseDb", "mixNoiseOn", s.mix.noise);
        putLane (w, "mixSubDb", "mixSubOn", s.mix.sub);
        if (s.amp.size() >= 2)
        {
            const Dot& a = s.amp.size() >= 3 ? s.amp[1] : s.amp.back();
            w.set ("envAttackMs", a.t);
            w.set ("envAttackLevel", a.v);
            w.set ("envSustainMs", s.amp.back().t);
            w.set ("envSustainLevel", s.amp.back().v);
        }
        w.set ("envReleaseMs", s.release.ms);
        w.set ("waveBend", s.bend);
        w.setOn ("noiseLen", s.layer.noise.len == SoundSpec::Layer::Noise::Len::note);
        w.set ("sampleOffset", s.mix.sample.offset);
        w.set ("sampleHp", s.mix.sample.hp);
        w.set ("sampleLp", s.mix.sample.lp);
        w.set ("hitLp", s.layer.hit.lp);
    }
}

SoundSpec specFromValues4 (const SoundSpec& curves, const std::array<float, kParamCount>& values)
{
    const Reader r { values };
    SoundSpec s = specFromValues (curves, values);

    // The legacy rows do not reach the sound: their fields stay as the curves have them (the mix path does not read them).
    s.sub.on = curves.sub.on;
    s.sub.db = curves.sub.db;
    s.layer.noise.level = curves.layer.noise.level;
    s.layer.hit.source = curves.layer.hit.source;
    s.layer.hit.level = curves.layer.hit.level;

    s.mix.present = true;
    s.mix.body = laneOf (r, "mixBodyDb", "mixBodyOn");
    s.mix.hit = laneOf (r, "mixHitDb", "mixHitOn");
    static_cast<Lane&> (s.mix.sample) = laneOf (r, "mixSampleDb", "mixSampleOn");
    s.mix.noise = laneOf (r, "mixNoiseDb", "mixNoiseOn");
    s.mix.sub = laneOf (r, "mixSubDb", "mixSubOn");
    s.mix.sample.offset = r.snapped ("sampleOffset");
    s.mix.sample.hp = r.snapped ("sampleHp");
    s.mix.sample.lp = r.snapped ("sampleLp");
    s.bend = r.snapped ("waveBend");
    s.layer.noise.len = r.on ("noiseLen") ? SoundSpec::Layer::Noise::Len::note : SoundSpec::Layer::Noise::Len::short_;
    s.layer.hit.lp = r.snapped ("hitLp");

    // The envelope: the parameters own the attack, the sustain and the release time; the curves own the bends and the extra
    // dots. A sustain not at least 1 ms after the attack (two independent host rows) is moved to attack + 1 ms.
    const std::vector<Dot>& c = curves.amp;
    const double ta = r.snapped ("envAttackMs");
    const double ts = std::max (r.snapped ("envSustainMs"), ta + kEnvGap);
    std::vector<Dot> amp;
    amp.reserve (kEnvMaxDots);
    amp.push_back (Dot { 0, 0, c.empty() ? 0.0 : c.front().c });
    amp.push_back (Dot { ta, r.snapped ("envAttackLevel"), c.size() >= 3 ? c[1].c : 0.0 });
    for (std::size_t i = 2; i + 1 < c.size() && amp.size() + 1 < kEnvMaxDots; ++i)
        if (c[i].t > ta + kEnvGap && c[i].t < ts - kEnvGap)
            amp.push_back (c[i]);
    amp.push_back (Dot { ts, r.snapped ("envSustainLevel"), 0 });
    s.amp = std::move (amp);
    s.ampHold = static_cast<int> (s.amp.size()) - 1;
    s.release.mode = SoundSpec::Release::Mode::time;
    s.release.ms = r.snapped ("envReleaseMs");   // release.c and release.pts: from curves (specFromValues)
    s.length = lengthOf (ts, s.pitch);
    s.env = 1;
    return s;
}

Spec4 fromSpec4 (const SoundSpec& spec)
{
    Spec4 out { spec, {} };
    SoundSpec& c = out.curves;
    if (spec.env < 1)
    {
        const EnvFit fit = fitEnv (spec);
        c.amp = fit.amp;
        c.ampHold = fit.hold;
        c.release = fit.release;
        c.mix = mixFromLegacy (spec);
        c.env = 1;
        c.length = lengthOf (c.amp.back().t, c.pitch);
    }
    Writer w { valuesFromSpec (c) };
    putStep4 (w, c);
    out.values = w.v;
    return out;
}

SoundSpec defaultSpec4()
{
    SoundSpec c = fromSpec4 (factory808()).curves;
    c.amp = { Dot { 0.0, 0.0, 0.0 }, Dot { 0.5, 1.0, -0.35 }, Dot { 400.0, 0.25, 0.0 } };
    c.ampHold = 2;
    c.release.mode = SoundSpec::Release::Mode::time;
    c.release.ms = 500.0;
    c.release.c = -0.3;
    c.length = lengthOf (c.amp.back().t, c.pitch);
    return c;
}

} // namespace bd::plugin
