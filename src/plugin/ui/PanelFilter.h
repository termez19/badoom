// The FILTER panel, like the page (ref-page/synth-fine.html, "S:NNN" = its line): one picture you grab (the real response
// curve over the kick's own spectrum, one node: x = cutoff, y = resonance), the row low | high, 12 | 24, keep sub, and the
// line of words under it. Built on Panel, PicCanvas and ModeRow; every value goes through ParamBinding (one host gesture per
// drag). Message thread only.
//
// The page's numbers live here as static functions (the picture's frame S:1549, the node mapping S:1555-1569), so a test
// can check "handle to parameter" and back without pixels.
#pragma once

#include <cstdint>
#include <memory>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/wave_view.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/ModeRow.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

// One baked glow image of a curve that changes (the panel's picture): re-baked only when the key, the colour, the
// recipe or the physical scale changes, claimed in cacheBytes(), freed with the owner. Used by PanelFilter and PanelWide.
class GlowSlot
{
public:
    // key = what the caller changes with the shape (the values), recipeId = which recipe is passed (rest or live).
    void draw (juce::Graphics& g, const juce::Path& path, juce::Colour c, const GlowRecipe& r, std::uint64_t key, int recipeId);
    std::size_t bytes() const noexcept { return token_.bytes(); }
    int bakes() const noexcept { return bakes_; }

private:
    GlowImage img_;
    std::uint64_t key_ = 0;
    std::uint32_t argb_ = 0;
    int scaleMilli_ = 0, recipeId_ = -1, bakes_ = 0;
    bool valid_ = false;
    CacheBytesToken token_;
};

class PanelFilter : public Panel
{
public:
    // The page's frame of the picture (S:1549): 384 x 190, curve area t = 6 .. b = 170, +15 .. -39 dB.
    static constexpr int kPicW = 384, kPicH = 190;
    static constexpr double kT = 6, kB = 170, kTopDb = 15, kBotDb = -39;
    static constexpr double kSpDb = -6;       // the page shifts the spectrum by this (S:1549); WaveView.specDb has it already
    static constexpr int kPoints = 161;
    // The panel box: 420 wide like the page (S:171); the 384 px picture hangs 2 px into the padding, as on the page.
    static constexpr int kContentW = 382;

    // Handle ids.
    static constexpr int kNodeId = 1;

    explicit PanelFilter (UiContext&);
    ~PanelFilter() override;

    // The spectrum comes from the view (WaveView::specDb). Null = no spectrum drawn.
    void setView (std::shared_ptr<const bd::WaveView>);

    juce::String readout() const override;

    // Parts, for the wiring and for tests.
    PicCanvas& pic() noexcept { return pic_; }
    ModeRow& modes() noexcept { return row_; }
    GlowSlot& glow() noexcept { return glow_; }

    // The state the panel reads now.
    bool lowPass() const;             // fTypeNow (S:1550)
    double cutoffHz() const;          // fHzNow (S:1551)
    juce::Point<float> nodePos() const;   // fNode (S:1554)
    // The type that is kept while the filter is off (S:1550 fType).

    // ---- the page's maths, pure (S:1549-1569) ------------------------------------------------------------------------
    static double xOfHz (double hz);             // fgX
    static double hzOfX (double x);              // fgHz (x clamped to the picture)
    static double yOfDb (double db);             // fgY
    static double dbOfY (double y);              // fgDb
    // How high the curve stands over its cutoff with this resonance (fPeakDb, S:1553).
    static double peakDb (int slope, double res);
    // The resonance that lifts the curve to this height over the cutoff (fResFor, S:1555-1569), rounded to 0.01.
    static double resFor (int slope, double y);
    struct Set { double amount, res; };
    // The node goes to (x, y) in the picture (fSetXY, S:1570-1574): x = cutoff (the edge = off), y = resonance. keepRes: the
    // resonance stays (the arrows left / right).
    static Set setXY (bool lowPass, int slope, double currentRes, double x, double y, bool keepRes);
    // The page's fmtHz (S:712): '1.30 kHz', '120 Hz', '45.0 Hz'.
    static juce::String fmtHz (double hz);
    // The head line for these values (S:1643), marked text (emph), the page's three spaces between the parts.
    static juce::String readoutFor (double amount, bool lowPass, double hz, double res, int slope);
    // The path of one glyph of the row (S:1512-1516 filterGlyph) in the 28 x 15 box.
    static juce::Path glyphPath (double amount, int slope, double res, bool keepSub);

protected:
    void layoutContent (juce::Rectangle<int> area) override;

private:
    struct Values { double amount; int slope; double res; bool keepSub; };
    Values values() const;
    void onParam();
    void drawPicture (juce::Graphics&, PicCanvas&);
    std::vector<PicHandle> handles();
    void pick (int index);            // a button of the row
    void setLowPass (bool lp);        // setFType (S:1575-1579)
    void toggleOff();                 // mToggle ('filter'), S:1510
    void arrow (int lr, int ud, bool shift);
    void putAmount (double a);        // one complete gesture of the amount (a click)
    const std::vector<double>& responseDb (const Values&);

    UiContext& ctx_;
    ParamBinding amount_, slope_, res_, keepSub_;
    PicCanvas pic_;
    ModeRow row_;
    GlowSlot glow_;
    std::shared_ptr<const bd::WaveView> view_;

    bool lowRemembered_ = true;       // fType
    double lastAmount_ = -0.5;        // where "back" goes (MST.filter.last)

    // the drag in hand (S:1647: tx, ty are the node's place before the press, moved by the steps of the mouse)
    double tx_ = 0, ty_ = 0, startAmount_ = 0, startRes_ = 0;

    // the response of the current values at the 161 points
    std::vector<double> db_;
    Values dbFor_ { 1e9, 0, 0, false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelFilter)
};

} // namespace bd::plugin::ui
