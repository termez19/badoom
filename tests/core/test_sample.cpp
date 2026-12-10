#include "core/sample.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace {

// Node output of ref/js/kick.js (resample, f32ToB64, bytesToB64), 9 significant digits = exact Float32.
const std::vector<float> kRefIn = { -0.500000000f, -0.410494953f, -0.327589393f, -0.257293284f, -0.204490229f, -0.172501251f, -0.162788093f, -0.174822658f, -0.206134200f, -0.252530038f, -0.308470011f, -0.367561430f, -0.423130125f, -0.468816549f, -0.499143928f, -0.510007501f, -0.499041140f, -0.465828657f, -0.411941111f, -0.340796381f, -0.257353872f, -0.167671531f, -0.0783646628f, 0.00398494117f, 0.0734169632f, 0.125124991f, 0.155885831f, 0.164347455f, 0.151149720f, 0.118867308f, 0.0717796236f, 0.0154886059f, -0.0435816944f, -0.0987589732f, -0.143718675f, -0.173048943f, -0.182734057f, -0.170513153f, -0.136082128f, -0.0811208934f, -0.00914322957f, 0.0748170540f, 0.164655760f, 0.253743619f, 0.335518390f, 0.404071093f, 0.454673916f, 0.484202355f, 0.491414458f, 0.477061719f, 0.443821967f, 0.396060139f, 0.339438409f, 0.280410349f, 0.225644499f, 0.181428671f, 0.153108239f, 0.144608751f, 0.158085153f, 0.193729386f, 0.249753192f, 0.322547853f, 0.407006592f, 0.496980667f };
const std::vector<float> kRef441 = { -0.486355722f, -0.444582254f, -0.312720537f, -0.297387660f, -0.200144708f, -0.196385831f, -0.156931698f, -0.168160662f, -0.184950784f, -0.213546351f, -0.267543793f, -0.309511304f, -0.373514324f, -0.416942894f, -0.465208441f, -0.493481815f, -0.508535266f, -0.506944835f, -0.482554764f, -0.444949627f, -0.385984838f, -0.318027407f, -0.238225505f, -0.155871138f, -0.0741393641f, 0.00178774400f, 0.0661825091f, 0.116866417f, 0.149484411f, 0.163975298f, 0.159429416f, 0.137772620f, 0.101529919f, 0.0545268059f, 0.00147614290f, -0.0526458286f, -0.102531999f, -0.143519774f, -0.171164542f, -0.182653353f, -0.175637871f, -0.149863720f, -0.106204979f, -0.0462872572f, 0.0250378065f, 0.105854243f, 0.187856227f, 0.269747883f, 0.342845976f, 0.404990315f, 0.452890456f, 0.479888380f, 0.493772954f, 0.481191635f, 0.461124867f, 0.418053091f, 0.371981978f, 0.318722785f, 0.260559499f, 0.221247956f, 0.169053495f, 0.161413088f, 0.135620177f, 0.162012979f, 0.182974204f, 0.226048842f, 0.312744528f, 0.331182182f, 0.523559153f };
const std::vector<float> kRef96 = { -0.352922827f, -0.370585978f, -0.178963006f, -0.181055784f, -0.192108899f, -0.319540292f, -0.414333284f, -0.506107867f, -0.493589938f, -0.416150540f, -0.254149497f, -0.0807876065f, 0.0752653927f, 0.154416814f, 0.152416483f, 0.0705579296f, -0.0422732383f, -0.145216376f, -0.180978686f, -0.138125420f, -0.00682299258f, 0.162116528f, 0.338171363f, 0.452071249f, 0.493743330f, 0.442076057f, 0.340186566f, 0.226493835f, 0.149736956f, 0.165641457f, 0.234317660f, 0.442303360f };

void put16(std::vector<std::uint8_t>& b, unsigned v) { b.push_back(v & 255); b.push_back((v >> 8) & 255); }
void put32(std::vector<std::uint8_t>& b, std::uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back((v >> (8 * i)) & 255); }
void putTag(std::vector<std::uint8_t>& b, const char* t) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(t[i])); }

struct WavSpec {
    unsigned format = 1;       // 1 PCM, 3 float, 0xfffe extensible
    unsigned subFormat = 1;    // used when format == 0xfffe
    unsigned channels = 1;
    std::uint32_t sr = 48000;
    unsigned bits = 16;
    bool oddChunkBefore = false;
    std::uint32_t dataSizeField = 0;   // 0 = real size
    bool useDataSizeField = false;
    std::size_t cutBytes = 0;          // drop this many bytes from the end of the file
};

