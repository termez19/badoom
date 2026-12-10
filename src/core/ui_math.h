// UI math: the pure functions the native panels and glyphs draw from. Literal ports of ref/js/master.js and of the
// page code (synth-fine.html, "S:NNN" = its line). Pure C++, no state, doubles only. Worker / message thread, never the
// audio thread (dirtGlyph and filterResponseDb allocate).
#pragma once

#include <string>
#include <vector>

#include "core/dirt/dirt.h"
#include "core/master/master_settings.h"

namespace bd::uimath
{

// ---------------------------------------------------------------- master.js

// master.js:121-134: response of the FILTER in dB at each frequency (the filter is normalized first, as in the JS).
std::vector<double> filterResponseDb (const master::MasterSettings::Filter& filter, const std::vector<double>& freqs);

// master.js:165-172: magnitude (linear) of the side path relative to the mid at f Hz, width 1.
double sideGain (double xover, double f);

// master.js:419-426: the floating value next to an icon: 'LP 1.2k' / 'HP 120' / 'off', '50%' / 'mono', '+9.0 dB'.
enum class Stage { filter, wide, out };
std::string labelOf (Stage stage, const master::MasterSettings& settings);

// JS Number.prototype.toFixed for 0 and 1 digits (a tie of an exactly representable value rounds away from zero).
std::string toFixed (double x, int digits);

// ---------------------------------------------------------------- page: clip

// S:1523: the clip curve as the page draws it.
double clipCurve (double x, double k);

// S:1742 (cOut): output level in dB for an input level in dB, through push, mode, knee and the ceiling.
double clipOutDb (double inDb, double push, master::MasterSettings::Mode mode, double knee, double ceilingDb);

// ---------------------------------------------------------------- page: dirt glyph

// S:1432: the test sine of the glyph (872 samples a period, five periods, amplitude 0.9, Float32).
inline constexpr int kGlyphPeriod = 872;

// S:1437-1441 (glyph0): the real dirt on 5 periods of 55 Hz; values of periods 3-4 at j = 0..points, so points + 1 values
// (the page uses points = 72), each clamp(y, -0.95, 0.95). The page draws y = h / 2 - value * glyphScale (h).
std::vector<double> dirtGlyph (const dirt::DirtParams& set, int points = 72);
// S:1438: a = (h / 2 - 1) / 0.9
double glyphScale (double h);

// ---------------------------------------------------------------- page: glide and filter axes

// S:1257: glide time in ms from the icon axis u (0..1) and back (log feel: 90 ms near the middle).
double gOfU (double u);
double uOfG (double g);
// S:1258: the glide time snapped to the steps the page uses (1 ms below 100, 5 ms below 300, else 10 ms).
double gRound (double v);

// S:1556: the filter amount (-1..0 low-pass, 0..1 high-pass) of a cutoff in Hz; never -0.
double fAmtOf (bool lowPass, double hz);
// Inverse of fAmtOf (master.js:92-97 cutoff); amount 0 gives the open end (20000 Hz low-pass, 20 Hz high-pass), S:1555.
double hzOf (bool lowPass, double amount);

// ---------------------------------------------------------------- page: stage geometry

// S:585-604: the geometry of the main stage in page pixels (the Toph stage of mockup v10).
struct StageGeom
{
    static constexpr double kFmin = 20, kFmax = 2000;   // S:309 pitch strip range, log
    static constexpr double kFit = 0.9;                 // S:312 the kick fills this part of the width
    static constexpr double kOutDb = -1.2;              // S:313
    static constexpr double kGap = 30;                  // S:589

    // The one-header stage with the pitch strip over the lower half of the wave (mockup v10 `toph`/`low`,
    // VISUAL.md:1509): PT 36, PB = H - 26, WB = PB - GAP, ST = WB + GAP, ampPx = (WB - PT) / 2 - 8,
    // pitch zone FT = zero + 8 .. FB = WB - 4.
    double W = 1, H = 1;                                // clamped size
    double PL = 20, PR = 1, PT = 36, PB = 1, WB = 1, ST = 1;
    double FT = 11, FB = -9;                             // the pitch zone (yOfF 2000 Hz .. 20 Hz)
    double ampMargin = 8;                               // ampPx = (WB - PT) / 2 - ampMargin
    double V = 1000;                                    // the time span of the view in ms (S:574)

    // W >= 300, H >= 200 (floor of the given size). The V axis is the caller's.
    void setBounds (double w, double h);
    // The view span in ms. The page sets it to length / FIT (S:574, 608): see setLengthMs.
    void setViewMs (double ms);
    void setLengthMs (double lengthMs) { setViewMs (lengthMs / kFit); }

    static double outGain();                            // S:313 OUTG = 10^(OUT_DB / 20)

    double pxPerMs() const;                             // S:594
    double xOf (double tMs) const;                      // S:592
    double tOf (double x) const;                        // S:593
    double zeroY() const;                               // S:595
    double ampPx() const;                               // S:596
    double yOfG (double g) const;                       // S:597
    double gOfY (double y) const;                       // inverse of yOfG
    double yOfF (double hz) const;                      // S:601 (clamped to 20..2000, 10 px margins)
    double fOfY (double y) const;                       // S:602
    double gridStepMs() const;                          // S:604 tickStep
};

} // namespace bd::uimath
