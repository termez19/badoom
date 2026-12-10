// NoteTake (PLAN 4.2): the rendered result for one note, immutable once published.
// Header only. The audio thread only reads a published take; `users` is its reference count.
#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace bd {

// Units: th and len in ms; s0 and s1 in 48 kHz samples; rel is sampled every 0.25 ms over relDur seconds.
struct NoteTake {
    int semi = 0;             // the note, semitones relative to the drawn pitch
    std::vector<float> o;     // the drawn take (plays to its end)
    std::vector<float> h;     // the hold take; its loop is s0..s1
    // Right channel of o and h. EMPTY means the take is mono (R == L). When not empty they have the same
    // length as o / h.
    std::vector<float> oR;
    std::vector<float> hR;
    std::vector<float> rel;   // release curve, 0.25 ms steps over relDur seconds
    double th = 0;            // hold point (ms)
    double len = 0;           // render length (ms)
    double relDur = 0;        // seconds
    double fh = 0;            // pitch at the hold point (Hz)
    double err = 0;           // loop length rounding error (samples)
    int s0 = 0;               // loop start in h
    int s1 = 0;               // loop end in h
    int k = 0;                // periods in the loop
    uint64_t generation = 0;  // the spec generation this take was rendered for
    std::atomic<int> users{0};
};

}  // namespace bd
