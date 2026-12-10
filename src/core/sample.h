// Sample data for the sample layer: base64 and WAV reading, resampling to 48 kHz. Pure C++20 and std, no JUCE.
// Literal ports of kick.js (resample :342-366, base64 :368-387, parseWav :701-736, toMono :737-742) plus the
// LayerSample container (PLAN 3.2). Offline code: allocates, never call from the audio thread.
// Nothing here throws out: failures return nullptr / false with a message.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bd {

// 3 s at 48 kHz.
constexpr std::size_t kMaxSampleFrames = 144000;

struct LayerSample {
    std::string name;            // control characters removed, at most 64 characters
    int srcSr = 48000;           // sample rate of b64 (as given, so save-load-save is byte-identical)
    std::string b64;             // base64 of little-endian Float32 mono at srcSr
    std::vector<float> pcm;      // 48 kHz mono, finite, at most maxFrames
    std::uint64_t hash = 0;      // FNV-1a 64 over the bytes of pcm
};

// kick.js:368-375. Standard base64 with '=' padding.
std::string b64Encode(const std::uint8_t* data, std::size_t size);

// kick.js:376-386. Skips every character outside A-Za-z0-9+/ (padding too); output is floor(chars*3/4) bytes.
std::vector<std::uint8_t> b64Decode(const std::string& s);

// kick.js:387. b64 -> little-endian Float32 values, a tail shorter than 4 bytes is dropped.
std::vector<float> b64ToF32(const std::string& s);

// kick.js:378 (f32ToB64 :385 of the same block). Float32 little-endian bytes -> base64.
std::string f32ToB64(const std::vector<float>& f);

struct WavData {
    int sr = 0;
    int bits = 0;
    bool isFloat = false;                    // WAVE_FORMAT_IEEE_FLOAT (3), else PCM (1)
    std::vector<std::vector<float>> channels;
};

// kick.js:701-736. PCM 8/16/24/32, float 32/64, WAVE_FORMAT_EXTENSIBLE, odd chunk padding, data size 0 or
// 0xffffffff or past the end = to end of file. false + err on any failure (JS throws; JS RangeErrors on short
// chunks are explicit errors here).
bool parseWav(const std::uint8_t* bytes, std::size_t size, WavData& out, std::string* err);

// kick.js:737-742. Average of the channels; one channel is a copy.
std::vector<float> toMono(const std::vector<std::vector<float>>& channels);

// kick.js:342-366. Kaiser windowed sinc, 32 zero crossings, table RES 256, Float32 output as JS.
// srIn == srOut is a plain copy. Length floor(n * srOut / srIn). maxOut > 0 computes only the first maxOut
// output samples (each output sample is independent, so they equal the head of the full result).
std::vector<float> resampleJs(const std::vector<float>& x, int srIn, int srOut, std::size_t maxOut = 0);

// FNV-1a 64 over the bytes of pcm.
std::uint64_t hashPcm(const std::vector<float>& pcm);

// PLAN 3.2. b64 = Float32 mono at sr. Non-finite values become 0, result resampled to 48 kHz and cut to
// maxFrames (0 = no cap). b64/srcSr stay exactly as given unless the data was cut or cleaned: then they are
// re-encoded from pcm at 48000. nullptr on invalid sr (outside 3000..768000), empty data or any failure.
std::shared_ptr<const LayerSample> makeSample(int sr, std::string b64, std::string name, std::size_t maxFrames);

// WAV bytes -> parse -> mono -> clean -> resample -> cut -> b64 at 48 kHz. nullptr + *err on failure.
std::shared_ptr<const LayerSample> importWav(const std::uint8_t* bytes, std::size_t size, std::string name,
                                             std::size_t maxFrames, std::string* err);

}  // namespace bd
