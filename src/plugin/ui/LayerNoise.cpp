#include "plugin/ui/LayerNoise.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "plugin/ui/DrawUtil.h"
#include "plugin/ui/Gesture.h"
#include "plugin/ui/SpecFrame.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

namespace bd::plugin::ui
{

namespace
{
    constexpr const char* kGap = "   ";

    constexpr const char* kBlurbDefault = "node: left / right = colour, up / down = ring, mark = sweep";
    constexpr const char* kBlurbLp = "low-pass: the highs fall away, a dark noise";
    constexpr const char* kBlurbBp = "band-pass: a band of noise round the node";
    constexpr const char* kBlurbHp = "high-pass: only the highs, a bright noise";
    constexpr const char* kBlurbShort = "short: its own burst, it fades out by itself (the handles above)";
    constexpr const char* kBlurbWhole = "whole: the noise follows the envelope on the wave, holds while the key is down, goes to 0 with the release";
    constexpr const char* kWholeNote = "whole note: follows the envelope on the wave";
    constexpr const char* kOffNote = "off in mix: tap its glyph there to hear it";

    // the glyphs of the page (part6.html TYG, LENG), in the 28 x 15 box
    constexpr const char* kGlyphLp = "M1 5H13Q18 5 20 8L27 13";
    constexpr const char* kGlyphBp = "M1 13L8 13Q12 13 14 6Q16 13 20 13L27 13";
    constexpr const char* kGlyphHp = "M1 13L8 8Q10 5 15 5H27";
    constexpr const char* kGlyphShort = "M1 13L3 4Q6 12 12 13H27";
    constexpr const char* kGlyphWhole = "M1 13L3 4Q6 7 9 8H21Q24 8 27 13";

    constexpr LayerNoise::Word kWords[LayerNoise::kWordCount] = {
        { "air",    2, 8000, 8000, 30, 0.8 },
        { "hiss",   1, 5000, 5000, 30, 0.8 },
        { "snap",   1, 2500, 1200, 30, 1.5 },
        { "crunch", 1, 1200, 600,  60, 2.0 },
        { "thump",  0, 400,  150,  80, 0.8 },
    };
    constexpr const char* kTypeNames[3] = { "lp", "bp", "hp" };

    // the box of every caption of the pictures: 110 wide, 12 high, centred on the given middle
    constexpr draw::LabelBox kLabelBox { 110.0f, 12.0f, 6.0f };
    // the frame of the spectrum: the whole tab width, +12 .. -36 dB on kTop .. kBase
    constexpr spec::Axes kAxes { 0.0, LayerNoise::kTop, static_cast<double> (LayerNoise::kWidth), LayerNoise::kBase,
                                 LayerNoise::kTopDb, LayerNoise::kBotDb };

