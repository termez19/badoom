// FNV-1a 64 for tests. TWO named offset bases on purpose, do not unify them:
//  - kFnvPinned (1469598103934665603, one digit short of the standard base) is the base the pinned hashes in
//    tests/voice/test_render_bits.cpp and tests/core/test_spec_mix.cpp were taken with. Changing it moves every pin.
//  - kFnvStd (0xcbf29ce484222325) is the textbook base (what bd::hashPcm and test_plugin_relpts use).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "core/json.h"
#include "core/kick_render.h"
#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/take.h"

namespace bd::test {

constexpr std::uint64_t kFnvPinned = 1469598103934665603ull;
constexpr std::uint64_t kFnvStd = 14695981039346656037ull;  // == 0xcbf29ce484222325
constexpr std::uint64_t kFnvPrime = 1099511628211ull;       // == 0x100000001b3

// FNV-1a over raw bytes. `base` has no default: the caller names the base.
inline std::uint64_t fnv1a(const void* data, std::size_t n, std::uint64_t base) {
    std::uint64_t h = base;
    const auto* b = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < n; ++i) {
        h ^= b[i];
        h *= kFnvPrime;
    }
    return h;
}

inline std::uint64_t fnv1a(const std::string& s, std::uint64_t base) { return fnv1a(s.data(), s.size(), base); }

// Hashes of one spec: the sound, and the O and H takes of semitone 0 and 5 (bd::hashPcm, standard base).
// `json` is the text hash (pinned base) of the written spec; it is only filled when withJson is true, else 0.
struct Hashes {
    std::uint64_t json, sound, o0, h0, o5, h5;
};

inline Hashes hashesOf(const SoundSpec& s, bool withJson = false) {
    Hashes r{};
    if (withJson) r.json = fnv1a(json::write(toJson(s)), kFnvPinned);
    r.sound = hashPcm(renderSound(s));
    auto t0 = buildNoteTake(s, 0);
    auto t5 = buildNoteTake(s, 5);
    r.o0 = hashPcm(t0->o);
    r.h0 = hashPcm(t0->h);
    r.o5 = hashPcm(t5->o);
    r.h5 = hashPcm(t5->h);
    return r;
}

}  // namespace bd::test