// Frames are given per channel as doubles in -1..1; written in the format of the spec.
std::vector<std::uint8_t> buildWav(const WavSpec& s, const std::vector<std::vector<double>>& ch)
{
    std::vector<std::uint8_t> data;
    const std::size_t frames = ch.empty() ? 0 : ch[0].size();
    for (std::size_t i = 0; i < frames; ++i)
        for (unsigned c = 0; c < s.channels; ++c) {
            const double v = ch[c][i];
            const unsigned fmt = s.format == 0xfffe ? s.subFormat : s.format;
            if (fmt == 3 && s.bits == 64) {
                std::uint64_t r; std::memcpy(&r, &v, 8);
                put32(data, static_cast<std::uint32_t>(r)); put32(data, static_cast<std::uint32_t>(r >> 32));
            } else if (fmt == 3) {
                const float f = static_cast<float>(v); std::uint32_t r; std::memcpy(&r, &f, 4); put32(data, r);
            } else if (s.bits == 8) {
                data.push_back(static_cast<std::uint8_t>(std::lround(v * 128.0) + 128));
            } else if (s.bits == 16) {
                put16(data, static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(v * 32768.0))));
            } else if (s.bits == 24) {
                const long n = std::lround(v * 8388608.0);
                const std::uint32_t u = static_cast<std::uint32_t>(n) & 0xffffff;
                data.push_back(u & 255); data.push_back((u >> 8) & 255); data.push_back((u >> 16) & 255);
            } else {
                put32(data, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(v * 2147483648.0))));
            }
        }
    std::vector<std::uint8_t> b;
    putTag(b, "RIFF"); put32(b, 0); putTag(b, "WAVE");
    if (s.oddChunkBefore) { putTag(b, "LIST"); put32(b, 3); b.push_back(1); b.push_back(2); b.push_back(3); b.push_back(0); }
    putTag(b, "fmt ");
    const bool ext = s.format == 0xfffe;
    put32(b, ext ? 40 : 16);
    put16(b, s.format); put16(b, s.channels); put32(b, s.sr);
    const unsigned bps = s.bits / 8;
    put32(b, s.sr * bps * s.channels); put16(b, bps * s.channels); put16(b, s.bits);
    if (ext) {
        put16(b, 22); put16(b, s.bits); put32(b, 3);
        put16(b, s.subFormat); for (int i = 0; i < 14; ++i) b.push_back(0);
    }
    putTag(b, "data");
    put32(b, s.useDataSizeField ? s.dataSizeField : static_cast<std::uint32_t>(data.size()));
    b.insert(b.end(), data.begin(), data.end());
    put32(b, 0);  // placeholder replaced below
    b.resize(b.size() - 4);
    const std::uint32_t riff = static_cast<std::uint32_t>(b.size() - 8);
    for (int i = 0; i < 4; ++i) b[4 + i] = (riff >> (8 * i)) & 255;
    if (s.cutBytes) b.resize(b.size() - s.cutBytes);
    return b;
}

std::vector<std::vector<double>> ramp(std::size_t n, unsigned channels = 1)
{
    std::vector<std::vector<double>> ch(channels, std::vector<double>(n));
    for (std::size_t i = 0; i < n; ++i)
        for (unsigned c = 0; c < channels; ++c) ch[c][i] = (static_cast<double>(i % 17) - 8.0) / 8.0 * (c == 0 ? 0.5 : 0.25);
    return ch;
}

bool parse(const std::vector<std::uint8_t>& b, bd::WavData& w, std::string* err = nullptr)
{
    return bd::parseWav(b.data(), b.size(), w, err);
}

}  // namespace