    // The silhouette of a word in the 28 x 15 box (part6.html wordSil).
    juce::Path wordPath (const LayerNoise::Word& w)
    {
        constexpr int n = 40;
        double v[n + 1], mx = -1e9;
        for (int i = 0; i <= n; ++i)
        {
            v[i] = LayerNoise::responseDb (w.type, w.freq, w.q, 20.0 * std::pow (1000.0, i / 40.0));
            mx = std::max (mx, v[i]);
        }
        return draw::pathOf (n + 1, [&] (int i) {
            const float x = static_cast<float> (1.0 + i / 40.0 * 26.0);
            const float y = static_cast<float> (clampD (2.0 + (mx - v[i]) * 11.0 / 30.0, 2.0, 14.0));
            return juce::Point<float> (x, y);
        });
    }
}

// ---- the maths --------------------------------------------------------------------------------------------------------

double LayerNoise::xOfHz (double hz) noexcept
{
    return kAxes.xOfHz (clampD (hz, 20.0, 20000.0));
}

double LayerNoise::hzOfX (double x) noexcept
{
    return 20.0 * std::pow (1000.0, clampD (x / kWidth, 0.0, 1.0));
}

double LayerNoise::yOfDb (double db) noexcept
{
    return kAxes.yOfDb (db);
}

double LayerNoise::dbOfY (double y) noexcept
{
    return kTopDb - (y - kTop) / (kBase - kTop) * (kTopDb - kBotDb);
}

double LayerNoise::qToDb (double q) noexcept
{
    return -16.0 + 6.0 * std::log2 (q / 0.8);
}

double LayerNoise::dbToQ (double db) noexcept
{
    return 0.8 * std::pow (2.0, (db + 16.0) / 6.0);
}

double LayerNoise::xOfMs (double ms) noexcept
{
    return std::sqrt (clampD (ms, 0.0, kTMax) / kTMax) * kWidth;
}

double LayerNoise::msOfX (double x) noexcept
{
    const double r = clampD (x / kWidth, 0.0, 1.0);
    return r * r * kTMax;
}

double LayerNoise::responseDb (int type, double f0, double q, double f) noexcept
{
    const double w = f / f0, d = std::sqrt ((1.0 - w * w) * (1.0 - w * w) + (w / q) * (w / q)) + 1e-9;
    const double m = type == 0 ? 1.0 / d : type == 2 ? w * w / d : (w / q) / d;
    return 20.0 * std::log10 (m + 1e-9);
}

juce::Colour LayerNoise::freqColour (double hz) noexcept
{
    const double u = clampD (std::log (hz / 100.0) / std::log (100.0), 0.0, 1.0);
    return mixWhite (juce::Colour (0xff4a3ad6), static_cast<float> (0.05 + 0.75 * u));
}

const LayerNoise::Word& LayerNoise::word (int i) noexcept
{
    return kWords[std::clamp (i, 0, kWordCount - 1)];
}

// ---- the row of word sets ---------------------------------------------------------------------------------------------------

LayerNoise::WordRow::WordRow() = default;
LayerNoise::WordRow::~WordRow() = default;

void LayerNoise::WordRow::setOptions (std::vector<juce::String> names, std::vector<juce::Path> glyphs, juce::Colour colour)
{
    names_ = std::move (names);
    glyphs_ = std::move (glyphs);
    on_.assign (names_.size(), false);
    colour_ = colour;
    repaint();
}

void LayerNoise::WordRow::setOn (int i, bool on)
{
    if (i >= 0 && i < count() && on_[static_cast<size_t> (i)] != on)
    {
        on_[static_cast<size_t> (i)] = on;
        repaint();
    }
}

bool LayerNoise::WordRow::isOn (int i) const
{
    return i >= 0 && i < count() && on_[static_cast<size_t> (i)];
}

juce::Rectangle<int> LayerNoise::WordRow::buttonBounds (int i) const
{
    const int n = std::max (1, count());
    const int x0 = i * getWidth() / n, x1 = (i + 1) * getWidth() / n;
    return { x0, 0, x1 - x0, getHeight() };
}

int LayerNoise::WordRow::indexAt (juce::Point<int> p) const
{
    for (int i = 0; i < count(); ++i)
        if (buttonBounds (i).contains (p))
            return i;
    return -1;
}

void LayerNoise::WordRow::click (int i)
{
    if (i >= 0 && i < count() && onSelect)
        onSelect (i);
}

void LayerNoise::WordRow::paint (juce::Graphics& g)
{
    for (int i = 0; i < count(); ++i)
    {
        const auto cell = buttonBounds (i);
        const bool on = on_[static_cast<size_t> (i)], hov = hover_ == i;
        const auto line = on ? colour_ : hov ? grey::hover : grey::iconOff;
        const float gx = static_cast<float> (cell.getCentreX()) - 14.0f;
        g.setColour (line);
        g.strokePath (glyphs_[static_cast<size_t> (i)], juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                      juce::AffineTransform::translation (gx, 0.0f));
        g.setFont (mono (10.0f));
        g.setColour (on ? grey::t1 : hov ? grey::hover : grey::t2);
        g.drawText (names_[static_cast<size_t> (i)], juce::Rectangle<float> (static_cast<float> (cell.getX()), 18.0f, static_cast<float> (cell.getWidth()), 12.0f),
                    juce::Justification::centred, false);
    }
}

void LayerNoise::WordRow::mouseMove (const juce::MouseEvent& e)
{
    const int i = indexAt (e.getPosition());
    if (i != hover_)
    {
        hover_ = i;
        repaint();
    }
}

void LayerNoise::WordRow::mouseExit (const juce::MouseEvent&)
{
    hover_ = -1;
    repaint();
}

void LayerNoise::WordRow::mouseDown (const juce::MouseEvent& e)
{
    click (indexAt (e.getPosition()));
}

// ---- the tab ------------------------------------------------------------------------------------------------------------

LayerNoise::LayerNoise (UiContext& ctx)
    : ctx_ (ctx),
      type_ (ctx.proc, "noiseType", [this] { onParam(); }),
      freq_ (ctx.proc, "noiseFreq", [this] { onParam(); }),
      freqEnd_ (ctx.proc, "noiseFreqEnd", [this] { onParam(); }),
      q_ (ctx.proc, "noiseQ", [this] { onParam(); }),
      sweep_ (ctx.proc, "noiseSweep", [this] { onParam(); }),
      attack_ (ctx.proc, "noiseAttack", [this] { onParam(); }),
      hold_ (ctx.proc, "noiseHold", [this] { onParam(); }),
      decay_ (ctx.proc, "noiseDecay", [this] { onParam(); }),
      len_ (ctx.proc, "noiseLen", [this] { onParam(); }),
      mixOn_ (ctx.proc, "mixNoiseOn", [this] { onParam(); }),
      modes_ (colourOf (Setting::layer)),
      spec_ (ctx, kWidth, kSpecH),
      time_ (ctx, kWidth, kTimeH)
{
    held_[hF].b = &freq_;
    held_[hE].b = &freqEnd_;
    held_[hQ].b = &q_;
    held_[hA].b = &attack_;
    held_[hH].b = &hold_;
    held_[hD].b = &decay_;
    held_[hS].b = &sweep_;

    addAndMakeVisible (words_);
    addAndMakeVisible (spec_);
    addAndMakeVisible (time_);
    addAndMakeVisible (modes_);

    std::vector<juce::String> wordNames;
    std::vector<juce::Path> wordGlyphs;
    for (const auto& w : kWords)
    {
        wordNames.push_back (w.name);
        wordGlyphs.push_back (wordPath (w));
    }
    words_.setOptions (std::move (wordNames), std::move (wordGlyphs), colourOf (Setting::layer));
    words_.onSelect = [this] (int i) { pickWord (i); };

    const auto path = [] (const char* d) { return juce::Drawable::parseSVGPath (d); };
    modes_.setOptions ({ { "lp", path (kGlyphLp), kBlurbLp, false, false },
                         { "bp", path (kGlyphBp), kBlurbBp, false, false },
                         { "hp", path (kGlyphHp), kBlurbHp, false, false },
                         { "short", path (kGlyphShort), kBlurbShort, false, true },
                         { "whole", path (kGlyphWhole), kBlurbWhole, false, false } },
                       kBlurbDefault);
    modes_.onSelect = [this] (int i) { pickMode (i); };

    spec_.setTitle ("noise spectrum. drag the node: left / right = colour, up / down = ring. the mark on the axis = where the sweep ends");
    time_.setTitle ("noise in time. attack, hold and decay handles, the sweep line");
    spec_.setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    time_.setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    spec_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { drawSpectrum (g, c); };
    spec_.handles = [this] { return specHandles(); };
    time_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { drawTime (g, c); };
    time_.handles = [this] { return timeHandles(); };

    setSize (kWidth, contentHeight());
    onParam();
}

LayerNoise::~LayerNoise() = default;

void LayerNoise::resized()
{
    words_.setBounds (0, kWordsY, kWidth, kWordsH);
    spec_.setBounds (0, kSpecY, kWidth, kSpecH);
    time_.setBounds (0, kTimeY, kWidth, kTimeH);
    modes_.setBounds (0, kRowY, kWidth, ModeRow::kHeight);
}

void LayerNoise::paint (juce::Graphics&) {}

void LayerNoise::setView (std::shared_ptr<const bd::WaveView> view)
{
    view_ = std::move (view);
    spec_.repaint();
    time_.repaint();
}

juce::Colour LayerNoise::colour() const
{
    return colourOf (Setting::layer);
}

bool LayerNoise::whole() const
{
    return len_.plain() >= 0.5;
}

bool LayerNoise::offInMix() const
{
    return mixOn_.plain() < 0.5;
}

juce::Point<float> LayerNoise::nodePos() const
{
    const double x = xOfHz (freq_.plain());
    const double y = clampD (yOfDb (qToDb (q_.plain())), yOfDb (qToDb (kQHi)), yOfDb (qToDb (kQLo)));
    return { static_cast<float> (x), static_cast<float> (y) };
}

juce::Point<float> LayerNoise::endPos() const
{
    return { static_cast<float> (xOfHz (freqEnd_.plain())), static_cast<float> (kBase + 2.0) };
}

int LayerNoise::wordIndex() const
{
    const int t = juce::roundToInt (type_.plain());
    for (int i = 0; i < kWordCount; ++i)
    {
        const auto& w = kWords[i];
        if (t == w.type && std::abs (freq_.plain() - w.freq) < 0.5 && std::abs (freqEnd_.plain() - w.freqEnd) < 0.5
            && std::abs (sweep_.plain() - w.sweep) < 0.5 && std::abs (q_.plain() - w.q) < 0.005)
            return i;
    }
    return -1;
}

juce::String LayerNoise::nodeText() const
{
    const int t = std::clamp (juce::roundToInt (type_.plain()), 0, 2);
    return juce::String (kTypeNames[t]) + " " + PanelFilter::fmtHz (freq_.plain()) + kGap + "ring " + juce::String (q_.plain(), 1);
}

std::vector<juce::String> LayerNoise::texts() const
{
    std::vector<juce::String> t;
    for (const auto& w : kWords)
        t.push_back (w.name);
    for (const char* n : kTypeNames)
        t.push_back (n);
    t.push_back ("short");
    t.push_back ("whole");
    for (const char* s : { kBlurbDefault, kBlurbLp, kBlurbBp, kBlurbHp, kBlurbShort, kBlurbWhole, kWholeNote, kOffNote })
        t.push_back (s);
    t.push_back (nodeText());
    t.push_back ("sweeps to " + PanelFilter::fmtHz (freqEnd_.plain()));
    t.push_back ("attack " + num::msText (attack_.plain()));
    t.push_back ("hold " + num::msText (hold_.plain()));
    t.push_back ("decay " + num::msText (decay_.plain()));
    t.push_back ("sweep " + num::msText (sweep_.plain()));
    t.push_back (spec_.getTitle());
    t.push_back (time_.getTitle());
    return t;
}

void LayerNoise::onParam()
{
    const int t = std::clamp (juce::roundToInt (type_.plain()), 0, 2);
    const bool w = whole();
    for (int i = 0; i < 3; ++i)
        modes_.setOn (i, t == i);
    modes_.setOn (3, ! w);
    modes_.setOn (4, w);
    const int wi = wordIndex();
    for (int i = 0; i < kWordCount; ++i)
        words_.setOn (i, wi == i);
    spec_.repaint();
    time_.repaint();
}

// ---- gestures ---------------------------------------------------------------------------------------------------------------

void LayerNoise::pickWord (int i)
{
    const auto& w = word (i);
    ctx_.begin();
    putValue (type_, w.type);
    putValue (freq_, w.freq);
    putValue (freqEnd_, w.freqEnd);
    putValue (sweep_, w.sweep);
    putValue (q_, w.q);
    ctx_.end();
    onParam();
}

void LayerNoise::pickMode (int i)
{
    ctx_.begin();
    if (i < 3)
        putValue (type_, i);
    else
        putValue (len_, i == 4 ? 1.0 : 0.0);
    ctx_.end();
    onParam();
}

std::vector<PicHandle> LayerNoise::specHandles()
{
    const auto n = nodePos();
    const auto e = endPos();
    const bool off = offInMix();

    PicHandle node;   // the xy node: sideways = freq, up / down = q (freq end follows while the sweep is flat)
    node.id = kNodeId;
    node.kind = PicHandle::Kind::node;
    node.main = true;
    node.x = n.x;
    node.y = n.y;
    node.radius = 4.0f;
    node.axis = HandleArt::Axis::xy;
    node.off = off;
    node.colour = colour();
    node.start = [this, n] {
        tx_ = n.x;
        ty_ = n.y;
        together_ = std::abs (freqEnd_.plain() - freq_.plain()) < 1.0;
        held_[hF].grab();
        held_[hE].grab();
        held_[hQ].grab();
    };
    node.drag = [this] (const DragInfo& d) {
        tx_ = clampD (tx_ + d.dx, xOfHz (kFreqLo), xOfHz (kFreqHi));
        ty_ = clampD (ty_ + d.dy, yOfDb (qToDb (kQHi)), yOfDb (qToDb (kQLo)));
        const double f = jsRound (hzOfX (tx_));
        held_[hF].drive (f);
        held_[hQ].drive (jsRound (dbToQ (dbOfY (ty_)) * 100.0) / 100.0);
        if (together_)
            held_[hE].drive (f);
    };
    node.end = [this] (bool cancel) { finishDrag (held_, cancel); };
    node.dbl = [this] {
        freq_.reset();
        freqEnd_.reset();
        q_.reset();
    };
    node.key = [this] (int lr, int ud, bool fine) {
        if (ud != 0)
            putValue (q_, clampD (jsRound (q_.plain() * std::pow (2.0, ud * (fine ? 0.05 : 0.25)) * 100.0) / 100.0, kQLo, kQHi));
        if (lr != 0)
        {
            const bool flat = std::abs (freqEnd_.plain() - freq_.plain()) < 1.0;
            const double f = jsRound (clampD (freq_.plain() * std::pow (2.0, lr * (fine ? 0.05 : 0.25)), kFreqLo, kFreqHi));
            putValue (freq_, f);
            if (flat)
                putValue (freqEnd_, f);
        }
    };
    node.hint = [this] { return nodeText(); };

    PicHandle end;   // the end of the sweep, on the bottom axis: sideways only
    end.id = kEndId;
    end.kind = PicHandle::Kind::node;
    end.x = e.x;
    end.y = e.y;
    end.radius = 3.5f;
    end.axis = HandleArt::Axis::x;
    end.off = off;
    end.colour = colour();
    end.start = [this, e] {
        tx_ = e.x;
        held_[hE].grab();
    };
    end.drag = [this] (const DragInfo& d) {
        tx_ = clampD (tx_ + d.dx, xOfHz (kFreqLo), xOfHz (kFreqHi));
        double f = jsRound (hzOfX (tx_));
        if (std::abs (tx_ - xOfHz (freq_.plain())) < 7.0)
            f = freq_.plain();   // close to the node it snaps: no sweep
        held_[hE].drive (f);
    };
    end.end = [this] (bool cancel) { finishDrag (held_, cancel); };
    end.dbl = [this] { putValue (freqEnd_, freq_.plain()); };
    end.key = [this] (int lr, int, bool fine) {
        if (lr != 0)
            putValue (freqEnd_, jsRound (clampD (freqEnd_.plain() * std::pow (2.0, lr * (fine ? 0.05 : 0.25)), kFreqLo, kFreqHi)));
    };
    end.hint = [this] { return "sweeps to " + PanelFilter::fmtHz (freqEnd_.plain()); };

    return { node, end };
}

std::vector<PicHandle> LayerNoise::timeHandles()
{
    const double a = attack_.plain(), h = hold_.plain(), d = decay_.plain(), s = sweep_.plain();
    const bool off = offInMix();
    const float w = static_cast<float> (kWidth);
    const auto clampX = [w] (double x) { return static_cast<float> (clampD (x, 3.0, w - 3.0)); };
    const auto startAll = [this] {
        a0_ = attack_.plain();
        h0_ = hold_.plain();
        d0_ = decay_.plain();
        held_[hA].grab();
        held_[hH].grab();
        held_[hD].grab();
        held_[hS].grab();
    };
    // the keys: a step of 2^(+-0.2) of the value (2^(+-0.05) with Shift), one more millisecond from 0
    const auto keyOf = [] (ParamBinding& b, double lo, double hi) {
        return [&b, lo, hi] (int lr, int, bool fine) {
            if (lr == 0)
                return;
            const double v = b.plain();
            const double next = v <= 0.0 ? (lr > 0 ? 1.0 : 0.0) : v * std::pow (2.0, lr * (fine ? 0.05 : 0.2));
            putValue (b, clampD (jsRound (next * 10.0) / 10.0, lo, hi));
        };
    };

    std::vector<PicHandle> out;
    if (! whole())
    {
        PicHandle A;
        A.id = kAttackId;
        A.kind = PicHandle::Kind::node;
        A.main = true;
        A.x = clampX (xOfMs (a));
        A.y = static_cast<float> (kTT);
        A.radius = 3.0f;
        A.axis = HandleArt::Axis::x;
        A.off = off;
        A.colour = colour();
        A.start = [this, startAll] {
            startAll();
            tx_ = xOfMs (a0_);
        };
        A.drag = [this] (const DragInfo& di) {
            tx_ = clampD (tx_ + di.dx, 0.0, kWidth);
            held_[hA].drive (clampD (jsRound (msOfX (tx_) * 10.0) / 10.0, 0.1, 60.0));
        };
        A.end = [this] (bool cancel) { finishDrag (held_, cancel); };
        A.dbl = [this] { attack_.reset(); };
        A.key = keyOf (attack_, 0.1, 60.0);
        A.hint = [this] { return "attack " + num::msText (attack_.plain()); };
        out.push_back (A);

        PicHandle H;
        H.id = kHoldId;
        H.kind = PicHandle::Kind::node;
        H.x = clampX (xOfMs (a + h));
        H.y = static_cast<float> (kTT + 12.0);
        H.radius = 3.0f;
        H.axis = HandleArt::Axis::x;
        H.off = off;
        H.colour = colour();
        H.start = [this, startAll] {
            startAll();
            tx_ = xOfMs (a0_ + h0_);
        };
        H.drag = [this] (const DragInfo& di) {
            tx_ = clampD (tx_ + di.dx, 0.0, kWidth);
            held_[hH].drive (clampD (jsRound (msOfX (tx_) - a0_), 0.0, 200.0));
        };
        H.end = [this] (bool cancel) { finishDrag (held_, cancel); };
        H.dbl = [this] { hold_.reset(); };
        H.key = keyOf (hold_, 0.0, 200.0);
        H.hint = [this] { return "hold " + num::msText (hold_.plain()); };
        out.push_back (H);

        PicHandle D;
        D.id = kDecayId;
        D.kind = PicHandle::Kind::node;
        D.x = clampX (xOfMs (a + h + d));
        D.y = static_cast<float> (kTB - 4.0);
        D.radius = 3.0f;
        D.axis = HandleArt::Axis::x;
        D.off = off;
        D.colour = colour();
        D.start = [this, startAll] {
            startAll();
            tx_ = xOfMs (a0_ + h0_ + d0_);
        };
        D.drag = [this] (const DragInfo& di) {
            tx_ = clampD (tx_ + di.dx, 0.0, kWidth);
            held_[hD].drive (clampD (jsRound (msOfX (tx_) - a0_ - h0_), 2.0, 500.0));
        };
        D.end = [this] (bool cancel) { finishDrag (held_, cancel); };
        D.dbl = [this] { decay_.reset(); };
        D.key = keyOf (decay_, 2.0, 500.0);
        D.hint = [this] { return "decay " + num::msText (decay_.plain()); };
        out.push_back (D);
    }

    PicHandle S;   // the sweep line, sideways; stays in whole mode
    S.id = kSweepId;
    S.kind = PicHandle::Kind::vline;
    S.main = whole();
    S.x = static_cast<float> (xOfMs (s));
    S.a0 = static_cast<float> (kTT - 2.0);
    S.a1 = static_cast<float> (kTB);
    S.axis = HandleArt::Axis::x;
    S.off = off;
    S.colour = colour();
    S.start = [this, startAll] {
        startAll();
        tx_ = xOfMs (sweep_.plain());
    };
    S.drag = [this] (const DragInfo& di) {
        tx_ = clampD (tx_ + di.dx, 0.0, kWidth);
        held_[hS].drive (clampD (jsRound (msOfX (tx_)), 1.0, kSweepHi));
    };
    S.end = [this] (bool cancel) { finishDrag (held_, cancel); };
    S.dbl = [this] { sweep_.reset(); };
    S.key = keyOf (sweep_, 1.0, kSweepHi);
    S.hint = [this] { return "sweep " + num::msText (sweep_.plain()); };
    out.push_back (S);
    return out;
}

// ---- the pictures -------------------------------------------------------------------------------------------------------------

void LayerNoise::drawSpectrum (juce::Graphics& g, PicCanvas& canvas)
{
    const auto C = colour();
    const bool off = offInMix();
    const float w = static_cast<float> (kWidth), base = static_cast<float> (kBase);
    const int type = std::clamp (juce::roundToInt (type_.plain()), 0, 2);
    const double f0 = freq_.plain(), q = q_.plain();

    // the grid: decades with the 1 of each lighter, the labels, the dB lines
    spec::drawDecadeGrid (g, kAxes);
    g.setFont (mono (9.0f));
    spec::drawHzLabels (g, kAxes, grey::t3, kLabelBox);
    spec::drawDbRows (g, kAxes, { 12, 0, -12, -24, -36 }, { grey::axis, kLabelBox, -7.0f, 7.0f, 0.5f });
    g.setColour (grey::line2);
    draw::hline (g, 0.0f, w, static_cast<int> (jsRound (base)));

    const juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (0, 0, kWidth, static_cast<int> (base) + 1);
    auto X = [w] (int i) { return static_cast<float> (i) / 160.0f * w; };

    // the spectrum of the sound, grey (WaveView.specDb has its loudest place at -6 dB already)
    if (view_ != nullptr)
        spec::fillSoundArea (g, kAxes, spec::kPoints, [this] (int i) { return static_cast<double> (view_->specDb[static_cast<size_t> (i)]); },
                             juce::Colours::white, 0.09f);

    // the response, lifted so that its peak stands at the height of the ring
    const auto& hz = spec::pointHzTable();
    double raw[spec::kPoints], mx = -1e9;
    for (int i = 0; i < spec::kPoints; ++i)
    {
        raw[i] = responseDb (type, f0, q, hz[static_cast<size_t> (i)]);
        mx = std::max (mx, raw[i]);
    }
    const double pk = qToDb (q);
    float ys[spec::kPoints];
    for (int i = 0; i < spec::kPoints; ++i)
        ys[i] = std::min (base, static_cast<float> (yOfDb (raw[i] - mx + pk)));
    const juce::Path curve = draw::pathOf (spec::kPoints, [&] (int i) { return juce::Point<float> (X (i), ys[i]); });
    juce::Path fill;
    fill.startNewSubPath (0.0f, base);
    for (int i = 0; i < spec::kPoints; ++i)
        fill.lineTo (X (i), ys[i]);
    fill.lineTo (w, base);
    fill.closeSubPath();
    g.setColour (C.withAlpha (off ? 0.14f : 0.2f));
    g.fillPath (fill);
    if (off)
    {
        g.setColour (C.withAlpha (0.5f));
        g.strokePath (curve, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    else
    {
        const bool live = canvas.live();
        glow_.draw (g, curve, C, live ? kIconLiveRecipe : kIconRecipe, num::cacheKey ({ static_cast<double> (type), f0, q }), live ? 1 : 0);
    }

    // the sweep: a dashed arc from the node to the end mark, with an arrow
    const auto n = nodePos();
    const float ex = static_cast<float> (xOfHz (freqEnd_.plain()));
    const bool swept = std::abs (ex - n.x) > 4.0f;
    if (swept)
    {
        const auto light = mixWhite (C, 0.4f);
        const float cy = std::min (n.y, base - 6.0f) + 30.0f < base - 14.0f ? std::min (n.y, base) + 34.0f : base - 16.0f;
        juce::Path arc;
        arc.startNewSubPath (n.x, n.y + 6.0f);
        arc.quadraticTo ((n.x + ex) * 0.5f, cy, ex, base - 14.0f);
        const bool hot = canvas.hot (kEndId);
        g.setColour (light.withAlpha (hot ? 1.0f : 0.75f));
        draw::dashedStroke (g, arc, 1.0f, { 3.0f, 3.0f });
        juce::Path tri;
        tri.addTriangle (ex, base - 11.0f, ex - 4.0f, base - 17.0f, ex + 4.0f, base - 17.0f);
        g.fillPath (tri);
    }
    g.setColour (juce::Colour (0xff7d7d7d));
    if (swept)
        draw::label (g, num::hzText (freqEnd_.plain(), false), ex, base + 16.0f, juce::Justification::centred, kLabelBox);
    if (off)
    {
        g.setFont (mono (9.0f));
        g.drawText (kOffNote, juce::Rectangle<float> (6.0f, 6.0f, w - 12.0f, 12.0f), juce::Justification::centredLeft, false);
    }
}

void LayerNoise::drawTime (juce::Graphics& g, PicCanvas& canvas)
{
    const auto C = colour();
    const bool off = offInMix();
    const float w = static_cast<float> (kWidth), tt = static_cast<float> (kTT), tb = static_cast<float> (kTB);
    const double a = attack_.plain(), hd = hold_.plain(), d = decay_.plain(), s = sweep_.plain();
    const float xs = static_cast<float> (xOfMs (s));

    // the time axis: 0 10 50 100 200 500 ms, a hairline at the base
    g.setFont (mono (9.0f));
    for (int t : { 0, 10, 50, 100, 200, 500 })
    {
        const int x = static_cast<int> (jsRound (xOfMs (t)));
        g.setColour (grey::line3);
        draw::vline (g, x, tt, tb);
        g.setColour (grey::axis);
        const auto just = t == 0 ? juce::Justification::centredLeft : t == 500 ? juce::Justification::centredRight : juce::Justification::centred;
        draw::label (g, t == 500 ? juce::String ("500 ms") : juce::String (t), t == 0 ? 0.0f : t == 500 ? w : static_cast<float> (x), tb + 6.0f,
                     just, kLabelBox);
    }
    g.setColour (grey::line2);
    draw::hline (g, 0.0f, w, static_cast<int> (tb));

    // the burst as it sounds: min / max per column of the noise stem on the square-root axis, the first `sweep` ms in the
    // colour of the start frequency fading to the colour of the end frequency
    const juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (0, 0, kWidth, kTimeH);
    if (view_ != nullptr)
    {
        const auto& st = view_->stems[static_cast<size_t> (bd::WaveView::noise)];
        const size_t n = std::min (st.topMs.size(), st.botMs.size());
        if (n > 0)
        {
            float pk = 1e-9f;
            for (size_t i = 0; i < std::min<size_t> (n, 200); ++i)
                pk = std::max ({ pk, std::abs (st.topMs[i]), std::abs (st.botMs[i]) });
            const auto c1 = freqColour (freq_.plain()), c2 = freqColour (freqEnd_.plain());
            const float mid = (tt + tb) * 0.5f + 2.0f, amp = (tb - tt) * 0.5f - 2.0f;
            for (int x = 0; x < kWidth; ++x)
            {
                const size_t i0 = static_cast<size_t> (std::floor (msOfX (x))), i1 = std::max (i0 + 1, static_cast<size_t> (std::floor (msOfX (x + 1))));
                float hi = 0.0f, lo = 0.0f;
                for (size_t i = i0; i < std::min (n, i1); ++i)
                {
                    hi = std::max (hi, st.topMs[i]);
                    lo = std::min (lo, st.botMs[i]);
                }
                hi = std::min (1.4f, hi / pk);
                lo = std::max (-1.4f, lo / pk);
                const float u = static_cast<float> (x) <= xs ? std::min (1.0f, static_cast<float> (x) / std::max (xs, 8.0f)) : 1.0f;
                g.setColour (c1.interpolatedWith (c2, u).withAlpha (off ? 0.45f : 0.9f));
                g.fillRect (static_cast<float> (x), mid - hi * amp, 1.0f, std::max (1.0f, (hi - lo) * amp));
            }
        }
    }

    if (! whole())
    {
        // the envelope of the short burst: a rise, the hold, a fall (6.9 time constants at the decay time)
        juce::Path env;
        for (int x = 0; x <= kWidth; x += 2)
        {
            const double t = msOfX (x);
            const double v = t < a ? (a > 0.0 ? t / a : 1.0) : t < a + hd ? 1.0 : std::exp (-6.9 * (t - a - hd) / std::max (d, 0.001));
            const float y = tb - static_cast<float> (v) * (tb - tt - 2.0f);
            if (x == 0)
                env.startNewSubPath (0.0f, y);
            else
                env.lineTo (static_cast<float> (x), y);
        }
        g.setColour (mixWhite (C, 0.2f).withAlpha (off ? 0.2f : canvas.live() ? 0.8f : 0.45f));
        g.strokePath (env, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    else
    {
        g.setColour (mixWhite (C, 0.3f));
        g.drawText (kWholeNote, juce::Rectangle<float> (w - 262.0f, tb - 12.0f, 260.0f, 12.0f), juce::Justification::centredRight, false);
    }

    // the label of the sweep line
    const bool hot = canvas.hot (kSweepId);
    g.setColour (hot ? grey::t1 : juce::Colour (0xff7d7d7d));
    const bool right = xs > w - 70.0f;
    const juce::String txt = "sweep " + num::msText (s);
    g.drawText (txt, juce::Rectangle<float> (right ? xs - 8.0f - 110.0f : xs + 8.0f, tt - 2.0f, 110.0f, 12.0f),
                right ? juce::Justification::centredRight : juce::Justification::centredLeft, false);
}

} // namespace bd::plugin::ui
