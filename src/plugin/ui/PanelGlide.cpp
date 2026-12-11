#include "plugin/ui/PanelGlide.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

#include "core/ui_math.h"
#include "core/voice/glide_sync.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

namespace bd::plugin::ui
{

namespace
{
    using G = PanelGlide::Geom;

    // Not ui::clampD (UiNum.h): this one passes NaN and -0.0 through unchanged, min/max turns them into lo.
    double clampKeep (double v, double lo, double hi) noexcept { return v < lo ? lo : v > hi ? hi : v; }
    int jsRoundI (double v) noexcept { return static_cast<int> (std::floor (v + 0.5)); }   // Math.round

    double ease (double u) noexcept { return u * u * (3.0 - 2.0 * u); }   // S:876

    // S:1841: the x of a glide time (log, like the drag) and of the i-th note value (steps of 15 px)
    float ggX (double ms) noexcept { return static_cast<float> (G::x0 + uimath::uOfG (ms) * G::span); }
    float ggXs (int i) noexcept { return G::x0 + 16.0f + static_cast<float> (i) * 15.0f; }

    // S:1264-1266
    const char* const kModeNames[3] = { "off", "legato", "always" };
    const char* const kModePaths[3] = { "M1 11H10M16 3H25", "M1 11H4C7 11 8 3 12 3H14C18 3 18 11 22 11H25", "M1 12C9 12 8 2 25 2" };
    const char* const kModeBlurbs[3] = { "every note starts at its own pitch", "slides only between keys held together",
                                         "every note slides from the last pitch" };
    const char* const kTriggerBlurb = "trigger plays one-shots: no glide";

    // S:293: the glyphs of ms and sync (viewBox 28 x 15)
    const char* const kMsPath = "M2 10.5H26M2 7.5V13.5M8 9V12M14 7.5V13.5M20 9V12M26 7.5V13.5";
    const char* const kSyncPath = "M5 11.5a2.6 2 0 1 0 5.2 0a2.6 2 0 1 0 -5.2 0M10.2 11.5V2M17 11.5a2.6 2 0 1 0 5.2 0a2.6 2 0 1 0 -5.2 0M22.2 11.5V2M10.2 2H22.2";

