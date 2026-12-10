// The noise tab of the LAYERS panel (PLAN v3.1 section 1 and C8, C10; mockup v10 part6.html, tab noise). A component of its
// own, 382 wide; the LAYERS panel (PanelLayer) puts it into its content. Top to bottom:
//   - a row of word sets (air hiss snap crunch thump): one click sets type, freq, freq end, sweep and q in one step;
//   - the spectrum: the response of the filter over the spectrum of the sound, ONE xy node (sideways = freq, up / down = q)
//     and a ring on the bottom axis for the end of the sweep (freq end);
//   - the burst in time (square-root axis, 0 .. 500 ms): handles for attack, hold, decay (sideways) and a line for sweep;
//     in whole mode the noise follows the envelope of the wave, a / h / d are hidden and only sweep stays;
//   - one row: lp bp hp | short whole (noiseType, noiseLen).
// Every control is a host parameter (noiseType, noiseFreq, noiseFreqEnd, noiseQ, noiseSweep, noiseAttack, noiseHold,
// noiseDecay, noiseLen); mixNoiseOn only dims the picture. One gesture on a picture = one history step. Message thread only.
// Built on PicCanvas, ModeRow and ParamBinding; the noise level lives in MIX, not here.
#pragma once

#include <functional>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/wave_view.h"
#include "plugin/ui/ModeRow.h"
#include "plugin/ui/PanelFilter.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class LayerNoise : public juce::Component
{
public:
    static constexpr int kWidth = 382;
    // layout (content coordinates)
    static constexpr int kWordsY = 0, kWordsH = 30;
    static constexpr int kSpecY = 38, kSpecH = 150;
    static constexpr int kTimeY = kSpecY + kSpecH + 8, kTimeH = 70;
    static constexpr int kRowY = kTimeY + kTimeH + 8;
    // the spectrum picture: curve area t .. base, +12 .. -36 dB; the base line is 128, the labels under it
    static constexpr double kTop = 6, kBase = 128, kTopDb = 12, kBotDb = -36;
    // the time picture: handles a / h / d on the lines TT, TT + 12, TB - 4; the base line TB
    static constexpr double kTT = 8, kTB = 58, kTMax = 500;
    // handle ids
    static constexpr int kNodeId = 1, kEndId = 2;                                   // spectrum
    static constexpr int kAttackId = 1, kHoldId = 2, kDecayId = 3, kSweepId = 4;    // time
    // what the picture may reach (the mockup's clamps)
    static constexpr double kFreqLo = 40, kFreqHi = 14000, kQLo = 0.3, kQHi = 8, kSweepHi = 200;

    // The row of word sets: five equal cells, the silhouette of the response over its name; the one that matches the
    // parameters burns. It only reports a click; the tab sets the parameters.
    class WordRow : public juce::Component
    {
    public:
        WordRow();
        ~WordRow() override;
        void setOptions (std::vector<juce::String> names, std::vector<juce::Path> glyphs, juce::Colour colour);
        int count() const noexcept { return static_cast<int> (names_.size()); }
        void setOn (int i, bool on);
        bool isOn (int i) const;
        juce::Rectangle<int> buttonBounds (int i) const;
        int indexAt (juce::Point<int> p) const;
        void click (int i);                                   // as a click on cell i (tests)
        std::function<void (int)> onSelect;

        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;

    private:
        std::vector<juce::String> names_;
        std::vector<juce::Path> glyphs_;
        std::vector<bool> on_;
        juce::Colour colour_;
        int hover_ = -1;
    };

    explicit LayerNoise (UiContext&);
    ~LayerNoise() override;

    // The height this tab needs; the panel's slot is 380.
    static int contentHeight() noexcept { return kRowY + ModeRow::kHeight; }

    // The spectrum of the sound (WaveView::specDb) and the noise stem (WaveView::stems) for the pictures. Null = none.
    void setView (std::shared_ptr<const bd::WaveView>);

    // ---- what it shows (tests, the panel) ----
    PicCanvas& spectrum() noexcept { return spec_; }
    PicCanvas& timeline() noexcept { return time_; }
    WordRow& words() noexcept { return words_; }
    ModeRow& modes() noexcept { return modes_; }     // lp bp hp | short whole
    bool whole() const;                              // noiseLen
    bool offInMix() const;                           // the noise lane is off in MIX (the pictures are dimmed)
    juce::Point<float> nodePos() const;              // the xy node, spectrum coordinates
    juce::Point<float> endPos() const;               // the end of the sweep (on the bottom axis)
    int wordIndex() const;                           // the word set that matches the parameters now, -1 = none (custom)
    GlowSlot& glow() noexcept { return glow_; }
    // Every text this tab can show (names, blurbs, hints with the current values), for the lowercase check.
    std::vector<juce::String> texts() const;

    // ---- the maths, pure ----
    static double xOfHz (double hz) noexcept;        // log axis 20 Hz .. 20 kHz on 0 .. 382
    static double hzOfX (double x) noexcept;
    static double yOfDb (double db) noexcept;        // +12 .. -36 dB on kTop .. kBase
    static double dbOfY (double y) noexcept;
    static double qToDb (double q) noexcept;         // the height of the node: -16 dB at q 0.8, 6 dB per octave of q
    static double dbToQ (double db) noexcept;
    static double xOfMs (double ms) noexcept;        // square-root axis 0 .. 500 ms on 0 .. 382
    static double msOfX (double x) noexcept;
    // The response of the filter in dB (type 0 lp, 1 bp, 2 hp) at f, for the picture (not normalised).
    static double responseDb (int type, double f0, double q, double f) noexcept;
    // The colour of a noise by its frequency: dark (low) .. bright (high).
    static juce::Colour freqColour (double hz) noexcept;

    // A word set: the five parameters it sets.
    struct Word
    {
        const char* name;
        int type;
        double freq, freqEnd, sweep, q;
    };
    static constexpr int kWordCount = 5;
    static const Word& word (int i) noexcept;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    // The parameters a drag has in its hands: opened on the first move, the start value kept for Esc.
    enum { hF, hE, hQ, hA, hH, hD, hS, hCount };
    struct Hold
    {
        ParamBinding* b = nullptr;
        double start = 0.0;
        bool open = false;
    };

    void onParam();
    void put (ParamBinding&, double v);              // one complete gesture of one parameter
    void grab (int which);                           // remember the start value
    void drive (int which, double v);                // open on the first call, then set
    void finishDrag (bool cancel);                   // close what is open; cancel puts the start values back
    void pickWord (int i);
    void pickMode (int i);
    std::vector<PicHandle> specHandles();
    std::vector<PicHandle> timeHandles();
    void drawSpectrum (juce::Graphics&, PicCanvas&);
    void drawTime (juce::Graphics&, PicCanvas&);
    juce::String nodeText() const;
    juce::Colour colour() const;

    UiContext& ctx_;
    ParamBinding type_, freq_, freqEnd_, q_, sweep_, attack_, hold_, decay_, len_, mixOn_;
    WordRow words_;
    ModeRow modes_;
    PicCanvas spec_, time_;
    GlowSlot glow_;
    std::shared_ptr<const bd::WaveView> view_;

    Hold held_[hCount];
    double tx_ = 0, ty_ = 0;                          // the handle in hand, in picture px
    double a0_ = 0, h0_ = 0, d0_ = 0;                 // attack / hold / decay at the press
    bool together_ = false;                           // the end follows the node (the sweep was flat at the press)

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LayerNoise)
};

} // namespace bd::plugin::ui
