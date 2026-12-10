#include "plugin/ui/PanelFilter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/master/master_dsp.h"
#include "core/ui_math.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

namespace bd::plugin::ui
{

namespace
{
    constexpr const char* kGap = "   ";   // GAPTXT (S:714)
    constexpr const char* kBlurb = "grab the node: left or right = cutoff, up or down = resonance";   // FBL (S:1598)

    // JS Math.round

    // JS toFixed (2): a tie of an exactly representable value (x.125, x.375 ...) rounds away from zero.
    juce::String toFixed2 (double x)
    {
        const double ax = std::fabs (x);
        const double q = ax * 8.0;   // exact
        const bool tie = q == std::floor (q) && std::fmod (q, 2.0) == 1.0;
        char buf[64];
        std::snprintf (buf, sizeof buf, "%.2f", tie ? ax + 0.005 : ax);
        return juce::String (x < 0 ? "-" : "") + juce::String (buf);
    }

    struct HzParts
    {
        juce::String number, unit;
    };

    // fmtHz split in the number and the unit (S:712)
    HzParts hzParts (double f)
    {
        if (f >= 1000.0)
            return { toFixed2 (f / 1000.0), "kHz" };
        if (f >= 100.0)
            return { juce::String (static_cast<int> (jsRound (f))), "Hz" };
        return { juce::String (bd::uimath::toFixed (f, 1)), "Hz" };
    }

    std::uint64_t mixKey (std::initializer_list<double> values)
    {
        std::uint64_t h = 1469598103934665603ull;
        for (double v : values)
        {
            std::uint64_t b = 0;
            std::memcpy (&b, &v, sizeof b);
            h = (h ^ b) * 1099511628211ull;
            h ^= h >> 29;
        }
        return h;
    }

    const std::vector<double>& pointsHz()   // FGQ (S:1550)
    {
        static const std::vector<double> q = [] {
            std::vector<double> v (PanelFilter::kPoints);
            for (int i = 0; i < PanelFilter::kPoints; ++i)
                v[static_cast<size_t> (i)] = 20.0 * std::pow (1000.0, i / 160.0);
            return v;
        }();
        return q;
    }

    // The page's glow of this curve (S:1645): halo .25, glow .6, core mixWhite .35; no halo under a hand.
    constexpr GlowRecipe kRest { { { { 18.0f, 4.0f, 0.25f, 0.0f }, { 8.0f, 2.2f, 0.6f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.35f } } }, 3 };
    constexpr GlowRecipe kLive { { { { 8.0f, 2.2f, 0.6f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.35f }, { 0.0f, 0.0f, 0.0f, 0.0f } } }, 2 };

    void label (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j)
    {
        constexpr float w = 80.0f;
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (s, juce::Rectangle<float> (left, yMid - 6.0f, w, 12.0f), j == juce::Justification::right ? juce::Justification::centredRight : j == juce::Justification::centred ? juce::Justification::centred : juce::Justification::centredLeft,
                    false);
    }

