// StageText.h: the percent text that StageView and StageEditor share, checked against the two old copies on a grid. Also the
// places where the other "duplicates" (fms, rnd, lvl) differ, so that nobody merges them by mistake (the differences are
// written down in StageText.h).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <juce_core/juce_core.h>

#include "core/jsmath.h"
#include "plugin/ui/StageText.h"

namespace
{
    // The old copies, as they were before the merge.
    juce::String pctView (double g) { return juce::String (static_cast<long long> (std::llround (g * 100.0))) + "%"; }
    std::string pctEdit (double g) { return std::to_string (static_cast<long long> (std::llround (g * 100.0))) + "%"; }

    juce::String fmsView (double t)   // StageView.cpp
    {
        if (t < 10 && std::abs (t - std::round (t)) > 1e-9)
            return juce::String (t, 1) + " ms";
        return juce::String (static_cast<long long> (std::llround (t))) + " ms";
    }
    std::string fmsEdit (double t)   // StageEditor.cpp
    {
        const double r = std::round (t * 10.0) / 10.0;
        if (t < 10.0 && std::abs (r - std::round (r)) > 1e-9)
            return juce::String (r, 1).toStdString() + " ms";
        return std::to_string (static_cast<long long> (std::llround (t))) + " ms";
    }
    double rndJs (double t) { return t < 10 ? bd::jsRound (t * 10) / 10 : bd::jsRound (t); }   // CurveEdit.cpp
    double lvlJs (double g) { return std::min (std::max (bd::jsRound (g * 100) / 100, 0.0), 1.0); }
    double rndStd (double v) { return v < 10.0 ? std::round (v * 10.0) / 10.0 : std::round (v); }   // StageEditor.cpp
    double lvlStd (double v) { return std::clamp (std::round (v * 100.0) / 100.0, 0.0, 1.0); }
    bool sameBits (double a, double b) { return std::memcmp (&a, &b, sizeof a) == 0; }
}

TEST_CASE ("[stage_text] pctText is both old percent texts on a grid", "[stage_text]")
{
    int n = 0;
    // 0..100 % in steps of 0.001 of a level, and the negatives and levels past 1 a state may hold
    for (long i = -50000; i <= 150000; ++i)
    {
        const double g = static_cast<double> (i) * 0.001;
        const std::string now = bd::plugin::ui::pctText (g);
        REQUIRE (now == pctEdit (g));
        REQUIRE (juce::String (now) == pctView (g));
        ++n;
    }
    CHECK (n == 200001);
}

TEST_CASE ("[stage_text] fms of the view and of the editor are not the same text", "[stage_text]")
{
    int differ = 0, same = 0;
    for (long i = 0; i <= 600000; ++i)   // 0..6000 ms in 0.01 ms steps
    {
        const double t = static_cast<double> (i) * 0.01;
        if (fmsView (t).toStdString() == fmsEdit (t))
            ++same;
        else
            ++differ;
    }
    CHECK (same > 0);
    CHECK (differ > 0);   // so they stay two functions
    // two places that differ, with what each prints
    CHECK (fmsView (9.96).toStdString() == "10.0 ms");
    CHECK (fmsEdit (9.96) == "10 ms");
    CHECK (fmsView (0.25).toStdString() != fmsEdit (0.25));
    // from 10 ms and on a whole ms they agree
    for (double t : { 10.0, 10.4, 99.5, 120.0, 4000.0 })
        CHECK (fmsView (t).toStdString() == fmsEdit (t));
}

TEST_CASE ("[stage_text] rnd and lvl: the same from 0, a negative half and the zero sign differ", "[stage_text]")
{
    int rndNeg = 0, lvlBits = 0;
    for (long i = 0; i <= 600000; ++i)
    {
        const double t = static_cast<double> (i) * 0.01;
        REQUIRE (sameBits (rndJs (t), rndStd (t)));
    }
    for (long i = 0; i <= 120000; ++i)
    {
        const double g = static_cast<double> (i) * 0.001;
        REQUIRE (sameBits (lvlJs (g), lvlStd (g)));
    }
    for (long i = -2000; i < 0; ++i)
        rndNeg += rndJs (static_cast<double> (i) * 0.01) != rndStd (static_cast<double> (i) * 0.01) ? 1 : 0;
    for (long i = -20000; i < 0; ++i)
    {
        const double g = static_cast<double> (i) * 0.001;
        REQUIRE (lvlJs (g) == lvlStd (g));   // always 0: only the sign of that zero can differ
        lvlBits += sameBits (lvlJs (g), lvlStd (g)) ? 0 : 1;
    }
    CHECK (rndNeg > 0);
    CHECK (lvlBits > 0);
}