TEST_CASE ("sample_b64_matches_js_and_round_trips")
{
    const std::vector<float> f = { 0.5f, -0.25f, 0.125f, 1.0f, -1.0f };
    CHECK (bd::f32ToB64 (f) == "AAAAPwAAgL4AAAA+AACAPwAAgL8=");
    CHECK (bd::b64ToF32 ("AAAAPwAAgL4AAAA+AACAPwAAgL8=") == f);

    const std::vector<std::uint8_t> seven = { 1, 38, 75, 112, 149, 186, 223 };
    CHECK (bd::b64Encode (seven.data(), seven.size()) == "ASZLcJW63w==");

    // every length 0..10: round trip, padding 0, 1 and 2 characters
    for (std::size_t n = 0; n <= 10; ++n) {
        std::vector<std::uint8_t> v (n);
        for (std::size_t i = 0; i < n; ++i) v[i] = static_cast<std::uint8_t> (i * 53 + 7);
        const std::string s = bd::b64Encode (v.data(), n);
        CHECK (s.size() == (n + 2) / 3 * 4);
        const std::size_t pad = (3 - n % 3) % 3;
        CHECK (s.size() >= pad);
        CHECK (s.substr (s.size() - pad) == std::string (pad, '='));
        CHECK (bd::b64Decode (s) == v);
    }
    // decode skips foreign characters, and works without padding
    CHECK (bd::b64Decode ("AS ZL\ncJW6\r3w") == seven);
    CHECK (bd::b64Decode ("ASZLcJW63w") == seven);
    CHECK (bd::b64Decode ("").empty());
    CHECK (bd::b64Decode ("A").empty());                 // a lone character gives no byte, as JS
    CHECK (bd::b64Decode ("AA").size() == 1);
    // a tail shorter than 4 bytes is dropped by b64ToF32
    CHECK (bd::b64ToF32 (bd::b64Encode (seven.data(), seven.size())).size() == 1);
}

TEST_CASE ("sample_parse_wav_integer_and_float_formats")
{
    const std::vector<std::vector<double>> src = ramp (40);
    struct Case { unsigned fmt; unsigned bits; double tol; };
    const Case cases[] = { { 1, 8, 1.0 / 128 }, { 1, 16, 1e-4 }, { 1, 24, 1e-6 }, { 1, 32, 1e-7 }, { 3, 32, 1e-7 }, { 3, 64, 1e-8 } };
    for (const Case& c : cases) {
        WavSpec s; s.format = c.fmt; s.bits = c.bits; s.sr = 44100;
        bd::WavData w; std::string err;
        INFO ("format " << c.fmt << " bits " << c.bits);
        REQUIRE (parse (buildWav (s, src), w, &err));
        CHECK (w.sr == 44100);
        CHECK (w.bits == static_cast<int> (c.bits));
        CHECK (w.isFloat == (c.fmt == 3));
        REQUIRE (w.channels.size() == 1);
        REQUIRE (w.channels[0].size() == 40);
        for (std::size_t i = 0; i < 40; ++i) CHECK (std::fabs (w.channels[0][i] - src[0][i]) <= c.tol);
    }
}

TEST_CASE ("sample_parse_wav_exact_values_as_js")
{
    // kick.js:728-731: 16 bit v / 32768, 8 bit (u - 128) / 128, 24 bit v / 8388608
    std::vector<std::uint8_t> b;
    WavSpec s; s.bits = 16;
    b = buildWav (s, { { 0.5, -1.0 } });
    bd::WavData w; REQUIRE (parse (b, w));
    CHECK (w.channels[0][0] == 0.5f);
    CHECK (w.channels[0][1] == -1.0f);
    s.bits = 8;
    b = buildWav (s, { { 0.0, 0.5, -1.0 } });
    REQUIRE (parse (b, w));
    CHECK (w.channels[0][0] == 0.0f);
    CHECK (w.channels[0][1] == 0.5f);
    CHECK (w.channels[0][2] == -1.0f);
    s.bits = 24;
    b = buildWav (s, { { 0.25, -0.5 } });
    REQUIRE (parse (b, w));
    CHECK (w.channels[0][0] == 0.25f);
    CHECK (w.channels[0][1] == -0.5f);
}

