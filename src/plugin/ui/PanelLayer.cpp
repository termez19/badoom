#include "plugin/ui/PanelLayer.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "plugin/PluginProcessor.h"
#include "plugin/ui/DrawUtil.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/PanelFilter.h"
#include "plugin/ui/SpecFrame.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiNum.h"

namespace bd::plugin::ui
{

namespace
{
    constexpr const char* kGap = "   ";

    // ---- the texts (all lower case; units as they are) ----
    constexpr const char* kTickHint = "hump: tone, hiss  spike: pitch, blip  nodes: low, high cut";
    constexpr const char* kOffNote = "off in mix: tap the dot above to hear it";
    constexpr const char* kLowOff = "low cut off";
    constexpr const char* kHighOff = "high cut off";
    constexpr const char* kGhost = "ghost: the body";
    constexpr const char* kDropHint = "drop the .wav here: it becomes the sample";
    constexpr const char* kCustom = "custom";

    constexpr LayerTick::Word kWords[LayerTick::kWordCount] = {
        { "thin",  0.2, 0.9, 3.0,  6000.0, 2500.0 },
        { "knock", 0.3, 0.8, 8.0,  1500.0, 700.0 },
        { "snap",  0.9, 0.2, 5.0,  4000.0, 1500.0 },
        { "beep",  0.0, 1.0, 15.0, 3000.0, 1000.0 },
    };

    // the glyphs of the page (part6.html TABG, the custom word), in the 28 x 15 box
    constexpr const char* kTabGlyph[3] = {
        "M1 12H11L12.5 2L14 12H27",
        "M3 7V7.6M6 4.5V9.5M9 2.5V11.5M12 5.5V8.5M15 1V14M18 4V10M21 3V11M24 5.5V8.5",
        "M1 7L3 4L4.5 10L6 2L8 12L9.5 5L11.5 9L13 6L15 8L17 6.5L19 7.5L22 7L27 7",
    };
    constexpr const char* kTabName[3] = { "tick", "sample", "noise" };
    constexpr const char* kCustomGlyph = "M2 11H8L10 6L13 9L16 4L19 10H26";
    constexpr const char* kOnIds[3] = { "mixHitOn", "mixSampleOn", "mixNoiseOn" };
    constexpr const char* kDbIds[3] = { "mixHitDb", "mixSampleDb", "mixNoiseDb" };
    constexpr int kTabGlyphX = 4, kTabNameX = 38;

    // the label box of this panel: 110 x 12 px, centred on yMid
    constexpr draw::LabelBox kLabelBox { 110.0f, 12.0f, 6.0f };

    void label (juce::Graphics& g, const juce::String& s, float x, float yMid, juce::Justification j)
    {
        draw::label (g, s, x, yMid, j, kLabelBox);
    }

    using draw::hline;
    using draw::vline;

    // the frame of the spectrum picture: the same numbers as LayerNoise::xOfHz / yOfDb
    spec::Axes specAxes()
    {
        return { 0.0, LayerNoise::kTop, static_cast<double> (LayerTick::kWidth), LayerTick::kBase, LayerNoise::kTopDb,
                 LayerNoise::kBotDb };
    }

    // The silhouette of a tick word in the 28 x 15 box (part6.html tickSil): the hump of the hiss and the spike of the blip.
    juce::Path wordPath (const LayerTick::Word& w)
    {
        constexpr int n = 40;
        constexpr double W = 28.0, H = 15.0;
        juce::Path p = draw::pathOf (n + 1, [&] (int i) {
            const double fr = 20.0 * std::pow (1000.0, i / static_cast<double> (n));
            const double v = LayerTick::responseDb (w.tone, fr) + 20.0 * std::log10 (0.05 + w.noise);
            const float x = static_cast<float> (1.0 + i / static_cast<double> (n) * (W - 2.0));
            const float y = static_cast<float> (clampD (H - 1.0 - (v + 36.0) / 36.0 * (H - 4.0), 2.0, H - 1.0));
            return juce::Point<float> (x, y);
        });
        const float sx = static_cast<float> (1.0 + std::log (w.pitch / 20.0) / std::log (1000.0) * (W - 2.0));
        p.startNewSubPath (sx, static_cast<float> (H - 1.0));
        p.lineTo (sx, static_cast<float> (clampD (H - 1.0 - w.blip * (H - 3.0), 2.0, H - 1.0)));
        return p;
    }

    double plainOf (Processor& proc, const char* id)
    {
        if (auto* p = proc.apvts.getParameter (id))
            return static_cast<double> (p->convertFrom0to1 (p->getValue()));
        return 0.0;
    }

