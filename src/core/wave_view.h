// WaveView (PLAN 3.1): everything the UI draws of the root note, built on the worker from the REAL render (the take after the
// master and the PreMaster before it). Immutable once built, shared as shared_ptr<const WaveView>. Pure C++ + std.
// Offline: allocates and costs a few ms, never call it on the audio thread.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/take.h"
#include "core/voice/played_render.h"

namespace bd {

struct WaveView {
    std::uint64_t generation = 0;      // NoteTake::generation (the store stamps it after the RenderFn returns: 0 inside the sink)
    double lenMs = 0, thMs = 0;        // take len, hold point (NoteTake th)
    std::vector<float> raw;            // left channel of o (post-master), 48 kHz, up to len
    // PLAN v3.1 C6: what one press of the root key sounds like (core/voice/played_render.h), the picture of the stage and the
    // .wav of the drag. 48 kHz, the last sample is 0; playedR empty = mono (R == L).
    std::vector<float> played, playedR;
    double playedEndMs = 0;            // played.size() / 48
    PlayedOpts playedOpts;             // how it was played (withRelease changes relMs / relC)
    std::shared_ptr<const NoteTake> take;   // a private copy of the root take (withRelease plays it again)
    struct Level {
        int step = 0;                  // samples per entry
        std::vector<float> mn, mx;     // over L and R together
    };
    std::array<Level, 3> levels;       // of played: steps 8, 64, 512 samples
    std::vector<float> topMs, botMs;   // of played, per 1 ms (48 samples): max, min over L and R
    // How loud the picture is around each ms of played (PLAN 1, the shake under the playhead; mockup part5i-fx loud):
    // the largest |sample| of L and R in the ms blocks m - 6 .. m + 6, over the peak of the whole played. 0..1.
    std::vector<float> loudMs;
    // The MIX lanes (PLAN v3.1 C6): each lane alone at gain 1 (0 dB), before the dirt and the master, per 1 ms of o: max, min.
    // A lane that is off (or has nothing to play) is all 0. body = the clean sum - the other layers (core/wave_view.cpp).
    enum Lane { body = 0, tick = 1, sample = 2, noise = 3, sub = 4 };
    struct Stem {
        std::vector<float> topMs, botMs;
    };
    std::array<Stem, 5> stems;
    // A long sound with dirt needs a clean render again for its stems (7 ms per second of sound): over kStemsInlineMs the
    // stems are not built in makeWaveView (PLAN C6: at most +15 ms per root render), stems stay empty, stemsPending is true
    // and withStems(view) builds them, on a worker, on request. What it needs is kept here.
    bool stemsPending = false;
    struct StemSource;
    std::shared_ptr<const StemSource> stemSource;   // set while stemsPending
    std::vector<float> heatMs;         // 0..1 per ms; empty when dirt is off (PreMaster heatMs cut or padded to the ms count of raw)
    std::vector<float> biteMs;         // 0..1 per ms; empty when dirt is off; max(0.7 * flat, 0.55 * heat^2) (page S:1969)
    // The edge where the dirt bites (the sparks, mockup part5i-fx bite bU): per ms of raw, the share of the bite on the upper
    // edge of the wave, 0..1 (0.5 = both or unknown), from the flat tops and bottoms the dirt leaves. Empty when dirt is off.
    std::vector<float> biteUpMs;
    float peakDb = -120;               // sample peak of played (L and R), post-master
    std::array<float, 161> specDb {};  // kick spectrum 20 Hz..20 kHz log, 161 points, max = -6 dB (-120 for silence)
    std::vector<float> inPeakDb;       // up to 24 loudest input half-wave peaks (dB, from PreMaster::oMain), loudest first
};

// The view of one take. The PreMaster is the one the take was finished from (its oMain feeds inPeakDb, its heatMs the heat).
// spec is the one of the PreMaster (the root note, semi 0). played is played with playedOptsOf(spec, take.th).
// Called on every root render, cache hits too: played and the stems of the same take / the same PreMaster key are kept from
// the calls before (a small memo, content keyed), not played or rendered again. Always a new object (the sink stamps it).
std::shared_ptr<const WaveView> makeWaveView(const NoteTake& take, const PreMaster& pm, const SoundSpec& spec);

// A new view = view with played again at another release (time release relMs, bend relC, extra points pts; no points = the plain bend): played, playedEndMs, playedOpts,
// levels, topMs, botMs, loudMs, peakDb new; the rest copied. No render (PLAN C6: moving R, <= 5 ms for a 1200 ms sound). A view
// without a take is copied as it is.
std::shared_ptr<const WaveView> withRelease(const WaveView& view, double relMs, double relC, const std::vector<RelPt>& pts = {});

// The stems of a pending view (stemsPending): a new view with stems and stemsPending false; any other view is copied as it is.
// Offline (a render, about 7 ms per second of sound), for a worker. The result is kept: the next makeWaveView of the same
// PreMaster key gets the stems at once.
std::shared_ptr<const WaveView> withStems(const WaveView& view);

// Sounds with dirt longer than this (ms of o) get their stems lazily (withStems); shorter ones and every clean sound inline.
constexpr double kStemsInlineMs = 1500;

// The stem signals behind WaveView::stems, 48 kHz, as long as pm.oMain (gain 1 each, before the dirt): body, tick, sample, noise,
// sub. Lane gain g = the level the render used (KickParams of buildKick(spec, 0)); sum over lanes of g x signal = the clean
// sound before the dirt (main + sub). Offline (renders the layers that are on).
std::array<std::vector<float>, 5> stemSignals(const PreMaster& pm, const SoundSpec& spec);

// ViewSink and makeCachedRenderFn(cap, sink) are declared in core/sound.h.

}  // namespace bd