TEST_CASE ("sample_parse_wav_stereo_extensible_odd_chunk")
{
    const auto src = ramp (30, 2);
    bd::WavData w; std::string err;
    {
        WavSpec s; s.channels = 2; s.bits = 24;
        REQUIRE (parse (buildWav (s, src), w, &err));
        REQUIRE (w.channels.size() == 2);
        CHECK (w.channels[0].size() == 30);
        for (std::size_t i = 0; i < 30; ++i) {
            CHECK (std::fabs (w.channels[0][i] - src[0][i]) <= 1e-6);
            CHECK (std::fabs (w.channels[1][i] - src[1][i]) <= 1e-6);
        }
    }
    {   // WAVE_FORMAT_EXTENSIBLE with a float sub format
        WavSpec s; s.format = 0xfffe; s.subFormat = 3; s.channels = 2; s.bits = 32;
        REQUIRE (parse (buildWav (s, src), w, &err));
        CHECK (w.isFloat);
        CHECK (w.bits == 32);
        REQUIRE (w.channels.size() == 2);
        CHECK (std::fabs (w.channels[1][5] - src[1][5]) <= 1e-8);
    }
    {   // WAVE_FORMAT_EXTENSIBLE with a PCM sub format
        WavSpec s; s.format = 0xfffe; s.subFormat = 1; s.bits = 16;
        REQUIRE (parse (buildWav (s, ramp (10)), w, &err));
        CHECK_FALSE (w.isFloat);
        CHECK (w.channels[0].size() == 10);
    }
    {   // an odd sized chunk (3 bytes + 1 pad) before fmt
        WavSpec s; s.oddChunkBefore = true; s.bits = 16;
        REQUIRE (parse (buildWav (s, ramp (12)), w, &err));
        CHECK (w.channels[0].size() == 12);
        CHECK (std::fabs (w.channels[0][3] - ramp (12)[0][3]) <= 1e-4);
    }
}

TEST_CASE ("sample_parse_wav_data_size_field_and_truncation")
{
    bd::WavData w; std::string err;
    {   // data size 0 and 0xffffffff = to the end of the file
        WavSpec s; s.bits = 16; s.useDataSizeField = true;
        s.dataSizeField = 0;
        REQUIRE (parse (buildWav (s, ramp (20)), w, &err));
        CHECK (w.channels[0].size() == 20);
        s.dataSizeField = 0xffffffffu;
        REQUIRE (parse (buildWav (s, ramp (20)), w, &err));
        CHECK (w.channels[0].size() == 20);
    }
    {   // truncated file: the data size field points past the end, the frames that exist are read
        WavSpec s; s.bits = 16; s.cutBytes = 10;
        REQUIRE (parse (buildWav (s, ramp (20)), w, &err));
        CHECK (w.channels[0].size() == 15);
        s.cutBytes = 11;   // half a frame is dropped
        REQUIRE (parse (buildWav (s, ramp (20)), w, &err));
        CHECK (w.channels[0].size() == 14);
    }
    {   // zero frames parse fine (and make no sample)
        WavSpec s; s.bits = 16;
        REQUIRE (parse (buildWav (s, ramp (0)), w, &err));
        CHECK (w.channels.size() == 1);
        CHECK (w.channels[0].empty());
    }
}

TEST_CASE ("sample_parse_wav_rejects_bad_files")
{
    bd::WavData w; std::string err;
    const std::vector<std::uint8_t> junk = { 'R', 'I', 'F', 'X', 0, 0, 0, 0, 'W', 'A', 'V', 'E' };
    CHECK_FALSE (parse (junk, w, &err));
    CHECK_FALSE (err.empty());
    CHECK_FALSE (parse ({}, w, &err));
    CHECK_FALSE (parse ({ 'R', 'I', 'F', 'F' }, w, &err));
    CHECK_FALSE (bd::parseWav (nullptr, 100, w, &err));

    WavSpec s; s.bits = 16;
    auto good = buildWav (s, ramp (20));
    // header only: no fmt or data
    CHECK_FALSE (parse (std::vector<std::uint8_t> (good.begin(), good.begin() + 12), w, &err));
    // fmt cut in the middle
    CHECK_FALSE (parse (std::vector<std::uint8_t> (good.begin(), good.begin() + 28), w, &err));
    // fmt without data
    CHECK_FALSE (parse (std::vector<std::uint8_t> (good.begin(), good.begin() + 36), w, &err));
    // unsupported format (ADPCM 2) and unsupported depth
    auto bad = good; bad[20] = 2;
    CHECK_FALSE (parse (bad, w, &err));
    bad = good; bad[34] = 12;
    CHECK_FALSE (parse (bad, w, &err));
    // zero channels
    bad = good; bad[22] = 0;
    CHECK_FALSE (parse (bad, w, &err));
    // block align too small for the channels (would read out of the data)
    bad = good; bad[32] = 1; bad[33] = 0;
    CHECK_FALSE (parse (bad, w, &err));
    // err pointer is optional
    CHECK_FALSE (bd::parseWav (junk.data(), junk.size(), w, nullptr));
}

