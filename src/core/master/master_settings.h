// Master settings (literal port of ref/js/master.js, settings block). Pure C++20, no JUCE.
#pragma once

#include <string_view>

namespace bd::master {

struct MasterSettings {
    struct Filter {
        double amount = 0;   // -1 (low-pass closing) .. +1 (high-pass rising), 0 = off
        int slope = 12;      // 12 or 24 dB/oct
        double res = 0;      // 0 .. 0.9
        bool keepSub = false;
    } filter;

    struct Wide {
        double amount = 0;   // 0 .. 1
        double xover = 1500; // Hz, 300 .. 8000
        bool monoCheck = false;
    } wide;

    enum class Mode { clip, limit, both };

    struct Out {
        double push = 0;     // 0 .. 1
        Mode mode = Mode::limit;
        double knee = 0.35;  // 0 .. 1
        double release = 60; // ms, 10 .. 500
        double ceiling = -0.3; // dBFS, -12 .. 0
    } out;
};

// master.js:56-64. Non-finite -> default, clamps, slope >= 18 -> 24 else 12.
MasterSettings normalize (MasterSettings s);

// master.js:46 "clip" / "limit" / "both".
const char* modeName (MasterSettings::Mode m);
bool modeFromName (std::string_view name, MasterSettings::Mode& out);

} // namespace bd::master
