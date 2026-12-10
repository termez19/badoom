#include "wav.h"

#include <cmath>
#include <cstddef>
#include <cstdio>

namespace bd::cli {

namespace {

void put16 (std::vector<unsigned char>& b, uint32_t v)
{
    b.push_back (static_cast<unsigned char> (v & 0xff));
    b.push_back (static_cast<unsigned char> ((v >> 8) & 0xff));
}

void put32 (std::vector<unsigned char>& b, uint32_t v)
{
    put16 (b, v & 0xffff);
    put16 (b, v >> 16);
}

void putTag (std::vector<unsigned char>& b, const char* tag)
{
    for (int i = 0; i < 4; ++i)
        b.push_back (static_cast<unsigned char> (tag[i]));
}

}  // namespace

WavResult writeWav24 (const std::string& path, const std::vector<float>& samples, int sampleRate,
                      const std::vector<float>* right)
{
    WavResult r;
    if (right != nullptr && right->size() != samples.size())
    {
        r.error = "left and right channels differ in length";
        return r;
    }
    const uint32_t channels = right != nullptr ? 2 : 1;
    const uint32_t dataBytes = static_cast<uint32_t> (samples.size() * 3 * channels);

    std::vector<unsigned char> b;
    b.reserve (44 + dataBytes);
    putTag (b, "RIFF");
    put32 (b, 36 + dataBytes);
    putTag (b, "WAVE");
    putTag (b, "fmt ");
    put32 (b, 16);
    put16 (b, 1);                                        // PCM
    put16 (b, channels);
    put32 (b, static_cast<uint32_t> (sampleRate));
    put32 (b, static_cast<uint32_t> (sampleRate) * 3 * channels);   // byte rate
    put16 (b, 3 * channels);                             // block align
    put16 (b, 24);
    putTag (b, "data");
    put32 (b, dataBytes);

    auto putSample = [&] (float f) {
        double v = std::isnan (f) ? 0.0 : static_cast<double> (f);
        if (std::fabs (v) > r.peak)
            r.peak = std::fabs (v);
        if (v > 1.0 || v < -1.0)
        {
            ++r.clipped;
            v = v > 0 ? 1.0 : -1.0;
        }
        const int32_t q = static_cast<int32_t> (std::lround (v * 8388607.0));
        const uint32_t u = static_cast<uint32_t> (q) & 0xffffff;
        b.push_back (static_cast<unsigned char> (u & 0xff));
        b.push_back (static_cast<unsigned char> ((u >> 8) & 0xff));
        b.push_back (static_cast<unsigned char> ((u >> 16) & 0xff));
    };
    for (size_t i = 0; i < samples.size(); ++i)
    {
        putSample (samples[i]);
        if (right != nullptr)
            putSample ((*right)[i]);
    }

    std::FILE* fp = std::fopen (path.c_str(), "wb");
    if (fp == nullptr)
    {
        r.error = "cannot open " + path + " for writing";
        return r;
    }
    const bool wrote = std::fwrite (b.data(), 1, b.size(), fp) == b.size();
    const bool closed = std::fclose (fp) == 0;
    if (!wrote || !closed)
    {
        r.error = "write failed: " + path;
        return r;
    }
    r.ok = true;
    return r;
}

}  // namespace bd::cli
