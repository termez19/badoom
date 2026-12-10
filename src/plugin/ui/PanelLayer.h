// The LAYERS panel (PLAN v3.1 section 1, C10, C14; mockup v10 part6.html, shots shot-layers-tick / -sample / -noise): three tabs,
// tick | sample | noise, each a picture you grab instead of sliders. 382 px of content, always one tab shown, the panel does not
// change its size when the tab changes.
//
//   tabs:   a glyph, the name and a pip (on in MIX: a tap on the pip = the lane on / off, a tap on the rest = the tab)
//   tick:   LayerTick (here): word sets, the spectrum with the tone / pitch nodes and the low cut and high cut like FILTER, the
//           click in time (offset, decay)
//   sample: LayerSample (W6-B), noise: LayerNoise (W6-A): the components are built in, the panel only places them
// Every value is one host parameter through ParamBinding; one gesture = one history step. The levels of the lanes live in MIX,
// the tap on a lane there calls selectTab(lane). The old sliders of the panel are gone (their parameters stay). All text is
// lower case. Message thread only; idle = no frames.
#pragma once

#include <array>
#include <functional>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/wave_view.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/LayerNoise.h"
#include "plugin/ui/LayerSample.h"
#include "plugin/ui/ModeRow.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

// The tick tab: 382 wide. Top to bottom:
//   - a row of word sets (thin knock snap beep custom): one click sets noise, blip, decay, tone and pitch in one step;
//   - the spectrum: the hump of the hiss with ONE xy node (tone = sideways, hiss = up / down), the spike of the blip with its
//     node (pitch = sideways, blip = up / down), and the two cuts of FILTER: a node for the low cut (hitHp, far left = off) and
//     one for the high cut (hitLp, far right = off);
//   - the click in time, 0 .. 60 ms: a handle for the start (offset, hitOffset 0 .. 20 ms) and one for the end (decay);
//   - one line of hint.
// Parameters: clickNoise, clickBlip, clickDecay, clickTone, clickPitch, hitOffset, hitHp, hitLp; mixHitOn only dims the pictures.
class LayerTick : public juce::Component
{
public:
    static constexpr int kWidth = 382;
    static constexpr int kWordsY = 0, kWordsH = 30;
    static constexpr int kSpecY = 38, kSpecH = 150;
    static constexpr int kTimeY = kSpecY + kSpecH + 8, kTimeH = 70;
    static constexpr int kLineY = kTimeY + kTimeH + 8, kLineH = 14;
    // the spectrum picture: curve area t .. base, +12 .. -36 dB (the scale of the noise tab and of FILTER)
    static constexpr double kBase = 128.0;
    // the time picture: handles on the lines TT / TB - 3; the base line TB; the axis 0 .. 60 ms, linear
    static constexpr double kTT = 8.0, kTB = 58.0, kAxisMs = 60.0;
    static constexpr double kMaxOffsetMs = 20.0, kDecayLo = 0.5, kDecayHi = 60.0;
    // what the picture may reach (the mockup's clamps; the pitch stops at the range of its parameter)
    static constexpr double kToneLo = 300.0, kToneHi = 16000.0, kPitchLo = 200.0, kPitchHi = 5000.0;
    // handle ids (one set per canvas)
    static constexpr int kToneId = 1, kPitchId = 2, kLowCutId = 3, kHighCutId = 4;   // spectrum
    static constexpr int kOffsetId = 1, kDecayId = 2;                                // time

    // A word set: the five parameters it sets.
    struct Word
    {
        const char* name;
        double noise, blip, decay, tone, pitch;
    };
    static constexpr int kWordCount = 4;
    static const Word& word (int i) noexcept;

    explicit LayerTick (UiContext&);
    ~LayerTick() override;

    // The height this tab needs; the slot of the panel holds 380 with the tabs.
    static int contentHeight() noexcept { return kLineY + kLineH; }

    // The spectrum of the sound (WaveView::specDb) and the stems (tick, body) for the pictures. Null = none.
    void setView (std::shared_ptr<const bd::WaveView>);
    // Takes every value from the parameters (the panel calls it when something changed outside).
    void refresh();

    // ---- what it shows (tests, the panel) ----
    PicCanvas& spectrum() noexcept { return spec_; }
    PicCanvas& timeline() noexcept { return time_; }
    LayerNoise::WordRow& words() noexcept { return words_; }
    GlowSlot& glow() noexcept { return glow_; }
    bool offInMix() const;                    // the tick lane is off in MIX (the pictures are dimmed)
    double hiss() const;                      // clickNoise
    double blip() const;                      // clickBlip
    double decayMs() const;                   // clickDecay
    double toneHz() const;                    // clickTone
    double pitchHz() const;                   // clickPitch
    double offsetMs() const;                  // hitOffset
    double lowCutHz() const;                  // hitHp (20 = off)
    double highCutHz() const;                 // hitLp (20000 = off)
    bool lowCutOn() const;
    bool highCutOn() const;
    int wordIndex() const;                    // the word set the parameters match now, kWordCount (custom) when none
    juce::Point<float> tonePos() const;       // the xy node of the hump, spectrum coordinates
    juce::Point<float> pitchPos() const;      // the node on the top of the spike
    juce::String hintText() const;            // the line at the bottom
    // Every fixed text this tab can show (names, hints, notes), for the lowercase check.
    static std::vector<juce::String> fixedTexts();