TEST_CASE ("sample_to_mono_is_channel_average")
{
    const std::vector<std::vector<float>> st = { { 1.0f, 0.5f, -1.0f }, { 0.0f, 0.25f, 1.0f } };
    const auto m = bd::toMono (st);
    REQUIRE (m.size() == 3);
    CHECK (m[0] == 0.5f);
    CHECK (m[1] == 0.375f);
    CHECK (m[2] == 0.0f);
    const std::vector<std::vector<float>> one = { { 0.1f, 0.2f } };
    CHECK (bd::toMono (one) == one[0]);
    const std::vector<std::vector<float>> three = { { 0.3f }, { 0.6f }, { 0.9f } };
    CHECK (bd::toMono (three)[0] == static_cast<float> ((static_cast<double> (0.3f) + static_cast<double> (0.6f) + static_cast<double> (0.9f)) / 3.0));
    CHECK (bd::toMono ({}).empty());
}

TEST_CASE ("sample_resample_same_rate_is_a_copy")
{
    const auto y = bd::resampleJs (kRefIn, 48000, 48000);
    CHECK (y == kRefIn);
}

TEST_CASE ("sample_resample_length_is_floor")
{
    CHECK (bd::resampleJs (kRefIn, 44100, 48000).size() == 69);   // floor (64 * 48000 / 44100)
    CHECK (bd::resampleJs (kRefIn, 96000, 48000).size() == 32);
    CHECK (bd::resampleJs (kRefIn, 24000, 48000).size() == 128);
    CHECK (bd::resampleJs (kRefIn, 32000, 48000).size() == 96);
    CHECK (bd::resampleJs ({}, 44100, 48000).empty());
    CHECK (bd::resampleJs (kRefIn, 44100, 48000, 10).size() == 10);
}

TEST_CASE ("sample_resample_matches_kick_js")
{
    // kRef441 and kRef96 are the output of kick.js resample() in node for kRefIn.
    const auto a = bd::resampleJs (kRefIn, 44100, 48000);
    REQUIRE (a.size() == kRef441.size());
    for (std::size_t i = 0; i < a.size(); ++i) CHECK (std::fabs (a[i] - kRef441[i]) <= 1e-6f);
    const auto b = bd::resampleJs (kRefIn, 96000, 48000);
    REQUIRE (b.size() == kRef96.size());
    for (std::size_t i = 0; i < b.size(); ++i) CHECK (std::fabs (b[i] - kRef96[i]) <= 1e-6f);
    // maxOut is the head of the full result, bit for bit
    const auto head = bd::resampleJs (kRefIn, 44100, 48000, 20);
    REQUIRE (head.size() == 20);
    for (std::size_t i = 0; i < 20; ++i) CHECK (head[i] == a[i]);
}

TEST_CASE ("sample_hash_is_fnv1a_over_pcm_bytes")
{
    CHECK (bd::hashPcm ({}) == 14695981039346656037ull);
    CHECK (bd::hashPcm (kRefIn) == 0x2d8eda34763d6de7ull);   // node: FNV-1a 64 over the Float32 bytes of kRefIn
    std::vector<float> other = kRefIn;
    other[10] += 1e-6f;
    CHECK (bd::hashPcm (other) != bd::hashPcm (kRefIn));
}

TEST_CASE ("sample_make_sample_48k_keeps_text_and_name")
{
    const std::string b64 = bd::f32ToB64 (kRefIn);
    const auto s = bd::makeSample (48000, b64, "kick 1", bd::kMaxSampleFrames);
    REQUIRE (s);
    CHECK (s->srcSr == 48000);
    CHECK (s->b64 == b64);
    CHECK (s->pcm == kRefIn);
    CHECK (s->name == "kick 1");
    CHECK (s->hash == bd::hashPcm (kRefIn));
}

TEST_CASE ("sample_make_sample_44k_keeps_b64_and_sr")
{
    const std::string b64 = bd::f32ToB64 (kRefIn);
    const auto s = bd::makeSample (44100, b64, "x", bd::kMaxSampleFrames);
    REQUIRE (s);
    CHECK (s->srcSr == 44100);
    CHECK (s->b64 == b64);
    REQUIRE (s->pcm.size() == kRef441.size());
    for (std::size_t i = 0; i < s->pcm.size(); ++i) CHECK (std::fabs (s->pcm[i] - kRef441[i]) <= 1e-6f);
    CHECK (s->hash == bd::hashPcm (s->pcm));
    // save-load-save: feeding the stored text and rate again gives the same sample
    const auto s2 = bd::makeSample (s->srcSr, s->b64, s->name, bd::kMaxSampleFrames);
    REQUIRE (s2);
    CHECK (s2->b64 == s->b64);
    CHECK (s2->srcSr == s->srcSr);
    CHECK (s2->pcm == s->pcm);
    CHECK (s2->hash == s->hash);
}