    void vline (juce::Graphics& g, int x, float y0, float y1) { g.fillRect (static_cast<float> (x), y0, 1.0f, y1 - y0); }
    void hline (juce::Graphics& g, float x0, float x1, int y) { g.fillRect (x0, static_cast<float> (y), x1 - x0, 1.0f); }
}

// ---- GlowSlot -------------------------------------------------------------------------------------------------------

void GlowSlot::draw (juce::Graphics& g, const juce::Path& path, juce::Colour c, const GlowRecipe& r, std::uint64_t key, int recipeId)
{
    if (path.isEmpty())
        return;
    const float scale = static_cast<float> (g.getInternalContext().getPhysicalPixelScaleFactor());
    const int milli = juce::roundToInt (scale * 1000.0f);
    if (! valid_ || key != key_ || c.getARGB() != argb_ || milli != scaleMilli_ || recipeId != recipeId_)
    {
        img_ = GlowCache::bake (path, c, r, scale);
        key_ = key;
        argb_ = c.getARGB();
        scaleMilli_ = milli;
        recipeId_ = recipeId;
        valid_ = img_.image.isValid();
        token_.set (img_.bytes());
        ++bakes_;
    }
    if (! valid_)
        return;
    g.drawImageTransformed (img_.image,
                            juce::AffineTransform::scale (1.0f / scale).translated (static_cast<float> (img_.origin.x) / scale,
                                                                                   static_cast<float> (img_.origin.y) / scale),
                            false);
}

// ---- the page's maths -----------------------------------------------------------------------------------------------

double PanelFilter::xOfHz (double hz) { return std::log (hz / 20.0) / std::log (1000.0) * kPicW; }   // S:1549 fgX
double PanelFilter::hzOfX (double x) { return 20.0 * std::pow (1000.0, clampD (x / kPicW, 0.0, 1.0)); }   // fgHz
double PanelFilter::yOfDb (double db) { return kT + (kTopDb - db) / (kTopDb - kBotDb) * (kB - kT); }   // fgY
double PanelFilter::dbOfY (double y) { return kTopDb - (y - kT) / (kB - kT) * (kTopDb - kBotDb); }   // fgDb

double PanelFilter::peakDb (int slope, double res)   // S:1553
{
    master::MasterSettings::Filter f;
    f.amount = -0.5;
    f.slope = slope;
    f.res = res;
    f.keepSub = false;
    return bd::uimath::filterResponseDb (f, { master::cutoff (-0.5).hz })[0];
}

double PanelFilter::resFor (int slope, double y)   // S:1555-1569
{
    const double want = dbOfY (y);
    double lo = 0.0, hi = 0.9;
    if (want <= peakDb (slope, 0.0))
        return 0.0;
    if (want >= peakDb (slope, 0.9))
        return 0.9;
    for (int i = 0; i < 12; ++i)
    {
        const double m = (lo + hi) / 2;
        if (peakDb (slope, m) < want)
            lo = m;
        else
            hi = m;
    }
    return jsRound ((lo + hi) * 50.0) / 100.0;
}

PanelFilter::Set PanelFilter::setXY (bool lowPass, int slope, double currentRes, double x, double y, bool keepRes)   // S:1570-1574
{
    const double hz = lowPass ? clampD (hzOfX (x), 80.0, 20000.0) : clampD (hzOfX (x), 20.0, 2000.0);
    double a = bd::uimath::fAmtOf (lowPass, hz);
    if (std::fabs (a) < 0.03)
        a = 0.0;
    a = jsRound (clampD (a, -1.0, 1.0) * 1000.0) / 1000.0;   // mSet (S:1509)
    if (a == 0.0)
        a = 0.0;   // never -0
    return { a, keepRes ? currentRes : resFor (slope, y) };
}

juce::String PanelFilter::fmtHz (double hz)
{
    const auto p = hzParts (hz);
    return p.number + " " + p.unit;
}

juce::String PanelFilter::readoutFor (double amount, bool lowPass, double hz, double res, int slope)   // S:1643
{
    const juce::String t = lowPass ? "lp" : "hp";
    if (amount == 0.0)
        return t + kGap + emph ("off");
    const auto p = hzParts (hz);
    return emph (t) + kGap + emph (p.number) + " " + p.unit + kGap + "res " + emph (juce::String (static_cast<int> (jsRound (res * 100.0)))) + kGap
           + emph (juce::String (slope)) + " dB";
}

juce::Path PanelFilter::glyphPath (double amount, int slope, double res, bool keepSub)   // S:1512-1516
{
    constexpr float w = 28.0f, h = 15.0f;
    std::vector<double> fq (41);
    for (int i = 0; i < 41; ++i)
        fq[static_cast<size_t> (i)] = 20.0 * std::pow (1000.0, i / 40.0);
    master::MasterSettings::Filter f;
    f.amount = amount;
    f.slope = slope;
    f.res = res;
    f.keepSub = keepSub;
    const auto db = bd::uimath::filterResponseDb (f, fq);
    const double y0 = h * 0.28, k = h * 0.58 / 24;
    juce::Path p;
    for (int i = 0; i < 41; ++i)
    {
        const float x = static_cast<float> (1 + i / 40.0 * (w - 2));
        const float y = static_cast<float> (clampD (y0 - db[static_cast<size_t> (i)] * k, 1.0, h - 1.5));
        if (i == 0)
            p.startNewSubPath (x, y);
        else
            p.lineTo (x, y);
    }
    return p;
}

// ---- the panel ------------------------------------------------------------------------------------------------------

PanelFilter::PanelFilter (UiContext& ctx)
    : Panel ("filter", kContentW, 8 + kPicH + 8 + ModeRow::kHeight),
      ctx_ (ctx),
      amount_ (ctx.proc, "filterAmount", [this] { onParam(); }),
      slope_ (ctx.proc, "filterSlope", [this] { onParam(); }),
      res_ (ctx.proc, "filterRes", [this] { onParam(); }),
      keepSub_ (ctx.proc, "filterKeepSub", [this] { onParam(); }),
      pic_ (ctx, kPicW, kPicH),
      row_ (colourOf (Setting::filter))
{
    addAndMakeVisible (pic_);
    addAndMakeVisible (row_);
    pic_.setTitle ("filter picture: the response curve. Drag the node: left or right = cutoff, up or down = resonance");
    pic_.setMouseCursor (juce::MouseCursor::DraggingHandCursor);

    pic_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { drawPicture (g, c); };
    pic_.handles = [this] { return handles(); };

    row_.setOptions ({ { "low", glyphPath (-0.5, 12, 0.55, false), "low-pass: takes the highs away, above the node", false, false },
                       { "high", glyphPath (0.52, 12, 0.55, false), "high-pass: takes the lows away, below the node", false, false },
                       { "12", glyphPath (-0.5, 12, 0.0, false), "gentle slope, 12 dB per octave", false, true },
                       { "24", glyphPath (-0.5, 24, 0.0, false), "steep slope, 24 dB per octave", false, false },
                       { "keep sub", glyphPath (0.66, 24, 0.0, true), "the high-pass leaves the lows under about 90 Hz alone", false, true } },
                     kBlurb);
    row_.onSelect = [this] (int i) { pick (i); };

    const auto v = values();
    if (v.amount != 0.0)
    {
        lowRemembered_ = v.amount < 0.0;
        lastAmount_ = v.amount;
    }
    onParam();
    relayout();
}

PanelFilter::~PanelFilter() = default;

PanelFilter::Values PanelFilter::values() const
{
    return { amount_.plain(), slope_.plain() > 0.5 ? 24 : 12, res_.plain(), keepSub_.plain() > 0.5 };
}

bool PanelFilter::lowPass() const   // fTypeNow
{
    const double a = amount_.plain();
    return a < 0.0 ? true : a > 0.0 ? false : lowRemembered_;
}

double PanelFilter::cutoffHz() const   // fHzNow
{
    const auto c = master::cutoff (amount_.plain());
    return c.type == master::kCutOff ? (lowRemembered_ ? 20000.0 : 20.0) : c.hz;
}

juce::Point<float> PanelFilter::nodePos() const   // fNode
{
    const auto v = values();
    const double hz = cutoffHz();
    master::MasterSettings::Filter f;
    f.amount = v.amount;
    f.slope = v.slope;
    f.res = v.res;
    f.keepSub = v.keepSub;
    const double x = clampD (xOfHz (hz), 5.0, kPicW - 5.0);
    const double y = v.amount == 0.0 ? yOfDb (0.0) : clampD (yOfDb (bd::uimath::filterResponseDb (f, { hz })[0]), kT, kB);
    return { static_cast<float> (x), static_cast<float> (y) };
}

juce::String PanelFilter::readout() const
{
    const auto v = values();
    return readoutFor (v.amount, lowPass(), cutoffHz(), v.res, v.slope);
}

void PanelFilter::setView (std::shared_ptr<const bd::WaveView> view)
{
    view_ = std::move (view);
    pic_.repaint();
}

void PanelFilter::layoutContent (juce::Rectangle<int> a)
{
    pic_.setBounds (a.getX(), a.getY() + 8, kPicW, kPicH);
    row_.setBounds (a.getX(), a.getY() + 8 + kPicH + 8, a.getWidth(), ModeRow::kHeight);
}

void PanelFilter::onParam()
{
    const auto v = values();
    if (v.amount != 0.0)
    {
        lowRemembered_ = v.amount < 0.0;
        lastAmount_ = v.amount;
    }
    const bool lp = lowPass();
    row_.setOn (0, lp);
    row_.setOn (1, ! lp);
    row_.setOn (2, v.slope == 12);
    row_.setOn (3, v.slope == 24);
    row_.setOn (4, v.keepSub);
    row_.setDim (4, lp);
    refreshReadout();
    pic_.repaint();
}

const std::vector<double>& PanelFilter::responseDb (const Values& v)
{
    if (v.amount != dbFor_.amount || v.slope != dbFor_.slope || v.res != dbFor_.res || v.keepSub != dbFor_.keepSub)
    {
        master::MasterSettings::Filter f;
        f.amount = v.amount;
        f.slope = v.slope;
        f.res = v.res;
        f.keepSub = v.keepSub;
        db_ = bd::uimath::filterResponseDb (f, pointsHz());
        dbFor_ = v;
    }
    return db_;
}

// ---- gestures -------------------------------------------------------------------------------------------------------

void PanelFilter::putAmount (double a)
{
    amount_.begin();
    amount_.set (a);
    amount_.end();
}

void PanelFilter::setLowPass (bool lp)   // S:1575-1579
{
    if (lp == lowPass())
        return;
    const auto v = values();
    const double hz = cutoffHz();
    lowRemembered_ = lp;
    if (v.amount == 0.0)
    {
        onParam();   // only the memory changes; the filter stays off
        return;
    }
    double a = bd::uimath::fAmtOf (lp, lp ? clampD (hz, 80.0, 20000.0) : clampD (hz, 20.0, 2000.0));
    if (std::fabs (a) < 0.03)
        a = lp ? -0.03 : 0.03;
    putAmount (jsRound (a * 1000.0) / 1000.0);
}

void PanelFilter::toggleOff()   // S:1510
{
    const double a = amount_.plain();
    if (a != 0.0)
    {
        lastAmount_ = a;
        putAmount (0.0);
    }
    else
        putAmount (lastAmount_);
}

void PanelFilter::pick (int i)
{
    const auto v = values();
    ctx_.begin();
    switch (i)
    {
        case 0: setLowPass (true); break;
        case 1: setLowPass (false); break;
        case 2:
        case 3:
        {
            const int want = i == 2 ? 12 : 24;
            if (want != v.slope)
            {
                slope_.begin();
                slope_.set (want == 24 ? 1.0 : 0.0);
                slope_.end();
            }
            break;
        }
        case 4:
            if (! lowPass())   // dim on a low-pass: a click does nothing (S:1604)
            {
                keepSub_.begin();
                keepSub_.set (v.keepSub ? 0.0 : 1.0);
                keepSub_.end();
            }
            break;
        default: break;
    }
    ctx_.end();
    onParam();   // the memory of the type changes without a parameter change
}

void PanelFilter::arrow (int lr, int ud, bool shift)   // S:1652-1654
{
    const auto v = values();
    if (ud != 0)
    {
        const double r = clampD (jsRound ((v.res + ud * (shift ? 0.01 : 0.05)) * 100.0) / 100.0, 0.0, 0.9);
        res_.begin();
        res_.set (r);
        res_.end();
    }
    else if (lr != 0)
    {
        const auto s = setXY (lowPass(), v.slope, v.res, xOfHz (cutoffHz()) + lr * (shift ? 1.6 : 8.0), yOfDb (peakDb (v.slope, v.res)), true);
        putAmount (s.amount);
    }
}

std::vector<PicHandle> PanelFilter::handles()
{
    const auto v = values();
    const bool off = v.amount == 0.0;
    const auto n = nodePos();

    PicHandle h;
    h.id = kNodeId;
    h.kind = PicHandle::Kind::node;
    h.main = true;
    h.x = n.x;
    h.y = n.y;
    h.off = off;
    h.colour = colourOf (Setting::filter);
    h.start = [this] {   // S:1647
        const auto cur = values();
        tx_ = nodePos().x;
        ty_ = yOfDb (peakDb (cur.slope, cur.res));
        startAmount_ = cur.amount;
        startRes_ = cur.res;
    };
    h.drag = [this] (const DragInfo& d) {
        if (d.first)
        {
            amount_.begin();
            res_.begin();
        }
        const auto cur = values();
        tx_ = clampD (tx_ + d.dx, 0.0, kPicW);
        ty_ = clampD (ty_ + d.dy, kT, kB);
        const auto s = setXY (lowPass(), cur.slope, cur.res, tx_, ty_, false);
        amount_.set (s.amount);
        res_.set (s.res);
    };
    h.end = [this] (bool cancel) {
        if (cancel)
        {
            amount_.set (startAmount_);
            res_.set (startRes_);
        }
        amount_.end();
        res_.end();
    };
    h.dbl = [this] { toggleOff(); };
    h.key = [this] (int lr, int ud, bool shift) { arrow (lr, ud, shift); };
    h.hint = [this] {   // S:1651
        const auto cur = values();
        if (cur.amount == 0.0)
            return juce::String ("off");
        return fmtHz (cutoffHz()) + kGap + "res " + juce::String (static_cast<int> (jsRound (cur.res * 100.0)));
    };
    return { h };
}

// ---- the picture (S:1614-1649) ---------------------------------------------------------------------------------------

void PanelFilter::drawPicture (juce::Graphics& g, PicCanvas& canvas)
{
    const auto v = values();
    const auto colour = colourOf (Setting::filter);
    const bool off = v.amount == 0.0;
    const bool live = canvas.live();
    const float w = static_cast<float> (kPicW), top = static_cast<float> (kT), bot = static_cast<float> (kB);

    // decade grid: the 1 of each decade lighter (S:1614)
    for (double dec = 10.0; dec <= 10000.0; dec *= 10.0)
        for (int m = 1; m <= 9; ++m)
        {
            const double f = dec * m;
            if (f < 20.0 || f > 20000.0)
                continue;
            g.setColour (m == 1 ? grey::line2 : grey::line4);
            vline (g, static_cast<int> (jsRound (xOfHz (f))), top, bot);
        }

    g.setFont (mono (9.0f));
    g.setColour (grey::t3);
    constexpr double kLabelHz[] = { 100.0, 1000.0, 10000.0 };
    constexpr const char* kLabelTxt[] = { "100", "1k", "10k" };
    for (int i = 0; i < 3; ++i)
        label (g, kLabelTxt[i], static_cast<float> (jsRound (xOfHz (kLabelHz[i]))), bot + 12.0f, juce::Justification::centred);
    label (g, "20", 0.0f, bot + 12.0f, juce::Justification::left);
    label (g, "20k", w, bot + 12.0f, juce::Justification::right);

    for (int db : { 12, 0, -12, -24, -36 })
    {
        const int y = static_cast<int> (jsRound (yOfDb (db)));
        g.setColour (db == 0 ? grey::dim : grey::line3);
        hline (g, 0.0f, w, y);
        g.setColour (juce::Colour (0xff444444));
        label (g, juce::String (db > 0 ? "+" : "") + juce::String (db), w - 3.0f, static_cast<float> (y) + 0.5f - 7.0f, juce::Justification::right);
    }
    g.setColour (grey::line2);
    hline (g, 0.0f, w, static_cast<int> (jsRound (bot)));

    // the clipped part: spectrum areas and the curve
    const juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (0, 0, kPicW, static_cast<int> (bot));

    const auto& db = responseDb (v);
    auto X = [w] (int i) { return static_cast<float> (i) / 160.0f * w; };

    if (view_ != nullptr)
    {
        // WaveView.specDb has the page's -6 dB shift in already (its loudest place is -6).
        auto area = [&] (auto fn, juce::Colour col, float alpha) {
            juce::Path p;
            p.startNewSubPath (0.0f, bot);
            for (int i = 0; i <= 160; ++i)
                p.lineTo (X (i), std::min (bot, static_cast<float> (yOfDb (fn (i)))));
            p.lineTo (w, bot);
            p.closeSubPath();
            g.setColour (col.withAlpha (alpha));
            g.fillPath (p);
        };
        const auto& sp = view_->specDb;
        area ([&] (int i) { return static_cast<double> (sp[static_cast<size_t> (i)]); }, juce::Colours::white, 0.09f);
        if (! off)
            area ([&] (int i) { return static_cast<double> (sp[static_cast<size_t> (i)]) + db[static_cast<size_t> (i)]; }, colour, 0.3f);
    }

    juce::Path curve;
    for (int i = 0; i <= 160; ++i)
    {
        const float y = std::min (bot + 6.0f, static_cast<float> (yOfDb (db[static_cast<size_t> (i)])));
        if (i == 0)
            curve.startNewSubPath (X (i), y);
        else
            curve.lineTo (X (i), y);
    }

    if (off)
    {
        g.setColour (juce::Colour (0xff5a5a5a));
        g.strokePath (curve, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    else
    {
        const auto n = nodePos();
        g.setColour (colour.withAlpha (0.3f));
        vline (g, static_cast<int> (jsRound (n.x)), n.y, bot);
        glow_.draw (g, curve, colour, live ? kLive : kRest, mixKey ({ v.amount, static_cast<double> (v.slope), v.res, v.keepSub ? 1.0 : 0.0 }),
                    live ? 1 : 0);
    }
}

} // namespace bd::plugin::ui
