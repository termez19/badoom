#include "plugin/ui/PanelWave.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "core/ui_math.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Glyphs.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

namespace bd::plugin::ui
{

namespace
{
    const juce::String kGap ("   ");   // the three spaces between the parts of a line
    const char* const kWaveName[] = { "sine", "triangle", "saw", "square" };
    const char* const kWaveBlurb[] = { "sine: the clean tone, no edge", "triangle: a soft edge, a few odd harmonics",
                                       "saw: bright, every harmonic", "square: hard and hollow, odd harmonics" };
    // the words under the picture when no shape is hovered (mockup v10, part5b-wave BL.A): two lines
    constexpr const char* kDefaultBlurb =
        "crest: sideways = lean left / right, up / down = shape \xc2\xb7 sub: up / down = level, sideways = octave";

    // The words split into lines of at most w px, at spaces (the CSS white-space: normal of .mblurb.two).
    std::vector<juce::String> wrapLines (const juce::Font& f, const juce::String& text, float w)
    {
        std::vector<juce::String> out;
        juce::StringArray words;
        words.addTokens (text, " ", "");
        juce::String cur;
        for (const auto& word : words)
        {
            const auto t = cur.isEmpty() ? word : cur + " " + word;
            if (juce::GlyphArrangement::getStringWidth (f, t) > w && cur.isNotEmpty())
            {
                out.push_back (cur);
                cur = word;
            }
            else
                cur = t;
        }
        if (cur.isNotEmpty())
            out.push_back (cur);
        return out;
    }
    constexpr double kTwoPi = 6.2832;    // the page's own constant

    // the sub is a deep red, thicker and darker than the body (CS of the mockup)
    const juce::Colour kSubRed { 0xffb30000 };

    double round1 (double v) noexcept { return jsRound (v * 10.0) / 10.0; }
    double smooth (double x) noexcept
    {
        x = std::clamp (x, 0.0, 1.0);
        return x * x * (3.0 - 2.0 * x);
    }
    double gainOf (bool on, double db) noexcept { return on && db > -60.0 ? std::pow (10.0, db / 20.0) : 0.0; }

    std::uint64_t keyOf (std::initializer_list<double> values) noexcept
    {
        std::uint64_t h = 1469598103934665603ull;
        for (const double v : values)
        {
            std::uint64_t bits = 0;
            std::memcpy (&bits, &v, sizeof bits);
            h = (h ^ bits) * 1099511628211ull;
        }
        return h;
    }

    // The parameters one drag touches: each is begun at its first change, all are ended together (one host gesture each).
    struct Touch
    {
        ParamBinding* open[4] {};
        int n = 0;

        void set (ParamBinding& b, double value)
        {
            if (std::abs (b.plain() - value) < 1.0e-6)
                return;
            bool known = false;
            for (int i = 0; i < n; ++i)
                known = known || open[i] == &b;
            if (! known && n < 4)
            {
                b.begin();
                open[n++] = &b;
            }
            b.set (value);
        }

        void end()
        {
            for (int i = 0; i < n; ++i)
                open[i]->end();
            n = 0;
        }
    };

    // Text with the middle of its line on yMid; x is the left, the right or the middle by `j`.
    void text (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j, juce::Colour c, float w = 200.0f)
    {
        g.setColour (c);
        g.setFont (mono (9.0f));
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (s, juce::Rectangle<float> (left, yMid - 6.0f, w, 12.0f), j, false);
    }

    // A label on a dark plate (the words round the crest while it is hot).
    void plate (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j, bool lit)
    {
        const float w = juce::GlyphArrangement::getStringWidth (mono (9.0f), s);
        const float left = j == juce::Justification::right ? x - w : j == juce::Justification::centred ? x - w * 0.5f : x;
        g.setColour (juce::Colours::black.withAlpha (0.8f));
        g.fillRect (left - 3.0f, yMid - 6.0f, w + 6.0f, 12.0f);
        text (g, s, left, yMid, juce::Justification::left, lit ? grey::t1 : grey::t3, w + 2.0f);
    }

    void polyline (juce::Path& p, const std::vector<juce::Point<float>>& pts)
    {
        for (size_t i = 0; i < pts.size(); ++i)
        {
            if (i == 0)
                p.startNewSubPath (pts[i]);
            else
                p.lineTo (pts[i]);
        }
    }

