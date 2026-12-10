// The sound path of the page in C++: renderSound and buildNoteTake. Literal port of ref/js/takes.js, chain 'master' (the
// page code of synth-dirt.html with the owner updates U2 and U3, then master.js after the dirt; head comment of takes.js).
// Offline: allocates and takes a while, never call it on the audio thread. Pure C++ + std.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/master/master_settings.h"
#include "core/sound_spec.h"
#include "core/take.h"
#include "core/voice/sync_take_source.h"  // RenderFn

namespace bd {

// What the worker hands to the UI for the root note (core/wave_view.h); the full type is there.
struct WaveView;
using ViewSink = std::function<void(std::shared_ptr<const WaveView>)>;

// ref/js/takes.js soundMaster (renderSoundParts with { chain: 'master' }): the whole sound at oversample q (1, 2 or 4; 0 or
// anything else counts as 4), cut to the render length. Per channel samples - main == sub (within float rounding).
// The R vectors are EMPTY when JS R is null (wide.amount == 0) or the mono check applies (then right == left).
struct SoundParts {
    std::vector<float> samples;   // left: main + sub
    std::vector<float> samplesR;  // right (empty = mono)
    std::vector<float> main;      // left main after the master (mono check with wide: 0.5 * (L + R), master.js:402)
    std::vector<float> mainR;     // right main (empty = mono)
    std::vector<float> sub;       // the clean sub at the master's static cap: sub * subGain (empty when the sub is off)
    double peak = 0;              // peak of the clean main render (the dirt's reference)
    double subGain = 1;           // the master's one static sub cap
};
SoundParts renderSoundParts(const SoundSpec& spec, int q = 4);

// ref/js/takes.js renderSound = the page's rerender (synth-dirt.html:538-552) in the chain 'master': the left samples.
std::vector<float> renderSound(const SoundSpec& spec, int q = 4);

// Everything of one note before the master (ref/js/takes.js dirtTakesM / plainTakesM up to masterParts / heldLoop): after
// this only the master, the cuts and the loop cross-fade run (finishTake). Does not depend on spec.master.
struct PreMaster {
    int semi = 0;
    std::vector<float> oMain;     // the drawn take's main: dirty (dirt branch) or the clean body render; not cut, no end fade
    std::vector<float> oSub;      // its clean unscaled sub render (empty = no sub)
    std::vector<float> hMain;     // the hold take's main: melted (and dirty in the dirt branch)
    std::vector<float> hSub;      // its melted unscaled sub (empty = no sub); the loop sub is hSub[s0..s1]
    std::vector<float> loopMain;  // the loop cut, s1 - s0 samples: the dirty loop (dirt branch) or the melted hb[s0..s1]
    bool loopIsH = false;         // true: loopMain is left empty and the loop cut is hMain[s0..s1] (the clean branch; the cache sets it)
    std::vector<float> rel;       // release curve (does not depend on the master)
    std::vector<float> heatMs;    // per ms of oMain, 0..1: how much dirt was added (page fxMaps heat); dirt branch only, else empty
    double th = 0, len = 0, relDur = 0, fh = 0, err = 0;
    int s0 = 0, s1 = 0, k = 0;
};
PreMaster buildPreMaster(const SoundSpec& spec, int semi);

// The hold point th (ms) of the note of `semi` (ref/js/takes.js holdPoint via holdGeom; = buildPreMaster(spec, semi).th, without
// the render). A marked amp dot (spec.ampHold >= 0) is th = clamp(its time after applyLength, 1, min(len, 2400)), no 25 % floor;
// without the mark the page rule decides. For the UI; offline use only (it builds the kick params).
double holdTimeOf(const SoundSpec& spec, int semi = 0);

// The meters of ref/js/takes.js note(..., { chain: 'master' }).
struct TakeMeters {
    double subGain = 1;      // the h call's sub cap (gs: the sub level of h and of the held loop)
    double subGainO = 1;     // the o call's sub cap
    double loopSubGain = 1;  // the loop master's own cap (not applied: the loop sub is added outside at gs)
};

// The master part of the note: masterParts on o and h, heldLoop (processLoop, sub added at gs, cross-fade), cutTo of o,
// the release curve copied. The generation is left 0. meters: optional.
std::unique_ptr<NoteTake> finishTake(const PreMaster& pm, const master::MasterSettings& ms, TakeMeters* meters = nullptr);

// ref/js/takes.js note(st, semi, { chain: 'master' }) (synth-dirt.html:582-606, no cache, no env): the take of one note, semi
// relative to the drawn pitch. = finishTake(buildPreMaster(spec, semi), spec.master).
// Signature of bd::RenderFn (core/voice/sync_take_source.h): pass it straight to AsyncTakeStore / SyncTakeSource.
std::unique_ptr<NoteTake> buildNoteTake(const SoundSpec& spec, int semi);

// The spec part of the PreMaster cache key: json::write(toJson(spec, sampleAsHash = true)) with master, outDb, playStyle,
// glide and release reset to their defaults (PLAN 3.6). The layer sample is written as its hash, never as base64.
std::string preMasterKey(const SoundSpec& spec);

// The PreMaster cache (PLAN C3): a change of only the master params re-runs finishTake and not the render. A stateful
// renderer for AsyncTakeStore (its worker calls it; never call it from the audio thread). Thread safe (one mutex held only
// around the map, never during a render). The take is bit-identical to buildNoteTake(spec, semi).
// Key: (preMasterKey(spec), semi). Everything buildPreMaster reads
// (pitch, amp, length, wave, sub, dirt incl. fine) stays in the key. Only the entries of the current spec key and of the one
// before it (one undo step) are kept: when a call brings another spec key, the entries of every other key are dropped at once,
// so the cache of an instance does not fill up to the cap with dead spec keys. Eviction while bytes > cap: the previous spec
// key first, then the entry farthest from the last rendered semi, ties: the oldest.
class NoteRenderer {
public:
    explicit NoteRenderer(std::size_t capBytes = std::size_t(128) << 20);
    std::unique_ptr<NoteTake> operator()(const SoundSpec& spec, int semi);
    // The same, and for semi == 0 (the root note) sink(makeWaveView(take, preMaster, spec)) is called on the calling thread after
    // the take is finished, on a cache hit and on a miss. An empty sink = no call. The take is the same as without the sink.
    std::unique_ptr<NoteTake> render(const SoundSpec& spec, int semi, const ViewSink& sink);

    struct Stats {
        uint64_t hits = 0, misses = 0;
        std::size_t bytes = 0, entries = 0;
    };
    Stats stats() const;

private:
    struct Entry {
        std::shared_ptr<const PreMaster> pm;
        std::size_t bytes = 0;
        uint64_t seq = 0;  // insertion order
    };
    using Key = std::pair<std::string, int>;
    void evictLocked(const std::string& curKey, int lastSemi);
    void switchKeyLocked(const std::string& key);

    std::string curKey_, prevKey_;   // the spec keys kept in the cache (prevKey_ empty: none yet)

    const std::size_t cap_;
    mutable std::mutex mu_;
    std::map<Key, Entry> map_;
    std::size_t bytes_ = 0;
    uint64_t hits_ = 0, misses_ = 0, seq_ = 0;
};

// A RenderFn over one shared NoteRenderer (copyable, so AsyncTakeStore can hold it).
RenderFn makeCachedRenderFn(std::size_t capBytes = std::size_t(128) << 20);
// The same, plus the WaveView of the root note for the UI (see NoteRenderer::render): sink runs on the worker that calls the RenderFn.
RenderFn makeCachedRenderFn(std::size_t capBytes, ViewSink sink);

}  // namespace bd