    // ---- the maths, pure ----
    static double dbOf (double v) noexcept;                 // the height of a level 0..1: -36 + 36 sqrt(v), 0 = -48 dB (off)
    static double vOf (double db) noexcept;                 // and back; -36 dB and lower = 0
    static double xOfMs (double ms) noexcept;               // linear 0 .. 60 ms on 0 .. 382
    static double msOfX (double x) noexcept;
    static double responseDb (double tone, double f) noexcept;   // the band-pass of the hump (Q 0.9), peak 0 dB
    // The five parameters of a word set match these values (the tolerances of their steps).
    static bool matches (const Word&, double noise, double blip, double decay, double tone, double pitch) noexcept;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    enum { hNoise, hBlip, hTone, hPitch, hOffset, hDecay, hHp, hLp, hCount };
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
    std::vector<PicHandle> specHandles();
    std::vector<PicHandle> timeHandles();
    PicHandle cutHandle (int id);
    void drawSpectrum (juce::Graphics&, PicCanvas&);
    void drawTime (juce::Graphics&, PicCanvas&);
    juce::Colour colour() const;

    UiContext& ctx_;
    ParamBinding noise_, blip_, decay_, tone_, pitch_, offset_, hp_, lp_, mixOn_;
    LayerNoise::WordRow words_;
    PicCanvas spec_, time_;
    GlowSlot glow_;
    std::shared_ptr<const bd::WaveView> view_;

    Hold held_[hCount];
    double tx_ = 0.0, ty_ = 0.0;                     // the handle in hand, in picture px

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LayerTick)
};

// The three tabs on top of the panel: a glyph, the name and a pip each. Reports a tap; the panel sets what is current / on.
class LayerTabs : public juce::Component
{
public:
    static constexpr int kCount = 3, kHeight = 30, kPipR = 4;

    LayerTabs();
    ~LayerTabs() override;

    int current() const noexcept { return cur_; }
    void setCurrent (int tab);
    bool isOn (int tab) const;
    void setOn (int tab, bool on);
    static const char* name (int tab) noexcept;      // lower case: tick sample noise
    juce::Rectangle<int> tabBounds (int tab) const;
    juce::Rectangle<int> pipBounds (int tab) const;   // the zone of the pip (a tap there = on / off in MIX)
    int indexAt (juce::Point<int>) const;             // -1 = none
    bool onPip (juce::Point<int>) const;
    void click (int tab);                             // as a tap on the tab (tests)
    void clickPip (int tab);                          // as a tap on the pip (tests)

    std::function<void (int)> onSelect;
    std::function<void (int)> onPipTap;   // the tap on the pip of a tab

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    int cur_ = 0, hover_ = -1;
    std::array<bool, kCount> on_ { { false, false, false } };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LayerTabs)
};

class PanelLayer : public Panel
{
public:
    static constexpr int kContentW = 382;
    static constexpr int kTabGap = 8;
    // The tabs, in the order of the lanes in MIX minus the body: tick (lane 1), sample (lane 2), noise (lane 3).
    enum Tab { tick = 0, sample = 1, noise = 2 };

    explicit PanelLayer (UiContext&);
    ~PanelLayer() override;

    // The content of the panel: the tabs and the highest tab (the panel never changes its size).
    static int contentHeight() noexcept;

    juce::String readout() const override;

    // Takes every value, the name of the sample and the pictures from the parameters and the processor. The editor calls it when
    // the sample or a parameter changed outside the panel (preset, state, host, undo).
    void refresh();

    // The tab shown. selectTab takes a lane of MIX (1 tick, 2 sample, 3 noise; the tap on a lane there) and returns false for
    // the others (body, sub: no tab, nothing changes). showTab takes a Tab.
    Tab tab() const noexcept { return tab_; }
    void showTab (Tab);
    bool selectTab (int lane);

    // The sound shown by the pictures (the spectrum, the stems); null = none. The editor sets it with the other views.
    void setView (std::shared_ptr<const bd::WaveView>);

    // A file for the sample (the editor's drop calls it; isWav is checked by the caller): the sample tab is shown, the load
    // button opens a chooser (*.wav) that ends here.
    void loadFile (const juce::File&);
    void chooseFile();
    // The drop is hovering over the panel: a framed hint over the tab.
    void setDropOver (bool);
    bool dropOver() const noexcept { return dropOver_; }
    SampleLoader& loader() noexcept { return sample_.loader(); }

    // The parts (tests and the editor).
    LayerTabs& tabs() noexcept { return tabs_; }
    LayerTick& tickTab() noexcept { return tick_; }
    LayerSample& sampleTab() noexcept { return sample_; }
    LayerNoise& noiseTab() noexcept { return noise_; }

    // The lane of MIX a tab belongs to, and back (-1 for body and sub).
    static constexpr int laneOf (Tab t) noexcept { return static_cast<int> (t) + 1; }
    static constexpr int tabOfLane (int lane) noexcept { return lane >= 1 && lane <= 3 ? lane - 1 : -1; }

protected:
    void paintContent (juce::Graphics&, juce::Rectangle<int>) override;
    void layoutContent (juce::Rectangle<int>) override;
    void paintOverChildren (juce::Graphics&) override;

private:
    void applyTab();
    void togglePip (int tab);
    Processor& proc() const noexcept { return ctx_.proc; }

    UiContext& ctx_;
    LayerTabs tabs_;
    LayerTick tick_;
    LayerSample sample_;
    LayerNoise noise_;
    Tab tab_ = tick;
    bool dropOver_ = false;
    // After the tabs (their callbacks reach them): the pips, and what the readout of the head shows.
    ParamBinding hitOn_, sampleOn_, noiseOn_;
    std::vector<std::unique_ptr<ParamBinding>> watch_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelLayer)
};

} // namespace bd::plugin::ui