    // P.curve: halo, glow, core from the cache; a hand dragging drops the halo and the blur (no blur per frame).
    void curve (juce::Graphics& g, GlowCache& cache, const juce::Path& p, juce::Colour c, bool live, std::uint64_t key, float a = 1.0f)
    {
        if (p.isEmpty())
            return;
        if (live)
        {
            g.setColour (c.withAlpha (0.55f * a));
            g.strokePath (p, juce::PathStrokeType (2.2f));
            g.setColour (mixWhite (c, 0.25f).withAlpha (a));
            g.strokePath (p, juce::PathStrokeType (1.3f));
        }
        else
            cache.draw (g, p, c, kIconRecipe, key, a);
    }

    // The glyph of a shape button in the 28 x 15 box of ModeRow (the page's 26 x 14 scaled).
    juce::Path glyphOf (int wave)
    {
        GlyphInput in;
        in.wave = wave;
        juce::Path p = settingGlyphPath (Setting::wave, in);
        p.applyTransform (juce::AffineTransform::scale (static_cast<float> (ModeRow::kGlyphW) / kGlyphW,
                                                        static_cast<float> (ModeRow::kGlyphH) / kGlyphH));
        return p;
    }

    constexpr double kRest[] = { 0.0, 0.8, 0.0, -0.8 };   // the shape axis at rest: sine, triangle, (saw), square
}

struct PanelWave::Impl
{
    Impl (Processor& p, const std::function<void()>& changed)
        : wave (p, "wave", changed), bend (p, "waveBend", changed), subOct (p, "subOct", changed),
          subOn (p, "mixSubOn", changed), subDb (p, "mixSubDb", changed), bodyOn (p, "mixBodyOn", changed),
          bodyDb (p, "mixBodyDb", changed)
    {
    }

    int waveIndex() const { return std::clamp (static_cast<int> (std::lround (wave.plain())), 0, 3); }
    // the sub is on when its lane is not muted and not at the floor of the host range (-60 dB = off)
    bool on() const { return subOn.plain() >= 0.5 && subDb.plain() > -59.95; }
    int octave() const { return -std::clamp (static_cast<int> (std::lround (subOct.plain())), 0, 2); }