    // page note i (short to long) -> parameter index
    const std::array<int, PanelGlide::kNotes>& pageToParam()
    {
        static const auto t = []
        {
            std::array<int, PanelGlide::kNotes> a {};
            std::iota (a.begin(), a.end(), 0);
            std::sort (a.begin(), a.end(), [] (int x, int y) { return bd::glideNoteMs (x, 60.0) < bd::glideNoteMs (y, 60.0); });
            return a;
        }();
        return t;
    }
}

int PanelGlide::paramNoteOfPage (int i) noexcept { return pageToParam()[static_cast<size_t> (std::clamp (i, 0, kLastNote))]; }

int PanelGlide::pageNoteOfParam (int p) noexcept
{
    const auto& t = pageToParam();
    p = std::clamp (p, 0, kLastNote);
    for (int i = 0; i < kNotes; ++i)
        if (t[static_cast<size_t> (i)] == p)
            return i;
    return 0;
}

juce::String PanelGlide::pageNoteLabel (int i) { return bd::glideNoteLabel (paramNoteOfPage (i)); }
double PanelGlide::pageNoteMs (int i, double bpm) { return bd::glideNoteMs (paramNoteOfPage (i), bpm); }

// ---- PanelGlide -------------------------------------------------------------------------------------------------------

PanelGlide::PanelGlide (UiContext& ctx)
    : Panel ("glide", kContentW, kContentH),
      ctx_ (ctx),
      mode_ (ctx.proc, "glideMode", [this] { onParam(); }),
      ms_ (ctx.proc, "glideMs", [this] { onParam(); }),
      sync_ (ctx.proc, "glideSync", [this] { onParam(); }),
      note_ (ctx.proc, "glideNote", [this] { onParam(); }),
      style_ (ctx.proc, "playStyle", [this] { onParam(); }),
      time_ (colourOf (Setting::glide)),
      modes_ (3, 0, 28, 15, 8, colourOf (Setting::glide)),
      pic_ (ctx, kPicW, kPicH)
{
    addAndMakeVisible (pic_);
    addAndMakeVisible (time_);
    addAndMakeVisible (modes_);

    {
        std::vector<ModeRow::Option> o (2);
        o[0].name = "ms";
        o[0].glyph = juce::Drawable::parseSVGPath (kMsPath);
        o[0].blurb = "glide time in milliseconds";
        o[1].name = "sync";
        o[1].glyph = juce::Drawable::parseSVGPath (kSyncPath);
        o[1].blurb = "glide time as a note value at the tempo: 1 bar, 1/2, 1/4, 1/8, 1/16, dotted (.) and triplet (T)";
        time_.setOptions (std::move (o), {});
        time_.onSelect = [this] (int i)
        {
            ctx_.begin();
            setSync (i == 1);
            ctx_.end();
        };
    }
    {
        std::vector<ChoiceGrid::Cell> c (3);
        for (int i = 0; i < 3; ++i)
        {
            c[static_cast<size_t> (i)].name = kModeNames[i];
            c[static_cast<size_t> (i)].glyph = juce::Drawable::parseSVGPath (kModePaths[i]);
            c[static_cast<size_t> (i)].blurb = kModeBlurbs[i];
        }
        modes_.setCells (std::move (c));
        modes_.onSelect = [this] (int i)
        {
            ctx_.begin();
            setMode (i);
            gesture_.finish (false);
            ctx_.end();
        };
        modes_.onHover = [this] (int i)
        {
            hoverMode_ = i;
            repaint (blurbRect());
        };
    }

    pic_.handles = [this] { return makeHandles(); };
    pic_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { paintPicture (g, c); };

    if (mode() != mOff)
        lastOn_ = mode();
    onParam();
    relayout();
}

PanelGlide::~PanelGlide() = default;

int PanelGlide::mode() const { return std::clamp (jsRoundI (mode_.plain()), 0, 2); }
bool PanelGlide::sync() const { return sync_.plain() >= 0.5; }
bool PanelGlide::trigger() const { return style_.plain() < 0.5; }
int PanelGlide::noteIndex() const { return pageNoteOfParam (jsRoundI (note_.plain())); }
int PanelGlide::glideMs() const { return std::clamp (jsRoundI (ms_.plain()), 0, kMsMax); }

int PanelGlide::shownMs() const
{
    return sync() ? std::clamp (jsRoundI (pageNoteMs (noteIndex(), bpm_)), 0, 8000) : glideMs();   // S:1263 GSYNC_MAX
}

juce::String PanelGlide::noteLabel() const { return pageNoteLabel (noteIndex()); }

juce::String PanelGlide::bpmText() const { return "bpm " + juce::String (jsRoundI (bpm_)); }

void PanelGlide::setHostBpm (double bpm)
{
    const double b = bd::sanitizeBpm (bpm, true);
    if (b == bpm_)
        return;
    bpm_ = b;
    refreshReadout();
    repaint (bpmRect());
    pic_.repaint();
}

juce::String PanelGlide::readout() const
{
    // S:1275
    if (mode() == mOff)
        return emph ("off");
    const juce::String gap = "   ";
    return emph (kModeNames[mode()]) + gap
           + (sync() ? emph (noteLabel()) + gap + juce::String (shownMs()) + " ms" : emph (juce::String (shownMs())) + " ms");
}

juce::String PanelGlide::blurbShown() const
{
    if (trigger())   // S:1279
        return kTriggerBlurb;
    return kModeBlurbs[hoverMode_ >= 0 ? hoverMode_ : mode()];
}

juce::Rectangle<int> PanelGlide::blurbRect() const
{
    const auto a = contentBounds();
    return { a.getX(), a.getY() + 8 + kPicH + 8 + kRowH + 12 + kRowH + 8, kContentW, kBlurbH };
}

juce::Rectangle<int> PanelGlide::bpmRect() const
{
    const auto a = contentBounds();
    return { a.getX() + kContentW - 90, a.getY() + 8 + kPicH + 8, 90, kRowH };
}

void PanelGlide::layoutContent (juce::Rectangle<int> a)
{
    pic_.setBounds (a.getX(), a.getY() + 8, kPicW, kPicH);
    time_.setBounds (a.getX(), a.getY() + 8 + kPicH + 8, kContentW - 90, kRowH);
    modes_.setBounds (a.getX(), a.getY() + 8 + kPicH + 8 + kRowH + 12, kContentW, kRowH);
}

void PanelGlide::onParam()
{
    if (mode() != mOff)
        lastOn_ = mode();
    modes_.setSelected (mode());
    modes_.setDimAll (trigger());
    time_.setSelected (sync() ? 1 : 0);
    refreshReadout();
    pic_.repaint();
    repaint (blurbRect());
    repaint (bpmRect());
}

// ---- edits --------------------------------------------------------------------------------------------------------------

void PanelGlide::setMode (int m)   // S:1278
{
    m = std::clamp (m, 0, 2);
    gesture_.touch (mode_);
    mode_.set (m);
    if (m != mOff)
        lastOn_ = m;
}

void PanelGlide::setGlide (double ms)   // S:1270: clamp(round(ms), 0, GLIDE_MAX)
{
    gesture_.touch (ms_);
    ms_.set (clampKeep (std::floor (ms + 0.5), 0.0, kMsMax));
}

void PanelGlide::setNote (double pageIndex)   // S:1271
{
    const int i = std::clamp (jsRoundI (pageIndex), 0, kLastNote);
    gesture_.touch (note_);
    note_.set (paramNoteOfPage (i));
}

void PanelGlide::setSync (bool on)   // S:1272: to sync the nearest note value, back to ms the time stays (as far as ms goes)
{
    if (on == sync())
        return;
    const double nowMs = shownMs();
    gesture_.touch (sync_);
    sync_.set (on ? 1.0 : 0.0);
    if (on)
    {
        int b = 0;
        const double m = std::max (1.0, nowMs);
        for (int i = 1; i <= kLastNote; ++i)
            if (std::abs (std::log (pageNoteMs (i, bpm_) / m)) < std::abs (std::log (pageNoteMs (b, bpm_) / m)))
                b = i;
        setNote (b);
    }
    else
        setGlide (uimath::gRound (std::min (nowMs, static_cast<double> (kMsMax))));
    gesture_.finish (false);
}

void PanelGlide::glideSet (double v)   // S:1283
{
    if (v < 0)
    {
        if (mode() != mOff)
            setMode (mOff);
        return;
    }
    if (mode() == mOff)
        setMode (lastOn_);
    if (sync())
        setNote (clampKeep (v, 0.0, 1.0) * kLastNote);
    else
        setGlide (uimath::gRound (uimath::gOfU (clampKeep (v, 0.0, 1.0))));
}

float PanelGlide::nodeX() const
{
    return mode() == mOff ? G::x0 : sync() ? ggXs (noteIndex()) : ggX (glideMs());   // S:1841
}

std::vector<PicHandle> PanelGlide::makeHandles()
{
    PicHandle h;
    h.id = hG;
    h.kind = PicHandle::Kind::node;
    h.x = nodeX();
    h.y = G::yh;
    h.main = true;
    h.colour = colourOf (Setting::glide);
    h.off = mode() == mOff || trigger();   // S:1855: lit = on && style === 'note'
    h.start = [this, x = h.x] { dragX_ = x; };
    h.drag = [this] (const DragInfo& d)
    {
        dragX_ = clampKeep (dragX_ + d.dx, G::x0 - 30, G::x0 + G::span);
        glideSet (dragX_ < G::x0 - 12 ? -1.0 : sync() ? (dragX_ - G::x0 - 16) / (15.0 * kLastNote) : (dragX_ - G::x0) / G::span);
    };
    h.end = [this] (bool cancel) { gesture_.finish (cancel); };
    h.dbl = [this]   // S:1850
    {
        if (mode() == mOff)
            setMode (lastOn_);
        if (sync())
            setNote (1);
        else
            setGlide (ms_.def());
        gesture_.finish (false);
    };
    h.key = [this] (int lr, int ud, bool shift)   // S:1851
    {
        const int d = lr != 0 ? lr : ud;
        if (mode() == mOff)
        {
            if (d > 0)
                setMode (lastOn_);
        }
        else if (sync())
            setNote (noteIndex() + d);
        else
            setGlide (uimath::gRound (uimath::gOfU (clampKeep (uimath::uOfG (glideMs()) + d * (shift ? 0.005 : 0.03), 0.0, 1.0))));
        gesture_.finish (false);
    };
    h.hint = [this]   // S:1857
    {
        if (mode() == mOff)
            return juce::String ("off");
        return sync() ? noteLabel() + "   " + juce::String (shownMs()) + " ms" : juce::String (shownMs()) + " ms";
    };
    return { h };
}

void PanelGlide::paintPicture (juce::Graphics& g, PicCanvas& c)
{
    const auto C = colourOf (Setting::glide);
    const bool on = mode() != mOff, lit = on && ! trigger(), isSync = sync(), live = c.live();
    const float x1 = nodeX(), xr = kPicW - 6.0f;
    const float e1 = mode() == mLegato ? G::x0 + 26 : mode() == mAlways ? G::x0 - 16 : G::x0;   // S:1844
    const int ms = shownMs(), note = noteIndex();

    // the time axis: ms (log, like the drag) or the note values (S:1845-1847)
    g.setColour (grey::line2);
    g.fillRect (G::x0, G::ax, G::span, 1.0f);
    g.setFont (mono (9.0f));
    const auto label = [&g] (const juce::String& t, float x, float y)
    {
        g.drawText (t, juce::Rectangle<float> (x - 40.0f, y - 6.0f, 80.0f, 12.0f), juce::Justification::centred, false);
    };
    if (isSync)
    {
        for (int i = 0; i < kNotes; ++i)
        {
            const auto nt = pageNoteLabel (i);
            const float x = std::round (ggXs (i)) + 0.5f;
            const bool plain = ! (nt.endsWithChar ('T') || nt.endsWithChar ('.')), cur = i == note && on;
            g.setColour (cur ? C : plain ? juce::Colour (0xff3a3a3a) : grey::line2);
            const float r = plain ? 4.0f : 2.0f;
            g.fillRect (x - 0.5f, G::ax - r, 1.0f, 2.0f * r);
            if (plain)
            {
                g.setColour (cur ? juce::Colour (0xffb0b0b0) : grey::t3);
                label (nt, x + (i == kLastNote ? 5.0f : i == kLastNote - 2 ? -3.0f : 0.0f), G::ax + 13.0f);
            }
        }
    }
    else
        for (const int t : { 0, 10, 100, 1000 })
        {
            const float x = std::round (ggX (t)) + 0.5f;
            g.setColour (grey::line2);
            g.fillRect (x - 0.5f, G::ax - 3.0f, 1.0f, 7.0f);
            g.setColour (grey::t3);
            label (t == 1000 ? "1000 ms" : juce::String (t), x - (t == 1000 ? 6.0f : 0.0f), G::ax + 13.0f);
        }

    // the two keys: grey bars at their pitch (legato: held together, always: apart) (S:1848)
    g.setColour (juce::Colour (0xff2e2e2e));
    g.fillRect (6.0f, G::yl - 1.5f, std::max (0.0f, e1 - 6.0f), 3.0f);
    g.fillRect (G::x0, G::yh - 1.5f, xr - G::x0, 3.0f);

    // what sounds: the first note, then the slide to the second (S:1849)
    juce::Path a, b;
    a.startNewSubPath (6.0f, G::yl);
    a.lineTo (std::min (e1, G::x0), G::yl);
    b.startNewSubPath (G::x0, G::yl);
    if (on && ms > 0)
        for (float x = G::x0; x < x1; x += 2.0f)
        {
            const double u = isSync ? (x - G::x0) / (x1 - G::x0) : uimath::gOfU ((x - G::x0) / G::span) / ms;
            b.lineTo (x, static_cast<float> (G::yl + (G::yh - G::yl) * ease (clampKeep (u, 0.0, 1.0))));
        }
    b.lineTo (x1, G::yh);
    b.lineTo (xr, G::yh);

    if (lit)
    {
        const std::uint64_t ka = num::cacheKeyStep (0x51ed270b, static_cast<std::uint64_t> (mode()));
        std::uint64_t kb = num::cacheKeyStep (0xa3b1c5d7, static_cast<std::uint64_t> (mode()));
        kb = num::cacheKeyStep (kb, static_cast<std::uint64_t> (std::lround (x1 * 8.0f)));
        kb = num::cacheKeyStep (kb, static_cast<std::uint64_t> (isSync ? 1 : 0) * 100000u + static_cast<std::uint64_t> (ms));
        drawNeon (g, glow_, a, C, live, false, 1.0f, ka);
        drawNeon (g, glow_, b, C, live, false, 1.0f, kb);
    }
    else
    {
        g.setColour (grey::offLine);
        g.strokePath (a, juce::PathStrokeType (1.0f));
        g.strokePath (b, juce::PathStrokeType (1.0f));
    }
}

void PanelGlide::paintContent (juce::Graphics& g, juce::Rectangle<int> /*area*/)
{
    // the line that explains the mode (S:1279)
    {
        const auto r = blurbRect();
        g.setFont (mono (10.0f));
        g.setColour (grey::t3);
        g.drawText (blurbShown(), r, juce::Justification::centredLeft, false);
    }
    // 'bpm N' at the right end of the row: the host tempo, read only (S:202-203; dim when the glide is in ms)
    {
        const auto r = bpmRect();
        const auto font = mono (11.0f);
        g.setFont (font);
        const juce::String v (jsRoundI (bpm_));
        const float cw = juce::GlyphArrangement::getStringWidth (font, "0");
        const float vw = std::max (3.0f * cw, juce::GlyphArrangement::getStringWidth (font, v));   // min-width 3ch
        const float bw = juce::GlyphArrangement::getStringWidth (font, "bpm");
        const float right = static_cast<float> (r.getRight());
        g.setColour (grey::t3);
        g.drawText ("bpm", juce::Rectangle<float> (right - vw - 8.0f - bw, static_cast<float> (r.getY()), bw + 2.0f, static_cast<float> (r.getHeight())),
                    juce::Justification::centredLeft, false);
        g.setColour (sync() ? grey::t1 : grey::t3);
        g.drawText (v, juce::Rectangle<float> (right - vw, static_cast<float> (r.getY()), vw, static_cast<float> (r.getHeight())),
                    juce::Justification::centredRight, false);
    }
}

} // namespace bd::plugin::ui
