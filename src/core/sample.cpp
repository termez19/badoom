#include "core/sample.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <new>

#include "core/dsp/kaiser.h"
#include "core/jsmath.h"

namespace bd {

static_assert(std::endian::native == std::endian::little, "sample data is little-endian Float32");
static_assert(sizeof(float) == 4);

namespace {

constexpr int kEngineSrI = static_cast<int>(kEngineSr);  // kick.js:16, the int form of bd::kEngineSr

// kick.js:367 (the alphabet) and :368 (inverse table, -1 = not a base64 character).
constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int b64Index(unsigned char ch) noexcept
{
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9') return ch - '0' + 52;
    if (ch == '+') return 62;
    if (ch == '/') return 63;
    return -1;
}

std::uint16_t rd16(const std::uint8_t* p) noexcept
{
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t rd32(const std::uint8_t* p) noexcept
{
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8)
           | (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

bool fail(std::string* err, const char* msg)
{
    if (err != nullptr) *err = msg;
    return false;
}

bool tagIs(const std::uint8_t* p, const char* t) noexcept
{
    return p[0] == static_cast<std::uint8_t>(t[0]) && p[1] == static_cast<std::uint8_t>(t[1])
           && p[2] == static_cast<std::uint8_t>(t[2]) && p[3] == static_cast<std::uint8_t>(t[3]);
}

// name: control characters (below 0x20, 0x7f) removed, then at most 64 characters (UTF-8 sequences stay whole).
std::string cleanName(const std::string& in)
{
    std::string out;
    std::size_t chars = 0;
    for (const char c : in) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7f) continue;
        const bool lead = (u & 0xC0) != 0x80;
        if (lead) {
            if (chars == 64) break;
            ++chars;
        } else if (chars == 0) {
            continue;  // stray continuation byte at the start
        }
        out.push_back(c);
    }
    return out;
}

bool cleanNonFinite(std::vector<float>& x) noexcept
{
    bool changed = false;
    for (float& v : x) {
        if (!std::isfinite(v)) {
            v = 0.0f;
            changed = true;
        }
    }
    return changed;
}

bool validSr(int sr) noexcept { return sr >= 3000 && sr <= 768000; }

// kick.js:345. Output length of resampleJs before any cap.
std::size_t resampledLength(std::size_t n, int srIn, int srOut)
{
    if (srIn == srOut) return n;
    const double ratio = static_cast<double>(srOut) / static_cast<double>(srIn);
    return static_cast<std::size_t>(std::floor(static_cast<double>(n) * ratio));
}

std::shared_ptr<const LayerSample> finish(std::vector<float> pcm, std::string b64, int srcSr, const std::string& name,
                                          std::size_t maxFrames, bool reencode)
{
    if (maxFrames > 0 && pcm.size() > maxFrames) {
        pcm.resize(maxFrames);
        reencode = true;
    }
    if (pcm.empty()) return nullptr;
    auto s = std::make_shared<LayerSample>();
    if (reencode) {
        s->b64 = f32ToB64(pcm);
        s->srcSr = kEngineSrI;
    } else {
        s->b64 = std::move(b64);
        s->srcSr = srcSr;
    }
    s->name = cleanName(name);
    s->hash = hashPcm(pcm);
    s->pcm = std::move(pcm);
    return s;
}

}  // namespace

// kick.js:368-375
std::string b64Encode(const std::uint8_t* u8, std::size_t size)
{
    std::string s;
    s.reserve((size + 2) / 3 * 4);
    for (std::size_t i = 0; i < size; i += 3) {
        const std::uint32_t n = (static_cast<std::uint32_t>(u8[i]) << 16)
                                | (static_cast<std::uint32_t>(i + 1 < size ? u8[i + 1] : 0) << 8)
                                | static_cast<std::uint32_t>(i + 2 < size ? u8[i + 2] : 0);
        s.push_back(kB64[(n >> 18) & 63]);
        s.push_back(kB64[(n >> 12) & 63]);
        s.push_back(i + 1 < size ? kB64[(n >> 6) & 63] : '=');
        s.push_back(i + 2 < size ? kB64[n & 63] : '=');
    }
    return s;
}

// kick.js:376-386
std::vector<std::uint8_t> b64Decode(const std::string& in)
{
    // Streaming: a 4-character accumulator, memory is the output only (no index vector). Characters outside the
    // alphabet ('=', spaces, anything else) are skipped as before.
    std::vector<std::uint8_t> out;
    out.reserve(in.size() / 4 * 3 + 3);
    std::uint32_t acc = 0;
    int have = 0;
    for (const char ch : in) {
        const int k = b64Index(static_cast<unsigned char>(ch));
        if (k < 0) continue;
        acc = (acc << 6) | static_cast<std::uint32_t>(k);
        if (++have == 4) {
            out.push_back(static_cast<std::uint8_t>((acc >> 16) & 255));
            out.push_back(static_cast<std::uint8_t>((acc >> 8) & 255));
            out.push_back(static_cast<std::uint8_t>(acc & 255));
            acc = 0;
            have = 0;
        }
    }
    // A tail of 2 characters gives 1 byte, of 3 gives 2; a lone trailing character adds nothing (JS drops the write).
    if (have == 2) {
        out.push_back(static_cast<std::uint8_t>((acc >> 4) & 255));
    } else if (have == 3) {
        out.push_back(static_cast<std::uint8_t>((acc >> 10) & 255));
        out.push_back(static_cast<std::uint8_t>((acc >> 2) & 255));
    }
    return out;
}

// kick.js:387
std::vector<float> b64ToF32(const std::string& s)
{
    const std::vector<std::uint8_t> u = b64Decode(s);
    std::vector<float> f(u.size() / 4);
    if (!f.empty()) std::memcpy(f.data(), u.data(), f.size() * 4);
    return f;
}

// kick.js:386
std::string f32ToB64(const std::vector<float>& f)
{
    return b64Encode(reinterpret_cast<const std::uint8_t*>(f.data()), f.size() * 4);
}

// kick.js:701-736
bool parseWav(const std::uint8_t* u8, std::size_t len, WavData& out, std::string* err)
{
    out = WavData{};
    if (u8 == nullptr || len < 12 || !tagIs(u8, "RIFF") || !tagIs(u8 + 8, "WAVE"))
        return fail(err, "not a RIFF/WAVE file");  // kick.js:706
    std::size_t o = 12;
    bool haveFmt = false, haveData = false;
    unsigned format = 0, channels = 0, align = 0, bits = 0;
    std::uint32_t sr = 0;
    std::size_t dataO = 0, dataSize = 0;
    while (o + 8 <= len) {
        const std::uint8_t* hdr = u8 + o;
        std::size_t size = rd32(hdr + 4);
        const std::size_t body = o + 8;
        if (tagIs(hdr, "fmt ")) {
            if (body + 16 > len) return fail(err, "WAV fmt chunk is cut off");
            format = rd16(u8 + body);
            channels = rd16(u8 + body + 2);
            sr = rd32(u8 + body + 4);
            align = rd16(u8 + body + 12);
            bits = rd16(u8 + body + 14);
            if (format == 0xfffe && size >= 26) {
                if (body + 26 > len) return fail(err, "WAV fmt chunk is cut off");
                format = rd16(u8 + body + 24);
            }
            haveFmt = true;
        } else if (tagIs(hdr, "data")) {
            if (size == 0 || size == 0xffffffffu || body + size > len) size = len - body;
            dataO = body;
            dataSize = size;
            haveData = true;
        }
        if (haveData && haveFmt) break;
        o = body + size + (size & 1);
    }
    if (!haveFmt || !haveData) return fail(err, "WAV without fmt or data chunk");  // kick.js:719
    if (!(format == 1 || format == 3)) return fail(err, "unsupported WAV format");
    if (channels == 0) return fail(err, "WAV without channels");
    const bool okBits = format == 3 ? (bits == 32 || bits == 64) : (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    if (!okBits) return fail(err, "unsupported bit depth");
    const std::size_t bps = bits / 8;
    if (align == 0) align = static_cast<unsigned>(channels * bps);  // kick.js:721
    if (align < channels * bps || align > 65535) return fail(err, "WAV block align does not fit the channels");
    const std::size_t frames = dataSize / align;
    try {
        out.channels.assign(channels, std::vector<float>(frames));
    } catch (const std::bad_alloc&) {
        return fail(err, "WAV is too large");
    }
    for (std::size_t i = 0; i < frames; ++i) {
        for (unsigned c = 0; c < channels; ++c) {
            const std::uint8_t* p = u8 + dataO + i * align + c * bps;
            double v;
            if (format == 3) {
                if (bits == 64) {
                    std::uint64_t raw = static_cast<std::uint64_t>(rd32(p)) | (static_cast<std::uint64_t>(rd32(p + 4)) << 32);
                    double dv;
                    std::memcpy(&dv, &raw, 8);
                    v = dv;
                } else {
                    const std::uint32_t raw = rd32(p);
                    float fv;
                    std::memcpy(&fv, &raw, 4);
                    v = fv;
                }
            } else if (bits == 8) {
                v = (static_cast<int>(p[0]) - 128) / 128.0;
            } else if (bits == 16) {
                v = static_cast<std::int16_t>(rd16(p)) / 32768.0;
            } else if (bits == 24) {
                int n = p[0] | (p[1] << 8) | (p[2] << 16);
                if (n & 0x800000) n -= 0x1000000;
                v = n / 8388608.0;
            } else {
                v = static_cast<std::int32_t>(rd32(p)) / 2147483648.0;
            }
            out.channels[c][i] = static_cast<float>(v);
        }
    }
    out.sr = static_cast<int>(std::min<std::uint32_t>(sr, 0x7fffffffu));
    out.bits = static_cast<int>(bits);
    out.isFloat = format == 3;
    return true;
}

// kick.js:737-742
std::vector<float> toMono(const std::vector<std::vector<float>>& ch)
{
    if (ch.empty()) return {};
    if (ch.size() == 1) return ch[0];
    const std::size_t n = ch[0].size();
    std::vector<float> m(n);
    for (std::size_t i = 0; i < n; ++i) {
        double s = 0;
        for (std::size_t c = 0; c < ch.size(); ++c) s += ch[c][i];
        m[i] = static_cast<float>(s / static_cast<double>(ch.size()));
    }
    return m;
}

// kick.js:342-366
std::vector<float> resampleJs(const std::vector<float>& x, int srIn, int srOut, std::size_t maxOut)
{
    if (srIn == srOut) {  // kick.js:343
        std::vector<float> c(x);
        if (maxOut > 0 && c.size() > maxOut) c.resize(maxOut);
        return c;
    }
    const double ratio = static_cast<double>(srOut) / static_cast<double>(srIn);
    std::size_t n = resampledLength(x.size(), srIn, srOut);  // kick.js:345
    if (maxOut > 0 && n > maxOut) n = maxOut;
    std::vector<float> y(n);
    constexpr int Z = 32, RES = 256;                                            // kick.js:346
    const double cut = std::min(1.0, ratio) * 0.95;                              // kick.js:346
    const int W = static_cast<int>(std::ceil(Z / cut));
    const double beta = 9, i0b = dsp::besselI0(beta);
    std::vector<double> tab(static_cast<std::size_t>(Z) * RES + 2);              // kick.js:347
    for (std::size_t i = 0; i < tab.size(); ++i) {
        const double u = static_cast<double>(i) / RES, r = u / Z;
        tab[i] = (u == 0 ? 1.0 : jsm::sin(jsm::kPi * u) / (jsm::kPi * u)) * (r < 1 ? dsp::besselI0(beta * jsm::sqrt(1 - r * r)) / i0b : 0.0);
    }
    const long long xl = static_cast<long long>(x.size());
    for (std::size_t m = 0; m < n; ++m) {  // kick.js:352
        const double t = static_cast<double>(m) / ratio;
        const long long i0 = static_cast<long long>(std::floor(t));
        double acc = 0;
        for (long long k = i0 - W + 1; k <= i0 + W; ++k) {
            if (k < 0 || k >= xl) continue;
            const double u = std::fabs(t - static_cast<double>(k)) * cut * RES, jf = std::floor(u);
            if (jf >= Z * RES) continue;
            const std::size_t j = static_cast<std::size_t>(jf);
            acc += static_cast<double>(x[static_cast<std::size_t>(k)]) * (tab[j] + (tab[j + 1] - tab[j]) * (u - jf));
        }
        y[m] = static_cast<float>(acc * cut);
    }
    return y;
}

std::uint64_t hashPcm(const std::vector<float>& pcm)
{
    std::uint64_t h = 14695981039346656037ull;
    const auto* p = reinterpret_cast<const std::uint8_t*>(pcm.data());
    const std::size_t n = pcm.size() * 4;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

std::shared_ptr<const LayerSample> makeSample(int sr, std::string b64, std::string name, std::size_t maxFrames)
{
    try {
        if (!validSr(sr)) return nullptr;
        std::vector<float> x = b64ToF32(b64);  // kick.js:404
        if (x.empty()) return nullptr;
        bool cleaned = cleanNonFinite(x);
        // Cut = the full 48 kHz result is longer than maxFrames (pcm itself is already computed only up to the cap).
        const bool cut = maxFrames > 0 && resampledLength(x.size(), sr, kEngineSrI) > maxFrames;
        std::vector<float> pcm = sr != kEngineSrI ? resampleJs(x, sr, kEngineSrI, maxFrames) : std::move(x);  // kick.js:405
        cleaned = cleanNonFinite(pcm) || cleaned;
        return finish(std::move(pcm), std::move(b64), sr, name, maxFrames, cleaned || cut);
    } catch (...) {
        return nullptr;
    }
}

std::shared_ptr<const LayerSample> importWav(const std::uint8_t* bytes, std::size_t size, std::string name,
                                             std::size_t maxFrames, std::string* err)
{
    try {
        WavData w;
        if (!parseWav(bytes, size, w, err)) return nullptr;
        if (!validSr(w.sr)) {
            if (err != nullptr) *err = "unsupported sample rate";
            return nullptr;
        }
        std::vector<float> mono = toMono(w.channels);
        w.channels.clear();
        if (mono.empty()) {
            if (err != nullptr) *err = "WAV has no audio";
            return nullptr;
        }
        cleanNonFinite(mono);
        std::vector<float> pcm = resampleJs(mono, w.sr, kEngineSrI, maxFrames);  // kick.js:760
        cleanNonFinite(pcm);
        auto s = finish(std::move(pcm), std::string(), kEngineSrI, name, maxFrames, true);
        if (!s && err != nullptr) *err = "WAV has no audio";
        return s;
    } catch (...) {
        if (err != nullptr) *err = "import failed";
        return nullptr;
    }
}

}  // namespace bd