TEST_CASE ("sample_make_sample_cap_cuts_and_reencodes")
{
    std::vector<float> x (1000);
    for (std::size_t i = 0; i < x.size(); ++i) x[i] = 0.5f * std::sin (0.05f * static_cast<float> (i));
    {   // 48 kHz, cut
        const auto s = bd::makeSample (48000, bd::f32ToB64 (x), "", 600);
        REQUIRE (s);
        CHECK (s->pcm.size() == 600);
        CHECK (s->srcSr == 48000);
        CHECK (bd::b64ToF32 (s->b64) == s->pcm);
        CHECK (std::equal (s->pcm.begin(), s->pcm.end(), x.begin()));
    }
    {   // 24 kHz: 2000 frames at 48 kHz, cut to 700, re-encoded at 48000
        const std::string b64 = bd::f32ToB64 (x);
        const auto s = bd::makeSample (24000, b64, "", 700);
        REQUIRE (s);
        CHECK (s->pcm.size() == 700);
        CHECK (s->srcSr == 48000);
        CHECK (s->b64 != b64);
        CHECK (bd::b64ToF32 (s->b64) == s->pcm);
        CHECK (s->hash == bd::hashPcm (s->pcm));
        // the cut head equals the head of the uncut result
        const auto full = bd::makeSample (24000, b64, "", 0);
        REQUIRE (full);
        CHECK (full->pcm.size() == 2000);
        CHECK (full->srcSr == 24000);
        CHECK (full->b64 == b64);
        CHECK (std::equal (s->pcm.begin(), s->pcm.end(), full->pcm.begin()));
    }
    {   // exactly at the cap: not cut, text untouched
        const std::string b64 = bd::f32ToB64 (x);
        const auto s = bd::makeSample (48000, b64, "", 1000);
        REQUIRE (s);
        CHECK (s->b64 == b64);
        CHECK (s->pcm.size() == 1000);
    }
    CHECK (bd::kMaxSampleFrames == 144000);
}

TEST_CASE ("sample_make_sample_non_finite_becomes_zero_and_reencodes")
{
    std::vector<float> x (200, 0.25f);
    x[10] = std::numeric_limits<float>::quiet_NaN();
    x[20] = std::numeric_limits<float>::infinity();
    x[30] = -std::numeric_limits<float>::infinity();
    const std::string b64 = bd::f32ToB64 (x);
    for (int sr : { 48000, 44100 }) {
        const auto s = bd::makeSample (sr, b64, "n", 0);
        REQUIRE (s);
        INFO ("sr " << sr);
        CHECK (s->srcSr == 48000);
        CHECK (s->b64 != b64);
        for (float v : s->pcm) CHECK (std::isfinite (v));
        CHECK (bd::b64ToF32 (s->b64) == s->pcm);
    }
    const auto s = bd::makeSample (48000, b64, "n", 0);
    CHECK (s->pcm[10] == 0.0f);
    CHECK (s->pcm[20] == 0.0f);
    CHECK (s->pcm[30] == 0.0f);
    CHECK (s->pcm[11] == 0.25f);
}

TEST_CASE ("sample_make_sample_name_and_bad_input")
{
    const std::string b64 = bd::f32ToB64 (kRefIn);
    CHECK (bd::makeSample (48000, b64, std::string ("a\tb\nc\x01") + "d\x7f" + "e", 0)->name == "abcde");
    const std::string longName (100, 'x');
    CHECK (bd::makeSample (48000, b64, longName, 0)->name == std::string (64, 'x'));
    // 64 characters, not bytes: 2-byte characters stay whole
    std::string ru;
    for (int i = 0; i < 70; ++i) ru += "\xD0\xB6";
    const auto n = bd::makeSample (48000, b64, ru, 0)->name;
    CHECK (n.size() == 128);
    CHECK (n == ru.substr (0, 128));

    CHECK_FALSE (bd::makeSample (48000, "", "", 0));
    CHECK_FALSE (bd::makeSample (48000, "AAA", "", 0));          // less than one float
    CHECK_FALSE (bd::makeSample (0, b64, "", 0));
    CHECK_FALSE (bd::makeSample (-5, b64, "", 0));
    CHECK_FALSE (bd::makeSample (1, b64, "", 0));                // would blow up to 48000 times the length
    CHECK_FALSE (bd::makeSample (100000000, b64, "", 0));
}