    ParamBinding wave, bend, subOct, subOn, subDb, bodyOn, bodyDb;
    Touch touch;   // the drag in the hand
};

// ---- the maths --------------------------------------------------------------------------------------------------------

double PanelWave::bendR (double b) noexcept
{
    return std::clamp (0.5 + 0.5 * b, 1.0e-6, 1.0 - 1.0e-6);
}

double PanelWave::shapeAt (int wave, double p) noexcept
{
    switch (wave)   // WFN
    {
        case 0: return std::sin (kTwoPi * p);
        case 1:
        {
            const double q = std::fmod (std::fmod (p + 0.25, 1.0) + 1.0, 1.0);
            return q < 0.5 ? 4 * q - 1 : 3 - 4 * q;
        }
        case 2: return 1 - 2 * (std::fmod (std::fmod (p, 1.0) + 1.0, 1.0));
        default: return std::fmod (std::fmod (p, 1.0) + 1.0, 1.0) < 0.5 ? 1.0 : -1.0;
    }
}

double PanelWave::waveAt (int wave, double bend, double q) noexcept
{
    const double b = std::clamp (bend, -1.0, 1.0);
    if (b == 0.0 || wave == 2)
        return shapeAt (wave, q);
    const double R = bendR (b);
    const double x = q - std::floor (q + R / 2);
    const double u = x < R / 2 ? x / (2 * R) : 0.5 + (x - 0.5) / (2 * (1 - R));
    if (wave == 0)
    {
        const double m = std::abs (b) * std::abs (b) * std::abs (b);
        return (1 - m) * shapeAt (0, u) + m * shapeAt (1, u);
    }
    return shapeAt (wave, u);
}

PanelWave::Crest PanelWave::crestStart (int wave, double bend) noexcept
{
    if (wave == 2)
        return { 0.0, -1.0 };
    return { kRest[std::clamp (wave, 0, 3)], bend };
}

PanelWave::Crest PanelWave::crestStep (Crest c, double dx, double dy) noexcept
{
    c.sy = std::clamp (c.sy - dy / kShapeStepPx, -1.0, 1.0);
    c.b = std::clamp (c.b + dx / (0.25 * kPw), -1.0, 1.0);
    return c;
}

double PanelWave::snapBend (double b) noexcept
{
    if (std::abs (b) < 0.03)
        return 0.0;
    if (std::abs (b) > 0.97)
        return b < 0 ? -1.0 : 1.0;
    return std::round (b * 1000.0) / 1000.0;
}

int PanelWave::waveOfCrest (const Crest& c) noexcept
{
    const int vt = std::abs (c.sy) < 0.4 ? 0 : c.sy > 0 ? 1 : 3;
    const double b = snapBend (c.b);
    return std::abs (b) == 1.0 && b < 0 && vt != 3 ? 2 : vt;
}

double PanelWave::amp (bool subOn, double subDb) noexcept
{
    return subOn ? kAS * std::clamp ((subDb - kSubMin) / -kSubMin, 0.0, 1.0) : 0.0;
}

juce::Point<double> PanelWave::nodeOf (bool subOn, double subDb, int octave) noexcept
{
    return { kX0 + 0.25 * kPw * stretch (octave), kYS - amp (subOn, subDb) };
}

int PanelWave::octaveOfX (double x) noexcept
{
    const double s = std::clamp ((x - kX0) / (0.25 * kPw), 1.0, 4.0);
    return s < 1.414 ? 0 : s < 2.83 ? -1 : -2;
}

bool PanelWave::onOfY (double y) noexcept
{
    return y <= kYS + 5.0;
}

double PanelWave::dbOfY (double y) noexcept
{
    const double u = std::clamp ((kYS - y) / kAS, 0.0, 1.0);
    return std::clamp (round1 (kSubMin + u * -kSubMin), kSubMin, 0.0);
}

juce::String PanelWave::leanText (double bend)
{
    return "lean " + juce::String (static_cast<int> (jsRound (std::abs (bend) * 100.0))) + "% " + (bend < 0 ? "l" : "r");
}

juce::String PanelWave::readoutOf (int wave, double bend, bool subOn, double subDb, int octave)
{
    // '<b>sine</b>   lean 40% r   sub <b>-6.0</b> dB   <b>0</b> oct' | '<b>sine</b>   sub <b>off</b>'
    wave = std::clamp (wave, 0, 3);
    juce::String s = emph (kWaveName[wave]);
    if (std::abs (bend) > 0.005 && wave != 3)
        s += kGap + leanText (bend);
    s += kGap + "sub ";
    if (subOn)
        s += emph (juce::String (uimath::toFixed (subDb, 1))) + " dB" + kGap + emph (juce::String (octave)) + " oct";
    else
        s += emph ("off");
    return s;
}

int PanelWave::waveIndex() const
{
    return impl_ != nullptr ? impl_->waveIndex() : 0;
}

double PanelWave::bendShown() const
{
    if (impl_ == nullptr)
        return 0.0;
    return impl_->waveIndex() == 2 ? -1.0 : impl_->bend.plain();
}

// ---- the panel ------------------------------------------------------------------------------------------------------

PanelWave::PanelWave (UiContext& ctx)
    : Panel ("wave", kContentW, kContentH), ctx_ (ctx), canvas_ (ctx, kPicW, kPicH), row_ (colourOf (Setting::wave))
{
    impl_ = std::make_unique<Impl> (ctx.proc, [this] { onParam(); });

    canvas_.handles = [this] { return makeHandles(); };
    canvas_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { paintPicture (g, c); };
    canvas_.setTitle ("wave picture: drag the crest, sideways = lean, up or down = shape; drag the sub, sideways = octave, up or down = level");
    addAndMakeVisible (canvas_);
    canvas_.addMouseListener (this, false);

    std::vector<ModeRow::Option> opts;
    for (int i = 0; i < 4; ++i)
        opts.push_back ({ kWaveName[i], glyphOf (i), kWaveBlurb[i], false, false });
    row_.setOptions (std::move (opts), juce::String::fromUTF8 (kDefaultBlurb));
    row_.setBlurbDrawn (false);   // the line is drawn by the panel, under the picture
    row_.onBlurbChanged = [this] {
        const auto a = contentBounds();
        repaint (a.getX(), a.getY() + kHintTop, a.getWidth(), kHintH);
    };
    row_.onSelect = [this] (int i)   // one complete change: the shape and its lean (the saw is bend -1, the rest start straight)
    {
        ctx_.begin();
        Touch t;
        t.set (impl_->wave, i);
        t.set (impl_->bend, i == 2 ? -1.0 : 0.0);
        t.end();
        ctx_.end();
    };
    row_.setSelected (impl_->waveIndex());
    addAndMakeVisible (row_);
    relayout();
}

PanelWave::~PanelWave()
{
    canvas_.removeMouseListener (this);
}

void PanelWave::layoutContent (juce::Rectangle<int> area)
{
    row_.setBounds (area.getX(), area.getY() + kRowTop, kPicW, ModeRow::kButtonH);
    canvas_.setBounds (area.getX(), area.getY() + kPicTop, kPicW, kPicH);
}

void PanelWave::paintContent (juce::Graphics& g, juce::Rectangle<int> area)
{
    g.setColour (grey::t3);
    g.setFont (mono (10.0f));
    const auto font = mono (10.0f);
    int y = area.getY() + kHintTop;
    for (const auto& line : wrapLines (font, row_.blurbShown(), static_cast<float> (area.getWidth())))
    {
        g.drawText (line, area.getX(), y, area.getWidth(), 14, juce::Justification::centredLeft, false);
        y += 14;
    }
}

juce::String PanelWave::readout() const
{
    if (impl_ == nullptr)
        return {};
    return readoutOf (impl_->waveIndex(), bendShown(), impl_->on(), impl_->subDb.plain(), impl_->octave());
}

void PanelWave::onParam()
{
    row_.setSelected (impl_->waveIndex());
    canvas_.repaint();
    refreshReadout();
}

bool PanelWave::glyphHot (juce::Point<float> p) const noexcept
{
    return p.x < 38.0f && p.y > static_cast<float> (kSep);
}

// The pointer in the picture: it chooses the main handle, and a tap on the glyph of the sub switches the sub.
void PanelWave::mouseMove (const juce::MouseEvent& e)
{
    if (e.eventComponent != &canvas_)
        return;
    pointerY_ = e.position.y;
    const bool hv = glyphHot (e.position);
    if (hv != glyphHover_)
    {
        glyphHover_ = hv;
        canvas_.repaint (0, static_cast<int> (kSep), 40, kPicH - static_cast<int> (kSep));
    }
}

void PanelWave::mouseExit (const juce::MouseEvent& e)
{
    if (e.eventComponent == &canvas_ && glyphHover_)
    {
        glyphHover_ = false;
        canvas_.repaint (0, static_cast<int> (kSep), 40, kPicH - static_cast<int> (kSep));
    }
}

void PanelWave::mouseDown (const juce::MouseEvent& e)
{
    if (e.eventComponent != &canvas_)
        return;
    pointerY_ = e.position.y;
    tapValid_ = e.mods.isLeftButtonDown() && glyphHot (e.position);
    tapDown_ = e.position;
}

void PanelWave::mouseUp (const juce::MouseEvent& e)
{
    if (e.eventComponent != &canvas_ || ! tapValid_)
        return;
    tapValid_ = false;
    if (e.position.getDistanceFrom (tapDown_) > 3.0f)
        return;
    ctx_.begin();
    Touch t;
    t.set (impl_->subOn, impl_->on() ? 0.0 : 1.0);
    t.end();
    ctx_.end();
}

std::vector<PicHandle> PanelWave::makeHandles()
{
    auto& I = *impl_;
    const auto C = colourOf (Setting::wave);
    const bool top = pointerY_ < static_cast<float> (kSep);
    const bool subHeld = canvas_.heldId() == sub;

    // ---- the crest: sideways = the lean, up / down = the shape ----
    PicHandle c;
    c.id = crest;
    c.kind = PicHandle::Kind::node;
    c.main = top;
    c.x = static_cast<float> (crestX (bendShown()));
    c.y = static_cast<float> (kYB - kAB);
    c.colour = C;
    c.axis = HandleArt::Axis::xy;
    c.start = [this]
    {
        auto& i = *impl_;
        hand_.wave0 = i.waveIndex();
        hand_.bend0 = i.bend.plain();
        hand_.crest = crestStart (hand_.wave0, bendShown());
        i.touch.end();
    };
    c.drag = [this] (const DragInfo& d)
    {
        auto& i = *impl_;
        hand_.crest = crestStep (hand_.crest, static_cast<double> (d.dx), static_cast<double> (d.dy));
        i.touch.set (i.wave, static_cast<double> (waveOfCrest (hand_.crest)));
        i.touch.set (i.bend, snapBend (hand_.crest.b));
    };
    c.end = [this] (bool cancel)
    {
        auto& i = *impl_;
        if (cancel)   // Esc: the values of the start
        {
            i.touch.set (i.wave, static_cast<double> (hand_.wave0));
            i.touch.set (i.bend, hand_.bend0);
        }
        i.touch.end();
    };
    c.dbl = [this]   // sine, no lean
    {
        auto& i = *impl_;
        Touch t;
        t.set (i.wave, 0.0);
        t.set (i.bend, 0.0);
        t.end();
    };
    c.key = [this] (int lr, int ud, bool fine)   // left / right = the lean (0.05, Shift 0.01), up / down = the shape
    {
        auto& i = *impl_;
        Touch t;
        Crest k = crestStart (i.waveIndex(), bendShown());
        if (lr != 0)
        {
            // no dead zone for the keys (a Shift step of 0.01 must leave 0), but the ends are the ends
            double b = std::clamp (k.b + lr * (fine ? 0.01 : 0.05), -1.0, 1.0);
            b = std::abs (b) < 0.005 ? 0.0 : std::abs (b) > 0.97 ? (b < 0 ? -1.0 : 1.0) : std::round (b * 1000.0) / 1000.0;
            k.b = b;
            t.set (i.wave, static_cast<double> (waveOfCrest (k)));
            t.set (i.bend, b);
        }
        else if (ud != 0 && i.waveIndex() != 2)
        {
            const int order[] = { 3, 0, 1 };   // down = square, middle = sine, up = triangle
            int at = i.waveIndex() == 3 ? 0 : i.waveIndex() == 0 ? 1 : 2;
            at = std::clamp (at + ud, 0, 2);
            t.set (i.wave, static_cast<double> (order[at]));
        }
        t.end();
    };
    c.hint = [this]
    {
        auto& i = *impl_;
        const int w = i.waveIndex();
        juce::String s = kWaveName[w];
        if (w != 2 && w != 3 && std::abs (i.bend.plain()) > 0.005)
            s += kGap + leanText (i.bend.plain());
        return s;
    };

    // ---- the sub: sideways = the octave, up / down = the level ----
    const bool on = I.on();
    const int oct = I.octave();
    const auto node = nodeOf (on, I.subDb.plain(), oct);
    PicHandle h;
    h.id = sub;
    h.kind = PicHandle::Kind::node;
    h.main = ! top;
    h.x = static_cast<float> (subHeld ? std::clamp (hand_.tx, kX0 + 0.25 * kPw, kX0 + kPw) : node.x);
    h.y = static_cast<float> (node.y);
    h.off = ! on;
    h.colour = C;
    h.axis = HandleArt::Axis::xy;
    h.start = [this]
    {
        auto& i = *impl_;
        hand_.on = i.subOn.plain() >= 0.5;
        hand_.db = i.subDb.plain();
        hand_.oct = i.octave();
        const bool shown = i.on();
        const auto n = nodeOf (shown, hand_.db, hand_.oct);
        hand_.tx = n.x;
        hand_.ty = shown ? n.y : kYS + 6.0;   // an off sub starts under the floor
        i.touch.end();
    };
    h.drag = [this] (const DragInfo& d)
    {
        auto& i = *impl_;
        hand_.tx = std::clamp (hand_.tx + static_cast<double> (d.dx), kX0 + 0.25 * kPw, kX0 + kPw);
        hand_.ty = std::clamp (hand_.ty + static_cast<double> (d.dy), kYS - kAS, kYS + 12.0);
        const bool nowOn = onOfY (hand_.ty);
        i.touch.set (i.subOct, static_cast<double> (-octaveOfX (hand_.tx)));
        i.touch.set (i.subOn, nowOn ? 1.0 : 0.0);
        if (nowOn)
            i.touch.set (i.subDb, dbOfY (hand_.ty));
    };
    h.end = [this] (bool cancel)
    {
        auto& i = *impl_;
        if (cancel)   // Esc: the values of the start
        {
            i.touch.set (i.subOct, static_cast<double> (-hand_.oct));
            i.touch.set (i.subOn, hand_.on ? 1.0 : 0.0);
            i.touch.set (i.subDb, hand_.db);
        }
        i.touch.end();
    };
    h.dbl = [this]   // on / off
    {
        auto& i = *impl_;
        Touch t;
        t.set (i.subOn, i.on() ? 0.0 : 1.0);
        t.end();
    };
    h.key = [this] (int lr, int ud, bool fine)   // up / down = level (1 dB, Shift 0.1), left / right = octave
    {
        auto& i = *impl_;
        Touch t;
        if (ud != 0)
        {
            const double cur = i.subDb.plain();
            t.set (i.subOn, 1.0);
            t.set (i.subDb, std::clamp (round1 (cur + ud * (fine ? 0.1 : 1.0)), -60.0, std::max (0.0, cur)));
        }
        else if (lr != 0)
            t.set (i.subOct, static_cast<double> (-std::clamp (i.octave() - lr, -2, 0)));
        t.end();
    };
    h.hint = [this]
    {
        auto& i = *impl_;
        if (! i.on())
            return juce::String ("sub off");
        const int o = i.octave();
        return juce::String (uimath::toFixed (i.subDb.plain(), 1)) + " dB" + kGap + (o == 0 ? juce::String ("same") : juce::String (o) + " oct");
    };

    return { c, h };
}

// ---- the picture ------------------------------------------------------------------------------------------------------

void PanelWave::paintPicture (juce::Graphics& g, PicCanvas& cv)
{
    auto& I = *impl_;
    const int wave = I.waveIndex();
    const double bend = bendShown();
    const bool on = I.on();
    const int oct = I.octave();
    const auto C = colourOf (Setting::wave);
    const bool live = cv.live();
    const bool crestHeld = cv.heldId() == crest, subHeld = cv.heldId() == sub;
    const float w = static_cast<float> (kPicW);
    const double x1 = kX0 + 2 * kPw;

    // the shape axis: held = the live drag, else where the shape rests; the picture mixes the sine with the target by it
    const double sy = crestHeld ? hand_.crest.sy : kRest[wave];
    const double wt = smooth (std::abs (sy) / 0.8);
    const int tgt = sy >= 0 ? 1 : 3;
    const double s = subHeld ? std::clamp ((hand_.tx - kX0) / (0.25 * kPw), 1.0, 4.0) : stretch (oct);
    const double am = amp (on, I.subDb.plain());
    const double gB = gainOf (I.bodyOn.plain() >= 0.5, I.bodyDb.plain());
    const double gS = on ? gainOf (true, I.subDb.plain()) : 0.0;

    std::vector<juce::Point<float>> top, sb, sm;
    for (double x = kX0; x <= x1; x += 1.0)
    {
        const double q = (x - kX0) / kPw;
        // a square ignores the lean in the engine: the picture does too
        const double bv = (1 - wt) * waveAt (0, bend, q) + wt * waveAt (tgt, tgt == 3 ? 0.0 : bend, q);
        const double sv = std::sin (kTwoPi * q / s);
        top.emplace_back (static_cast<float> (x), static_cast<float> (kYB - bv * kAB));
        sb.emplace_back (static_cast<float> (x), static_cast<float> (kYS - sv * (on ? am : kAS * 0.3)));
        double a = (bv * gB + sv * gS) * 0.8;
        const double aa = std::abs (a);
        if (aa > 0.8)
            a = (a < 0 ? -1.0 : 1.0) * (0.8 + 0.2 * std::tanh ((aa - 0.8) / 0.2));
        sm.emplace_back (static_cast<float> (x), static_cast<float> (kYB - a / 0.8 * kAB));
    }

    // the guide lines: the body, the sub, the separator and the 0 dB line of the sub
    const auto hline = [&] (double xa, double xb, double y, juce::Colour c)
    {
        g.setColour (c);
        g.fillRect (static_cast<float> (xa), static_cast<float> (std::floor (y)), static_cast<float> (xb - xa), 1.0f);
    };
    hline (kX0, x1, kYB, grey::frame);
    hline (kX0, x1, kYS, grey::frame);
    hline (0, kPicW, kSep, grey::line2);
    hline (kX0, kPicW, kYS - kAS, grey::line3);
    text (g, "0 dB", w, static_cast<float> (kYS - kAS - 7.0), juce::Justification::right, grey::t3);
    text (g, "body", 2.0f, static_cast<float> (kYB - 12.0), juce::Justification::left, grey::t3);

    // the glyph of the sub: a tap switches it on / off
    {
        juce::Path gl;
        for (int i = 0; i <= 20; ++i)
        {
            const float x = 5.0f + static_cast<float> (i);
            const float y = static_cast<float> (kYS - 12.0) - std::sin (static_cast<float> (i) / 20.0f * 6.2832f) * 4.0f;
            if (i == 0)
                gl.startNewSubPath (x, y);
            else
                gl.lineTo (x, y);
        }
        g.setColour (on ? (glyphHover_ ? mixWhite (C, 0.5f) : C) : (glyphHover_ ? juce::Colour (0xffb0b0b0) : grey::iconOff));
        g.strokePath (gl, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        text (g, on ? "sub" : "sub off", 2.0f, static_cast<float> (kYS + 4.0), juce::Justification::left,
              on ? (glyphHover_ ? grey::t1 : grey::t2) : grey::t3);
    }

    // the sub: a thick dark red sine that stretches with the octave; off = a dashed grey line
    juce::Path subPath, topPath, sumPath;
    polyline (subPath, sb);
    polyline (topPath, top);
    polyline (sumPath, sm);
    if (on)
    {
        g.setColour (kSubRed.withAlpha (0.45f));
        g.strokePath (subPath, juce::PathStrokeType (5.0f));
        curve (g, glow_, subPath, kSubRed, live, keyOf ({ 2.0, static_cast<double> (oct), am }), 0.9f);
    }
    else
    {
        juce::Path dashed;
        const float dashes[] = { 2.0f, 3.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, subPath, dashes, 2);
        g.setColour (grey::iconOff);
        g.fillPath (dashed);
    }
    curve (g, glow_, topPath, C, live, keyOf ({ 1.0, static_cast<double> (wave), bend }));

    // the white line = what you hear of the body and the sub together
    if (on && gS > 0.0)
    {
        g.setColour (juce::Colours::white.withAlpha (0.9f));
        g.strokePath (sumPath, juce::PathStrokeType (1.0f));
        text (g, wave == 0 && oct == 0 && std::abs (bend) < 0.005 ? "same pitch: adds weight" : "white: body + sub", w - 2.0f, 8.0f,
              juce::Justification::right, grey::t1);
    }

    // the stops of the octave
    for (const int o : { 0, -1, -2 })
    {
        const double x = kX0 + 0.25 * kPw * stretch (o);
        const bool act = o == oct && on;
        g.setColour (act ? C : juce::Colour (0xff333333));
        g.fillRect (static_cast<int> (std::floor (x)), static_cast<int> (kYS + kAS) + 4, 1, 5);
        text (g, o == 0 ? juce::String ("same") : juce::String (o) + " oct", static_cast<float> (x), static_cast<float> (kPicH) - 7.0f,
              juce::Justification::centred, act ? grey::t1 : grey::t3, 60.0f);
    }

    // while the crest is hovered: where up, down and sideways lead (a held crest has the plate of its hint instead)
    if (cv.hot (crest) && ! crestHeld)
    {
        const double cx = crestX (bend), cy = kYB - kAB;
        const int cur = std::abs (sy) < 0.4 ? 0 : sy > 0 ? 1 : 3;
        const int lean = bend < -0.03 ? -1 : bend > 0.03 ? 1 : 0;
        plate (g, "triangle", static_cast<float> (cx), 7.0f, juce::Justification::centred, cur == 1);
        plate (g, "square", static_cast<float> (cx), static_cast<float> (cy + 22.0), juce::Justification::centred, cur == 3);
        const float lw = juce::GlyphArrangement::getStringWidth (mono (9.0f), "lean l") + 4.0f;
        if (cx + 20 + lw < kPicW - 2)
            plate (g, "lean r", static_cast<float> (cx + 20), static_cast<float> (cy), juce::Justification::left, lean == 1);
        if (cx - 20 - lw > kX0 - 2)
            plate (g, "lean l", static_cast<float> (cx - 20), static_cast<float> (cy), juce::Justification::right, lean == -1);
    }
}

} // namespace bd::plugin::ui