    float pipCentre (int tab, const juce::Rectangle<int>& cell)
    {
        const auto nameW = juce::GlyphArrangement::getStringWidth (mono (11.0f), kTabName[tab]);
        return static_cast<float> (cell.getX() + kTabNameX) + nameW + 12.0f;
    }
}

// ================================================================ LayerTick =====================================================

const LayerTick::Word& LayerTick::word (int i) noexcept
{
    return kWords[std::clamp (i, 0, kWordCount - 1)];
}

double LayerTick::dbOf (double v) noexcept { return v <= 0.005 ? -48.0 : -36.0 + 36.0 * std::sqrt (std::min (v, 1.0)); }

double LayerTick::vOf (double db) noexcept
{
    if (db <= -36.0)
        return 0.0;
    const double u = (db + 36.0) / 36.0;
    return clampD (u * u, 0.0, 1.0);
}

double LayerTick::xOfMs (double ms) noexcept { return ms / kAxisMs * kWidth; }
double LayerTick::msOfX (double x) noexcept { return x / kWidth * kAxisMs; }

double LayerTick::responseDb (double tone, double f) noexcept { return LayerNoise::responseDb (1, tone, 0.9, f); }

bool LayerTick::matches (const Word& w, double noise, double blip, double decay, double tone, double pitch) noexcept
{
    return std::abs (w.noise - noise) < 0.005 && std::abs (w.blip - blip) < 0.005 && std::abs (w.decay - decay) < 0.05
           && std::abs (w.tone - tone) < 0.5 && std::abs (w.pitch - pitch) < 0.5;
}

LayerTick::LayerTick (UiContext& ctx)
    : ctx_ (ctx),
      noise_ (ctx.proc, "clickNoise", [this] { onParam(); }),
      blip_ (ctx.proc, "clickBlip", [this] { onParam(); }),
      decay_ (ctx.proc, "clickDecay", [this] { onParam(); }),
      tone_ (ctx.proc, "clickTone", [this] { onParam(); }),
      pitch_ (ctx.proc, "clickPitch", [this] { onParam(); }),
      offset_ (ctx.proc, "hitOffset", [this] { onParam(); }),
      hp_ (ctx.proc, "hitHp", [this] { onParam(); }),
      lp_ (ctx.proc, "hitLp", [this] { onParam(); }),
      mixOn_ (ctx.proc, "mixHitOn", [this] { onParam(); }),
      spec_ (ctx, kWidth, kSpecH),
      time_ (ctx, kWidth, kTimeH)
{
    held_[hNoise].b = &noise_;
    held_[hBlip].b = &blip_;
    held_[hTone].b = &tone_;
    held_[hPitch].b = &pitch_;
    held_[hOffset].b = &offset_;
    held_[hDecay].b = &decay_;
    held_[hHp].b = &hp_;
    held_[hLp].b = &lp_;

    addAndMakeVisible (words_);
    addAndMakeVisible (spec_);
    addAndMakeVisible (time_);

    std::vector<juce::String> names;
    std::vector<juce::Path> glyphs;
    for (const auto& w : kWords)
    {
        names.push_back (w.name);
        glyphs.push_back (wordPath (w));
    }
    names.push_back (kCustom);
    glyphs.push_back (draw::cachedSvgPath (kCustomGlyph));
    words_.setOptions (std::move (names), std::move (glyphs), colour());
    words_.onSelect = [this] (int i) {
        if (i >= 0 && i < kWordCount)   // the last cell only says "none of the words": nothing to set
            pickWord (i);
    };

    spec_.setTitle ("tick spectrum. nodes: the hump = tone and hiss, the spike = pitch and blip, the two cuts");
    time_.setTitle ("tick in time. handles: where it starts and its decay");
    spec_.setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    time_.setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    spec_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { drawSpectrum (g, c); };
    spec_.handles = [this] { return specHandles(); };
    time_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { drawTime (g, c); };
    time_.handles = [this] { return timeHandles(); };

    setSize (kWidth, contentHeight());
    onParam();
}

LayerTick::~LayerTick() = default;

void LayerTick::resized()
{
    words_.setBounds (0, kWordsY, kWidth, kWordsH);
    spec_.setBounds (0, kSpecY, kWidth, kSpecH);
    time_.setBounds (0, kTimeY, kWidth, kTimeH);
}

void LayerTick::paint (juce::Graphics& g)
{
    g.setFont (mono (10.0f));
    g.setColour (grey::t3);
    g.drawText (hintText(), juce::Rectangle<int> (0, kLineY, kWidth, kLineH), juce::Justification::centredLeft, true);
}

void LayerTick::setView (std::shared_ptr<const bd::WaveView> view)
{
    view_ = std::move (view);
    spec_.repaint();
    time_.repaint();
}

void LayerTick::refresh() { onParam(); }

juce::Colour LayerTick::colour() const { return MixStrip::laneColour (MixStrip::Lane::tick); }

bool LayerTick::offInMix() const { return mixOn_.plain() < 0.5; }
double LayerTick::hiss() const { return noise_.plain(); }
double LayerTick::blip() const { return blip_.plain(); }
double LayerTick::decayMs() const { return decay_.plain(); }
double LayerTick::toneHz() const { return tone_.plain(); }
double LayerTick::pitchHz() const { return pitch_.plain(); }
double LayerTick::offsetMs() const { return offset_.plain(); }
double LayerTick::lowCutHz() const { return hp_.plain(); }
double LayerTick::highCutHz() const { return lp_.plain(); }
bool LayerTick::lowCutOn() const { return lowCutHz() > 20.5; }
bool LayerTick::highCutOn() const { return highCutHz() < 19999.5; }

int LayerTick::wordIndex() const
{
    for (int i = 0; i < kWordCount; ++i)
        if (matches (kWords[i], hiss(), blip(), decayMs(), toneHz(), pitchHz()))
            return i;
    return kWordCount;
}

juce::Point<float> LayerTick::tonePos() const
{
    const double y = std::min (LayerNoise::yOfDb (dbOf (hiss())), LayerNoise::yOfDb (-36.0) + 10.0);
    return { static_cast<float> (LayerNoise::xOfHz (toneHz())), static_cast<float> (y) };
}

juce::Point<float> LayerTick::pitchPos() const
{
    const double y = std::min (LayerNoise::yOfDb (dbOf (blip())), LayerNoise::yOfDb (-36.0) + 10.0);
    return { static_cast<float> (LayerNoise::xOfHz (pitchHz())), static_cast<float> (y) };
}

juce::String LayerTick::hintText() const { return kTickHint; }

std::vector<juce::String> LayerTick::fixedTexts()
{
    std::vector<juce::String> t { kTickHint, kOffNote, kLowOff, kHighOff, kGhost, kCustom, "tone", "hiss", "pitch", "blip",
                                  "starts at", "decay", "low cut", "high cut", "60 ms" };
    for (const auto& w : kWords)
        t.emplace_back (w.name);
    return t;
}

void LayerTick::onParam()
{
    const int wi = wordIndex();
    for (int i = 0; i <= kWordCount; ++i)
        words_.setOn (i, wi == i);
    spec_.repaint();
    time_.repaint();
}

// ---- gestures -----------------------------------------------------------------------------------------------------------------

void LayerTick::pickWord (int i)
{
    const auto& w = word (i);
    ctx_.begin();
    putValue (noise_, w.noise);
    putValue (blip_, w.blip);
    putValue (decay_, w.decay);
    putValue (tone_, w.tone);
    putValue (pitch_, w.pitch);
    ctx_.end();
    onParam();
}

PicHandle LayerTick::cutHandle (int id)
{
    const bool low = id == kLowCutId;
    const bool on = low ? lowCutOn() : highCutOn();
    const int which = low ? hHp : hLp;
    const double w = kWidth;

    PicHandle h;
    h.id = id;
    h.kind = PicHandle::Kind::node;
    h.x = on ? static_cast<float> (LayerNoise::xOfHz (low ? lowCutHz() : highCutHz())) : (low ? 5.0f : static_cast<float> (w) - 5.0f);
    h.y = static_cast<float> (LayerNoise::yOfDb (on ? -3.0 : 0.0));
    h.off = ! on || offInMix();
    h.colour = colourOf (Setting::filter);
    h.radius = 3.5f;
    h.axis = HandleArt::Axis::x;
    h.start = [this, which, low, on, w] {
        tx_ = on ? LayerNoise::xOfHz (low ? lowCutHz() : highCutHz()) : (low ? 5.0 : w - 5.0);
        held_[which].grab();
    };
    h.drag = [this, which, low, w] (const DragInfo& d) {
        tx_ = low ? clampD (tx_ + d.dx, 0.0, LayerNoise::xOfHz (5000.0)) : clampD (tx_ + d.dx, LayerNoise::xOfHz (200.0), w);
        held_[which].drive (low ? LayerSample::lowCutOfX (tx_) : LayerSample::highCutOfX (tx_));
    };
    h.end = [this] (bool cancel) { finishDrag (held_, cancel); };
    h.dbl = [this, which, low, on] { putValue (*held_[which].b, low ? (on ? 20.0 : 120.0) : (on ? 20000.0 : 8000.0)); };
    h.key = [this, which, low, on, w] (int lr, int, bool shift) {
        if (lr == 0)
            return;
        const double x0 = on ? LayerNoise::xOfHz (low ? lowCutHz() : highCutHz()) : (low ? 5.0 : w - 5.0);
        const double step = lr * (shift ? 1.6 : 8.0);
        const double x = low ? clampD (x0 + step, 0.0, LayerNoise::xOfHz (5000.0)) : clampD (x0 + step, LayerNoise::xOfHz (200.0), w);
        putValue (*held_[which].b, low ? LayerSample::lowCutOfX (x) : LayerSample::highCutOfX (x));
    };
    h.hint = [this, low] {
        if (low)
            return lowCutOn() ? "low cut " + PanelFilter::fmtHz (lowCutHz()) : juce::String (kLowOff);
        return highCutOn() ? "high cut " + PanelFilter::fmtHz (highCutHz()) : juce::String (kHighOff);
    };
    return h;
}

std::vector<PicHandle> LayerTick::specHandles()
{
    const bool off = offInMix();
    const double yLo = LayerNoise::yOfDb (0.0), yHi = LayerNoise::yOfDb (-36.0) + 10.0;

    // The two xy nodes: sideways = a frequency, up / down = a level.
    const auto node = [&] (int id, bool main, juce::Point<float> pos, int hx, int hy, double lo, double hi, juce::Colour c) {
        PicHandle h;
        h.id = id;
        h.kind = PicHandle::Kind::node;
        h.main = main;
        h.x = pos.x;
        h.y = pos.y;
        h.radius = 4.0f;
        h.axis = HandleArt::Axis::xy;
        h.off = off;
        h.colour = c;
        h.start = [this, pos, hx, hy] {
            tx_ = pos.x;
            ty_ = pos.y;
            held_[hx].grab();
            held_[hy].grab();
        };
        h.drag = [this, hx, hy, lo, hi, yLo, yHi] (const DragInfo& d) {
            tx_ = clampD (tx_ + d.dx, LayerNoise::xOfHz (lo), LayerNoise::xOfHz (hi));
            ty_ = clampD (ty_ + d.dy, yLo, yHi);
            held_[hx].drive (jsRound (LayerNoise::hzOfX (tx_)));
            held_[hy].drive (jsRound (vOf (LayerNoise::dbOfY (ty_)) * 100.0) / 100.0);
        };
        h.end = [this] (bool cancel) { finishDrag (held_, cancel); };
        h.dbl = [this, hx, hy] {
            held_[hx].b->reset();
            held_[hy].b->reset();
        };
        h.key = [this, hx, hy, lo, hi] (int lr, int ud, bool fine) {
            if (ud != 0)
                putValue (*held_[hy].b, clampD (jsRound ((held_[hy].b->plain() + ud * (fine ? 0.01 : 0.05)) * 100.0) / 100.0, 0.0, 1.0));
            if (lr != 0)
                putValue (*held_[hx].b, jsRound (clampD (held_[hx].b->plain() * std::pow (2.0, lr * (fine ? 0.05 : 0.2)), lo, hi)));
        };
        return h;
    };

    auto tone = node (kToneId, true, tonePos(), hTone, hNoise, kToneLo, kToneHi, colour());
    tone.hint = [this] { return "tone " + PanelFilter::fmtHz (toneHz()) + kGap + "hiss " + juce::String (juce::roundToInt (hiss() * 100.0)); };
    auto pitch = node (kPitchId, false, pitchPos(), hPitch, hBlip, kPitchLo, kPitchHi, mixWhite (colourOf (Hue::layer), 0.75f));
    pitch.hint = [this] { return "pitch " + PanelFilter::fmtHz (pitchHz()) + kGap + "blip " + juce::String (juce::roundToInt (blip() * 100.0)); };

    return { tone, pitch, cutHandle (kLowCutId), cutHandle (kHighCutId) };
}

std::vector<PicHandle> LayerTick::timeHandles()
{
    const bool off = offInMix();
    const float w = static_cast<float> (kWidth);
    const float mid = static_cast<float> ((kTT + kTB) * 0.5);
    const double xo = xOfMs (offsetMs()), xe = xOfMs (offsetMs() + decayMs());

    PicHandle O;   // where the click starts: sideways, 0 .. 20 ms
    O.id = kOffsetId;
    O.kind = PicHandle::Kind::node;
    O.main = true;
    O.x = static_cast<float> (xo);
    O.y = mid;
    O.radius = 3.5f;
    O.axis = HandleArt::Axis::x;
    O.off = off;
    O.colour = colour();
    O.start = [this, xo] {
        tx_ = xo;
        held_[hOffset].grab();
    };
    O.drag = [this] (const DragInfo& d) {
        tx_ = clampD (tx_ + d.dx, 0.0, xOfMs (kMaxOffsetMs));
        held_[hOffset].drive (jsRound (msOfX (tx_) * 10.0) / 10.0);
    };
    O.end = [this] (bool cancel) { finishDrag (held_, cancel); };
    O.dbl = [this] { offset_.reset(); };
    O.key = [this] (int lr, int, bool fine) {   // the arrows: 0.5 ms, Shift 0.1 ms
        if (lr != 0)
            putValue (offset_, clampD (jsRound ((offsetMs() + lr * (fine ? 0.1 : 0.5)) * 10.0) / 10.0, 0.0, kMaxOffsetMs));
    };
    O.hint = [this] { return "starts at " + num::msText (offsetMs()); };

    PicHandle D;   // where it ends: sideways, the decay 0.5 .. 60 ms
    D.id = kDecayId;
    D.kind = PicHandle::Kind::node;
    D.x = static_cast<float> (clampD (xe, 8.0, w - 4.0));
    D.y = static_cast<float> (kTB - 3.0);
    D.radius = 3.5f;
    D.axis = HandleArt::Axis::x;
    D.off = off;
    D.colour = colour();
    D.start = [this, xe] {
        tx_ = xe;
        held_[hDecay].grab();
    };
    D.drag = [this] (const DragInfo& d) {
        tx_ = clampD (tx_ + d.dx, xOfMs (offsetMs() + kDecayLo), static_cast<double> (kWidth));
        held_[hDecay].drive (clampD (jsRound ((msOfX (tx_) - offsetMs()) * 10.0) / 10.0, kDecayLo, kDecayHi));
    };
    D.end = [this] (bool cancel) { finishDrag (held_, cancel); };
    D.dbl = [this] { decay_.reset(); };
    D.key = [this] (int lr, int, bool fine) {
        if (lr != 0)
            putValue (decay_, clampD (jsRound (decayMs() * std::pow (2.0, lr * (fine ? 0.05 : 0.2)) * 10.0) / 10.0, kDecayLo, kDecayHi));
    };
    D.hint = [this] { return "decay " + num::msText (decayMs()); };
    return { O, D };
}

// ---- the pictures -----------------------------------------------------------------------------------------------------------

// Point i of the 161 on the picture's width.
static float specX (int i) { return static_cast<float> (i) / 160.0f * static_cast<float> (LayerTick::kWidth); }

void LayerTick::drawSpectrum (juce::Graphics& g, PicCanvas& canvas)
{
    const float base = static_cast<float> (kBase);
    drawSpecFrame (g);

    const juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (0, 0, kWidth, static_cast<int> (base) + 1);
    drawSpecHump (g, canvas);
    drawSpecSpike (g);
    drawSpecCuts (g);

    if (offInMix())
    {
        g.setFont (mono (9.0f));
        g.setColour (grey::t2);
        g.drawText (kOffNote, juce::Rectangle<float> (6.0f, 6.0f, static_cast<float> (kWidth) - 12.0f, 12.0f), juce::Justification::centredLeft,
                    false);
    }
}

// the grid: decades with the 1 of each lighter, the labels, the dB lines, the hairline at the base
void LayerTick::drawSpecFrame (juce::Graphics& g)
{
    const spec::Axes axes = specAxes();
    spec::drawDecadeGrid (g, axes);
    g.setFont (mono (9.0f));
    spec::drawHzLabels (g, axes, grey::t3, kLabelBox);
    spec::drawDbRows (g, axes, { 12, 0, -12, -24, -36 }, { grey::axis, kLabelBox, -7.0f, 7.0f, 0.5f });
    g.setColour (grey::line2);
    hline (g, 0.0f, static_cast<float> (kWidth), static_cast<int> (jsRound (kBase)));
}

// the grey spectrum of the sound, then the hump (the band of the hiss, its top at the height of the node) before and after the cuts
void LayerTick::drawSpecHump (juce::Graphics& g, PicCanvas& canvas)
{
    const auto C = colour();
    const bool off = offInMix();
    const float base = static_cast<float> (kBase);
    const double tone = toneHz(), hp = lowCutHz(), lp = highCutHz();
    const spec::Axes axes = specAxes();

    // WaveView.specDb has its loudest place at -6 dB already
    if (view_ != nullptr)
        spec::fillSoundArea (g, axes, spec::kPoints, [this] (int i) { return static_cast<double> (view_->specDb[static_cast<size_t> (i)]); },
                             juce::Colours::white, 0.09f);

    const double pk = dbOf (hiss());
    const auto& hz = spec::pointHzTable();
    std::array<double, spec::kPoints> rawDb, cutDb;
    for (int i = 0; i < spec::kPoints; ++i)
    {
        const double f = hz[static_cast<size_t> (i)];
        rawDb[static_cast<size_t> (i)] = responseDb (tone, f) + pk;
        cutDb[static_cast<size_t> (i)] = rawDb[static_cast<size_t> (i)] + LayerSample::cutDb (hp, lp, f);
    }
    const auto rawAt = [&] (int i) { return rawDb[static_cast<size_t> (i)]; };
    const auto cutAt = [&] (int i) { return cutDb[static_cast<size_t> (i)]; };
    const juce::Path curve = draw::pathOf (spec::kPoints, [&] (int i) {
        return juce::Point<float> (specX (i), std::min (base, static_cast<float> (axes.yOfDb (cutAt (i)))));
    });
    spec::fillSoundArea (g, axes, spec::kPoints, rawAt, juce::Colours::white, 0.07f);
    spec::fillSoundArea (g, axes, spec::kPoints, cutAt, C, off ? 0.14f : 0.24f);
    if (off)
    {
        g.setColour (C.withAlpha (0.5f));
        g.strokePath (curve, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    else
    {
        const bool live = canvas.live();
        glow_.draw (g, curve, C, live ? kIconLiveRecipe : kIconRecipe, num::cacheKey ({ tone, hiss(), hp, lp }), live ? 1 : 0);
    }
}

// the spike: the sine of the blip, a line standing on its pitch; the cuts shorten it
void LayerTick::drawSpecSpike (juce::Graphics& g)
{
    const bool off = offInMix();
    const float base = static_cast<float> (kBase);
    const double hp = lowCutHz(), lp = highCutHz();
    const auto pn = pitchPos();
    const double cutG = std::pow (10.0, LayerSample::cutDb (hp, lp, pitchHz()) / 20.0);
    const float sy2 = base - (base - pn.y) * static_cast<float> (std::min (1.0, cutG));
    const auto SC = mixWhite (colourOf (Hue::layer), 0.75f);
    juce::Path spike;
    spike.startNewSubPath (pn.x, base);
    spike.lineTo (pn.x, sy2);
    if (! off)
    {
        g.setColour (SC.withAlpha (0.22f));
        g.strokePath (spike, juce::PathStrokeType (5.0f));
    }
    g.setColour (SC.withAlpha (off ? 0.5f : 1.0f));
    g.strokePath (spike, juce::PathStrokeType (1.6f));
}

// the cut curve: the filter colour when a cut is on, else a quiet line at 0 dB; the lines from the nodes down to the axis
void LayerTick::drawSpecCuts (juce::Graphics& g)
{
    const bool off = offInMix();
    const float base = static_cast<float> (kBase);
    const double hp = lowCutHz(), lp = highCutHz();
    const auto& hz = spec::pointHzTable();
    const juce::Path cutPath = draw::pathOf (spec::kPoints, [&] (int i) {
        const double db = LayerSample::cutDb (hp, lp, hz[static_cast<size_t> (i)]);
        return juce::Point<float> (specX (i), std::min (base + 6.0f, static_cast<float> (LayerNoise::yOfDb (db))));
    });
    const auto cc = colourOf (Setting::filter);
    g.setColour (lowCutOn() || highCutOn() ? cc.withAlpha (off ? 0.4f : 0.9f) : juce::Colour (0xff3a3a3a));
    g.strokePath (cutPath, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (cc.withAlpha (0.3f));
    if (lowCutOn())
        vline (g, static_cast<int> (jsRound (LayerNoise::xOfHz (hp))), static_cast<float> (LayerNoise::yOfDb (-3.0)), base);
    if (highCutOn())
        vline (g, static_cast<int> (jsRound (LayerNoise::xOfHz (lp))), static_cast<float> (LayerNoise::yOfDb (-3.0)), base);
}

void LayerTick::drawTime (juce::Graphics& g, PicCanvas& canvas)
{
    drawTimeAxis (g);

    const juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (0, 0, kWidth, kTimeH);
    const bool haveBody = view_ != nullptr && ! view_->stems[bd::WaveView::body].topMs.empty();
    if (haveBody)
        drawTimeGhost (g);
    drawTimeClick (g, canvas);
    if (haveBody)
    {
        const float w = static_cast<float> (kWidth), tt = static_cast<float> (kTT);
        g.setFont (mono (9.0f));
        g.setColour (grey::t3);
        g.drawText (kGhost, juce::Rectangle<float> (w - 112.0f, tt - 6.0f, 110.0f, 12.0f), juce::Justification::centredRight, false);
        g.setColour (colourOf (Hue::wave).withAlpha (0.5f));
        g.fillRect (w - 128.0f, tt + 1.0f, 10.0f, 2.0f);
    }
}

// the time axis: 0 10 .. 60 ms, a hairline at the base
void LayerTick::drawTimeAxis (juce::Graphics& g)
{
    const float w = static_cast<float> (kWidth), tt = static_cast<float> (kTT), tb = static_cast<float> (kTB);
    g.setFont (mono (9.0f));
    for (int t = 0; t <= 60; t += 10)
    {
        const int x = static_cast<int> (jsRound (xOfMs (t)));
        g.setColour (grey::line3);
        vline (g, x, tt, tb);
        g.setColour (grey::axis);
        const auto just = t == 0 ? juce::Justification::centredLeft : t == 60 ? juce::Justification::centredRight : juce::Justification::centred;
        label (g, t == 60 ? juce::String ("60 ms") : juce::String (t), t == 0 ? 0.0f : t == 60 ? w : static_cast<float> (x), tb + 11.0f, just);
    }
    g.setColour (grey::line2);
    hline (g, 0.0f, w, static_cast<int> (tb) + 1);
}

// a stem of the view at t ms (one value per ms, joined)
double LayerTick::stemAt (bd::WaveView::Lane lane, double t, bool topSide) const
{
    const auto& s = view_->stems[static_cast<size_t> (lane)];
    const auto& v = topSide ? s.topMs : s.botMs;
    if (v.empty())
        return 0.0;
    const double p = std::max (0.0, t);
    const size_t i = std::min (v.size() - 1, static_cast<size_t> (std::floor (p)));
    const size_t j = std::min (v.size() - 1, i + 1);
    const double f = p - std::floor (p);
    return static_cast<double> (v[i]) + (static_cast<double> (v[j]) - static_cast<double> (v[i])) * f;
}

// a pale ghost of the first ms of the body
void LayerTick::drawTimeGhost (juce::Graphics& g)
{
    const float tt = static_cast<float> (kTT), tb = static_cast<float> (kTB);
    const float mid = (tt + tb) * 0.5f + 2.0f, amp = (tb - tt) * 0.5f - 2.0f;
    const auto side = [&] (bool topSide) {
        return draw::pathOf (kWidth / 2 + 1, [&] (int i) {
            const double t = msOfX (2 * i);
            const float y = mid - static_cast<float> (clampD (stemAt (bd::WaveView::body, t, topSide), -1.2, 1.2)) * amp * 0.8f;
            return juce::Point<float> (static_cast<float> (2 * i), y);
        });
    };
    g.setColour (colourOf (Hue::wave).withAlpha (0.28f));
    g.strokePath (side (true), juce::PathStrokeType (1.0f));
    g.strokePath (side (false), juce::PathStrokeType (1.0f));
}

// the click as it sounds: the stem of the tick lane, scaled to its peak; without one, the shape the parameters ask for; then
// the envelope the decay asks for, a thin line over it
void LayerTick::drawTimeClick (juce::Graphics& g, PicCanvas& canvas)
{
    const auto C = colour();
    const bool off = offInMix();
    const float tt = static_cast<float> (kTT), tb = static_cast<float> (kTB);
    const float mid = (tt + tb) * 0.5f + 2.0f, amp = (tb - tt) * 0.5f - 2.0f;
    const double o = offsetMs(), d = decayMs();
    constexpr int kNx = kWidth / 2 + 1; // points of the outline, every 2 px

    const auto envAt = [&] (double t) { return t < o ? 0.0 : std::exp (-6.9 * (t - o) / std::max (d, 0.001)); };
    const bool haveTick = view_ != nullptr && ! view_->stems[bd::WaveView::tick].topMs.empty();
    juce::Path shape;
    if (haveTick)
    {
        double pk = 1e-9;
        const auto& s = view_->stems[bd::WaveView::tick];
        const size_t n = std::min<size_t> (std::min (s.topMs.size(), s.botMs.size()), 60);
        for (size_t i = 0; i < n; ++i)
            pk = std::max ({ pk, static_cast<double> (std::abs (s.topMs[i])), static_cast<double> (std::abs (s.botMs[i])) });
        shape = draw::pathOf (kNx, [&] (int i) {
            return juce::Point<float> (static_cast<float> (2 * i),
                                       mid - static_cast<float> (clampD (stemAt (bd::WaveView::tick, msOfX (2 * i), true) / pk, -1.4, 1.4)) * amp);
        });
        for (int x = kWidth; x >= 0; x -= 2)
            shape.lineTo (static_cast<float> (x), mid - static_cast<float> (clampD (stemAt (bd::WaveView::tick, msOfX (x), false) / pk, -1.4, 1.4)) * amp);
    }
    else
    {
        shape = draw::pathOf (kNx, [&] (int i) { return juce::Point<float> (static_cast<float> (2 * i), mid - static_cast<float> (envAt (msOfX (2 * i))) * amp); });
        for (int x = kWidth; x >= 0; x -= 2)
            shape.lineTo (static_cast<float> (x), mid + static_cast<float> (envAt (msOfX (x))) * amp);
    }
    shape.closeSubPath();
    g.setColour (C.withAlpha (off ? 0.45f : haveTick ? 0.9f : 0.5f));
    g.fillPath (shape);

    const juce::Path env = draw::pathOf (kNx, [&] (int i) {
        return juce::Point<float> (static_cast<float> (2 * i), tb - static_cast<float> (envAt (msOfX (2 * i))) * (tb - tt - 2.0f));
    });
    g.setColour (mixWhite (C, 0.2f).withAlpha (off ? 0.2f : canvas.live() ? 0.8f : 0.45f));
    g.strokePath (env, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

// ================================================================ LayerTabs =====================================================

LayerTabs::LayerTabs()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTitle ("layers: tick, sample, noise");
}

LayerTabs::~LayerTabs() = default;

const char* LayerTabs::name (int tab) noexcept { return kTabName[std::clamp (tab, 0, kCount - 1)]; }

void LayerTabs::setCurrent (int tab)
{
    tab = std::clamp (tab, 0, kCount - 1);
    if (tab != cur_)
    {
        cur_ = tab;
        repaint();
    }
}

bool LayerTabs::isOn (int tab) const { return tab >= 0 && tab < kCount && on_[static_cast<size_t> (tab)]; }

void LayerTabs::setOn (int tab, bool on)
{
    if (tab >= 0 && tab < kCount && on_[static_cast<size_t> (tab)] != on)
    {
        on_[static_cast<size_t> (tab)] = on;
        repaint();
    }
}

juce::Rectangle<int> LayerTabs::tabBounds (int tab) const
{
    const int x0 = tab * getWidth() / kCount, x1 = (tab + 1) * getWidth() / kCount;
    return { x0, 0, x1 - x0, getHeight() };
}

juce::Rectangle<int> LayerTabs::pipBounds (int tab) const
{
    const int cx = juce::roundToInt (pipCentre (tab, tabBounds (tab)));
    return { cx - 10, 0, 20, getHeight() };
}

int LayerTabs::indexAt (juce::Point<int> p) const
{
    for (int i = 0; i < kCount; ++i)
        if (tabBounds (i).contains (p))
            return i;
    return -1;
}

bool LayerTabs::onPip (juce::Point<int> p) const
{
    const int i = indexAt (p);
    return i >= 0 && pipBounds (i).contains (p);
}

void LayerTabs::click (int tab)
{
    if (tab >= 0 && tab < kCount && onSelect)
        onSelect (tab);
}

void LayerTabs::clickPip (int tab)
{
    if (tab >= 0 && tab < kCount && onPipTap)
        onPipTap (tab);
}

void LayerTabs::paint (juce::Graphics& g)
{
    for (int i = 0; i < kCount; ++i)
    {
        const auto cell = tabBounds (i);
        const bool cur = i == cur_, hov = i == hover_;
        const auto lane = MixStrip::laneColour (i + 1);
        const float gx = static_cast<float> (cell.getX() + kTabGlyphX);
        const float gy = (static_cast<float> (cell.getHeight()) - 15.0f) * 0.5f - 1.0f;
        g.setColour (cur ? lane : hov ? grey::hover : grey::iconOff);
        g.strokePath (draw::cachedSvgPath (kTabGlyph[i]), juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                      juce::AffineTransform::translation (gx, gy));
        g.setFont (mono (11.0f, cur ? 600 : 400));
        g.setColour (cur ? grey::t1 : hov ? grey::hover : grey::t2);
        g.drawText (kTabName[i], juce::Rectangle<float> (static_cast<float> (cell.getX() + kTabNameX), 0.0f, 70.0f, static_cast<float> (cell.getHeight()) - 2.0f),
                    juce::Justification::centredLeft, false);

        // the pip: on in MIX = a filled dot, off = a ring
        const float px = pipCentre (i, cell), py = static_cast<float> (cell.getHeight()) * 0.5f - 1.0f;
        const auto ring = juce::Rectangle<float> (px - kPipR, py - kPipR, kPipR * 2.0f, kPipR * 2.0f);
        if (on_[static_cast<size_t> (i)])
        {
            g.setColour (lane.withAlpha (0.35f));
            g.fillEllipse (ring.expanded (2.0f));
            g.setColour (lane);
            g.fillEllipse (ring);
        }
        else
        {
            g.setColour (grey::iconOff);
            g.drawEllipse (ring.reduced (0.5f), 1.0f);
        }

        if (cur)
        {
            g.setColour (lane);
            g.fillRect (static_cast<float> (cell.getX() + 2), static_cast<float> (cell.getBottom()) - 2.0f, static_cast<float> (cell.getWidth() - 4), 1.5f);
        }
    }
}

void LayerTabs::mouseMove (const juce::MouseEvent& e)
{
    const int i = indexAt (e.getPosition());
    if (i != hover_)
    {
        hover_ = i;
        repaint();
    }
}

void LayerTabs::mouseExit (const juce::MouseEvent&)
{
    hover_ = -1;
    repaint();
}

void LayerTabs::mouseDown (const juce::MouseEvent& e)
{
    const int i = indexAt (e.getPosition());
    if (i < 0)
        return;
    if (onPip (e.getPosition()))
        clickPip (i);
    else
        click (i);
}

// ================================================================ PanelLayer ====================================================

int PanelLayer::contentHeight() noexcept
{
    return LayerTabs::kHeight + kTabGap + std::max ({ LayerTick::contentHeight(), LayerSample::contentHeight(), LayerNoise::contentHeight() });
}

PanelLayer::PanelLayer (UiContext& ctx)
    : Panel ("layers", kContentW, contentHeight()),
      ctx_ (ctx),
      tick_ (ctx),
      sample_ (ctx),
      noise_ (ctx),
      hitOn_ (ctx.proc, kOnIds[0], [this] { refresh(); }),
      sampleOn_ (ctx.proc, kOnIds[1], [this] { refresh(); }),
      noiseOn_ (ctx.proc, kOnIds[2], [this] { refresh(); })
{
    addAndMakeVisible (tabs_);
    addAndMakeVisible (tick_);
    addAndMakeVisible (sample_);
    addAndMakeVisible (noise_);

    tabs_.onSelect = [this] (int i) { showTab (static_cast<Tab> (i)); };
    tabs_.onPipTap = [this] (int i) { togglePip (i); };

    // what the readout of the head shows follows these (a drag in a picture, a preset, the host)
    for (const char* id : { "clickTone", "clickPitch", "clickDecay", "noiseType", "noiseFreq", "noiseFreqEnd", "noiseDecay", "noiseLen", "sampleHp" })
        watch_.push_back (std::make_unique<ParamBinding> (ctx.proc, id, [this] { refreshReadout(); }));

    // the name of a loaded sample reaches the head
    auto prev = sample_.loader().onChanged;
    sample_.loader().onChanged = [this, prev] {
        if (prev)
            prev();
        refreshReadout();
    };

    applyTab();
    relayout();
    refresh();
}

PanelLayer::~PanelLayer() = default;

void PanelLayer::applyTab()
{
    tabs_.setCurrent (static_cast<int> (tab_));
    tick_.setVisible (tab_ == tick);
    sample_.setVisible (tab_ == sample);
    noise_.setVisible (tab_ == noise);
    refreshReadout();
    repaint();
}

void PanelLayer::showTab (Tab t)
{
    if (t != tab_)
    {
        tab_ = t;
        applyTab();
    }
}

bool PanelLayer::selectTab (int lane)
{
    const int t = tabOfLane (lane);
    if (t < 0)
        return false;
    showTab (static_cast<Tab> (t));
    return true;
}

void PanelLayer::refresh()
{
    tabs_.setOn (0, hitOn_.plain() >= 0.5);
    tabs_.setOn (1, sampleOn_.plain() >= 0.5);
    tabs_.setOn (2, noiseOn_.plain() >= 0.5);
    tick_.refresh();
    sample_.refresh();
    noise_.repaint();
    refreshReadout();
}

void PanelLayer::setView (std::shared_ptr<const bd::WaveView> view)
{
    tick_.setView (view);
    noise_.setView (std::move (view));
}

void PanelLayer::loadFile (const juce::File& f)
{
    showTab (sample);
    sample_.loadFile (f);
}

void PanelLayer::chooseFile()
{
    showTab (sample);
    sample_.chooseFile();
}

void PanelLayer::setDropOver (bool on)
{
    if (dropOver_ != on)
    {
        dropOver_ = on;
        repaint();
    }
}

// The pip of a tab: the lane of MIX on / off, as the tap on its glyph there (a lane at -60 dB comes back at its default level).
void PanelLayer::togglePip (int tab)
{
    if (tab < 0 || tab > 2)
        return;
    ParamBinding& on = tab == 0 ? hitOn_ : tab == 1 ? sampleOn_ : noiseOn_;
    const bool turnOn = on.plain() < 0.5;
    ctx_.begin();
    if (turnOn)
    {
        ParamBinding db (proc(), kDbIds[tab], [] {});
        if (db.plain() <= -60.0)
            putValue (db, db.def());
    }
    putValue (on, turnOn ? 1.0 : 0.0);
    ctx_.end();
}

juce::String PanelLayer::readout() const
{
    auto& p = proc();
    if (tab_ == tick)
        return "tick" + juce::String (kGap) + emph (num::hzText (plainOf (p, "clickTone"), true)) + " / " + emph (num::hzText (plainOf (p, "clickPitch"), true)) + kGap + "decay "
               + emph (juce::String (plainOf (p, "clickDecay"), 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".")) + " ms";
    if (tab_ == noise)
    {
        static const char* const kTypes[3] = { "lp", "bp", "hp" };
        const int type = std::clamp (juce::roundToInt (plainOf (p, "noiseType")), 0, 2);
        const double f = plainOf (p, "noiseFreq"), e = plainOf (p, "noiseFreqEnd");
        juce::String freq = juce::String (kTypes[type]) + " " + num::hzText (f, true);
        if (std::abs (e - f) > 1.0)
            freq += juce::String (juce::CharPointer_UTF8 ("\xe2\x86\x92")) + num::hzText (e, true);
        const bool whole = plainOf (p, "noiseLen") >= 0.5;
        return "noise" + juce::String (kGap) + emph (freq) + kGap
               + (whole ? juce::String ("whole") : emph (juce::String (juce::roundToInt (plainOf (p, "noiseDecay")))) + " ms");
    }
    auto s = "sample" + juce::String (kGap) + emph (sample_.hasSample() ? sample_.sampleLabel() : juce::String ("none"));
    if (sample_.lowCutOn())
        s += juce::String (kGap) + "low cut " + emph (num::hzText (sample_.lowCutHz(), true));
    return s;
}

void PanelLayer::layoutContent (juce::Rectangle<int> a)
{
    tabs_.setBounds (a.getX(), a.getY(), kContentW, LayerTabs::kHeight);
    const int y = a.getY() + LayerTabs::kHeight + kTabGap;
    tick_.setBounds (a.getX(), y, LayerTick::kWidth, LayerTick::contentHeight());
    sample_.setBounds (a.getX(), y, LayerSample::kWidth, LayerSample::contentHeight());
    noise_.setBounds (a.getX(), y, LayerNoise::kWidth, LayerNoise::contentHeight());
}

void PanelLayer::paintContent (juce::Graphics&, juce::Rectangle<int>) {}

// The drop is over the panel: a dashed frame over the tab and the hint (the sample tab takes the file).
void PanelLayer::paintOverChildren (juce::Graphics& g)
{
    if (! dropOver_)
        return;
    const auto a = contentBounds();
    const auto r = juce::Rectangle<float> (static_cast<float> (a.getX()) + 0.5f, static_cast<float> (a.getY() + LayerTabs::kHeight + kTabGap) + 0.5f,
                                           static_cast<float> (kContentW) - 1.0f, static_cast<float> (a.getHeight() - LayerTabs::kHeight - kTabGap) - 1.0f);
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.fillRect (r);
    juce::Path p;
    p.addRectangle (r);
    g.setColour (colourOf (Setting::layer));
    draw::dashedStroke (g, p, 1.0f, { 4.0f, 4.0f });
    g.setFont (mono (11.0f));
    g.setColour (grey::t1);
    g.drawText (kDropHint, r, juce::Justification::centred, false);
}

} // namespace bd::plugin::ui
