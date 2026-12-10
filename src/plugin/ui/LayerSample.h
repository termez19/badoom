// The "sample" tab of the LAYERS panel (PLAN 1, C10, C14; mockup part6.html SAMPLE, mockup/shot-layers-sample.png).
// A component of its own, 382 px wide, like LayerNoise; the panel (W8-B) puts it under the tabs.
//
//   header: load (a .wav chooser), the file name and its length
//   row:    fixed | follows key (hitFollow)
//   wave:   the sample on an 80 ms axis; the handle (or a drag anywhere) moves its start, 0..20 ms (sampleOffset)
//   spectrum: the spectrum of the sample with the two cuts like FILTER: a node for the low cut (sampleHp, far left = off)
//           and one for the high cut (sampleLp, far right = off)
//   line:   the message of the loader, else the hint
// Every value is one host parameter through ParamBinding: a drag, a click and an arrow are one history step. Loading a
// file puts the "sample" track of MIX on (mixSampleOn) in the same step as the load. All texts are lower case.
// Message thread only. Nothing animates: idle = no frames.
#pragma once

#include <array>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/sample.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/ModeRow.h"
#include "plugin/ui/PanelFilter.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/SampleLoader.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class LayerSample : public juce::Component
{
public:
    static constexpr int kWidth = 382;
    static constexpr int kHeaderH = 26, kWaveH = 96, kSpecH = 100, kLineH = 14;
    static constexpr double kAxisMs = 80.0, kMaxOffsetMs = 20.0;   // the wave axis; the offset parameter 0 .. 20 ms
    static constexpr int kPoints = 161;                            // spectrum points, 20 Hz .. 20 kHz on a log axis

    // Handle ids (one per canvas).
    static constexpr int kOffsetId = 1;                            // wave canvas
    static constexpr int kLowCutId = 1, kHighCutId = 2;            // spectrum canvas

    explicit LayerSample (UiContext&);
    ~LayerSample() override;

    // The height of the content under the tabs (kWidth x contentHeight).
    static int contentHeight() noexcept;

    // Takes every value, the name and the pictures from the parameters and the processor. The panel calls it when the
    // sample or a parameter changed outside (preset, state, host, undo).
    void refresh();

    // A file for the sample (the drop of the editor calls it; isWav is checked by the caller). The load button opens a
    // chooser (*.wav) that ends here.
    void loadFile (const juce::File&);
    void chooseFile();
    SampleLoader& loader() noexcept { return loader_; }

    // What the tab shows (tests and the panel).
    juce::String sampleLabel() const;          // the file name, "no sample" without one
    juce::String lengthText() const;           // "0.50 s", empty without a sample
    juce::String statusLine() const;           // the message of the loader, else the hint
    bool hasSample() const;
    bool trackOn() const;                      // mixSampleOn: off = the pictures are dimmed and say so

    bool followsKey() const;
    void setFollow (bool);                     // one gesture
    double offsetMs() const;
    void setOffsetMs (double);                 // one gesture
    double lowCutHz() const;                   // sampleHp (20 = off)
    double highCutHz() const;                  // sampleLp (20000 = off)
    bool lowCutOn() const;
    bool highCutOn() const;

    // The parts.
    juce::Component& loadButton() noexcept;
    ModeRow& followRow() noexcept { return followRow_; }
    PicCanvas& wavePic() noexcept { return wave_; }
    PicCanvas& specPic() noexcept { return spec_; }
    GlowSlot& glow() noexcept { return glow_; }

    // Every fixed text the tab can draw (names, blurbs, hints, notes); a test checks they are lower case.
    static std::vector<juce::String> fixedTexts();

    // ---- pure maths (no pixels; tests) ---------------------------------------------------------------------------------
    static double xOfMs (double ms);                       // wave axis: 0 .. 80 ms over the picture width
    static double msOfX (double x);                        // not clamped
    static double xOfHz (double hz);                       // spectrum axis: 20 Hz .. 20 kHz, log
    static double hzOfX (double x);                        // x clamped to the picture
    static double yOfDb (double db);                       // spectrum axis: +15 .. -39 dB
    // Where a drag of the low cut at picture x puts sampleHp (left of 12 px = off = 20) / the high cut sampleLp (right of
    // w - 12 px = off = 20000).
    static double lowCutOfX (double x);
    static double highCutOfX (double x);
    // The gain in dB of the two 12 dB/oct cuts (Q 0.707) at f; hp <= 20 / lp >= 20000 mean off.
    static double cutDb (double hp, double lp, double f);
    // The spectrum of the sample as kPoints values in dB (log axis 20 Hz .. 20 kHz), the loudest at -3 dB, floor -90 dB.
    static std::array<float, kPoints> spectrumDb (const std::vector<float>& pcm);

protected:
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    class LoadButton;
    struct Cache;

    void onParam();
    void paintWave (juce::Graphics&, PicCanvas&);
    void paintSpectrum (juce::Graphics&, PicCanvas&);
    std::vector<PicHandle> waveHandles();
    std::vector<PicHandle> specHandles();
    PicHandle cutHandle (int id);
    void putOne (ParamBinding&, double value);   // one complete gesture of one parameter
    const Cache& cache();
    Processor& proc() const noexcept { return ctx_.proc; }

    UiContext& ctx_;
    SampleLoader loader_;
    ParamBinding followBind_, offsetBind_, lowBind_, highBind_, onBind_;
    ModeRow followRow_;
    PicCanvas wave_, spec_;
    GlowSlot glow_;
    std::unique_ptr<LoadButton> load_;
    std::unique_ptr<juce::FileChooser> chooser_;
    std::unique_ptr<Cache> cache_;

    // drag state (the values of the press, kept for Esc)
    double dragX_ = 0.0, startValue_ = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LayerSample)
};

} // namespace bd::plugin::ui