TEST_CASE ("sample_hash_differs_for_different_pcm")
{
    std::vector<float> a (100, 0.1f), b (100, 0.1f);
    b[99] = 0.2f;
    const auto sa = bd::makeSample (48000, bd::f32ToB64 (a), "", 0);
    const auto sb = bd::makeSample (48000, bd::f32ToB64 (b), "", 0);
    REQUIRE (sa);
    REQUIRE (sb);
    CHECK (sa->hash != sb->hash);
}

TEST_CASE ("sample_import_wav_stereo_44k_two_seconds")
{
    const std::size_t n = 88200;
    std::vector<std::vector<double>> ch (2, std::vector<double> (n));
    for (std::size_t i = 0; i < n; ++i) {
        ch[0][i] = 0.5 * std::sin (0.02 * static_cast<double> (i));
        ch[1][i] = 0.25 * std::sin (0.02 * static_cast<double> (i));
    }
    WavSpec s; s.channels = 2; s.sr = 44100; s.bits = 16;
    const auto wav = buildWav (s, ch);
    std::string err;
    const auto smp = bd::importWav (wav.data(), wav.size(), "two seconds", 0, &err);
    REQUIRE (smp);
    CHECK (err.empty());
    CHECK (smp->pcm.size() == 96000);
    CHECK (smp->srcSr == 48000);
    CHECK (smp->name == "two seconds");
    CHECK (bd::b64ToF32 (smp->b64) == smp->pcm);
    CHECK (smp->hash == bd::hashPcm (smp->pcm));
    // mono mix is the average of the channels: 0.375 sin, check the middle of the resampled signal
    const std::size_t m = 48000;
    const double t = static_cast<double> (m) / (48000.0 / 44100.0);
    CHECK (std::fabs (smp->pcm[m] - 0.375 * std::sin (0.02 * t)) < 2e-3);

    // with the cap (3 s default) nothing changes for 2 s, with a smaller cap the sample is cut
    const auto cut = bd::importWav (wav.data(), wav.size(), "c", 50000, &err);
    REQUIRE (cut);
    CHECK (cut->pcm.size() == 50000);
    CHECK (std::equal (cut->pcm.begin(), cut->pcm.end(), smp->pcm.begin()));
    CHECK (bd::importWav (wav.data(), wav.size(), "c", bd::kMaxSampleFrames, &err)->pcm.size() == 96000);
}

TEST_CASE ("sample_import_wav_failures_return_nullptr_and_message")
{
    std::string err;
    const std::vector<std::uint8_t> junk = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 };
    CHECK_FALSE (bd::importWav (junk.data(), junk.size(), "", 0, &err));
    CHECK_FALSE (err.empty());
    err.clear();
    CHECK_FALSE (bd::importWav (nullptr, 0, "", 0, &err));
    CHECK_FALSE (err.empty());
    err.clear();
    WavSpec s; s.bits = 16;
    const auto empty = buildWav (s, ramp (0));
    CHECK_FALSE (bd::importWav (empty.data(), empty.size(), "", 0, &err));   // 0 frames
    CHECK_FALSE (err.empty());
    CHECK_FALSE (bd::importWav (junk.data(), junk.size(), "", 0, nullptr));  // err pointer is optional
    // a rate the engine will not resample from
    s.sr = 1;
    const auto lowSr = buildWav (s, ramp (10));
    CHECK_FALSE (bd::importWav (lowSr.data(), lowSr.size(), "", 0, &err));
}

TEST_CASE ("sample_import_wav_48k_is_not_resampled")
{
    WavSpec s; s.bits = 32; s.format = 3;
    const auto src = ramp (500);
    const auto wav = buildWav (s, src);
    std::string err;
    const auto smp = bd::importWav (wav.data(), wav.size(), "", 0, &err);
    REQUIRE (smp);
    REQUIRE (smp->pcm.size() == 500);
    for (std::size_t i = 0; i < 500; ++i) CHECK (smp->pcm[i] == static_cast<float> (src[0][i]));
}
