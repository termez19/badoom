#include "plugin/ui/PanelDirt.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/dirt/dirt.h"
#include "core/ui_math.h"
#include "plugin/ui/Glyphs.h"
#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

namespace
{
    // S:188: drop-shadow(0 0 3px C) drop-shadow(0 0 8px C at 70 %) of a glyph stroke (as ModeRow).
    constexpr GlowRecipe kCellGlow { { { { 8.0f, 1.3f, 0.7f, 0.0f }, { 3.0f, 1.3f, 1.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } } }, 2 };

    juce::Font nameFont() { return mono (11.0f).withExtraKerningFactor (0.06f); }

    double clampD (double v, double lo, double hi) noexcept { return v < lo ? lo : v > hi ? hi : v; }
    int jsRoundI (double v) noexcept { return static_cast<int> (std::floor (v + 0.5)); }   // Math.round
    std::uint64_t mixKey (std::uint64_t h, std::uint64_t v) noexcept { return (h ^ v) * 0x100000001b3ull; }
    std::uint64_t bitsOf (double v) noexcept
    {
        std::uint64_t b = 0;
        static_assert (sizeof (b) == sizeof (v));
        std::memcpy (&b, &v, sizeof (b));
        return b;
    }

    // ref/js/dirt.js:46-60.
    const char* const kBlurbs[dirt::kCharacterCount] = {
        "warm and round, the tops lean over. The polite one.",
        "flat tops, square shoulders. Hard clip, nothing else.",
        "the broken speaker: the top sags, the cone rattles and cuts out.",
        "the wave folds back on itself: a growl above the note.",
        "lopsided: one half long and flat, the other short and flipped. It leans on you.",
        "everything at once: one side slammed flat, the other spikes and folds, sparks fly.",
    };

    const char* const kFineNames[5] = { "tone", "bite", "bias", "break", "low" };   // DNM: breakup = 'break', sub = 'low' (S:1786)
    const juce::Colour kLineBase { 0xff444444 };                                    // .pro2 (S:194)

    juce::String signedPct (double v, bool signedKey)
    {
        const int t = jsRoundI (v * 100.0);
        return juce::String (signedKey && t > 0 ? "+" : "") + juce::String (t);
    }

    void hl (juce::Graphics& g, float x0, float x1, float y, float w = 1.0f) { g.drawLine (x0, y, x1, y, w); }
    void vl (juce::Graphics& g, float x, float y0, float y1, float w = 1.0f) { g.drawLine (x, y0, x, y1, w); }
}

// ---- ParamGesture -----------------------------------------------------------------------------------------------------

void ParamGesture::touch (ParamBinding& b)
{
    for (const auto& it : items_)
        if (it.b == &b)
            return;
    b.begin();
    items_.push_back ({ &b, b.plain() });
}

void ParamGesture::finish (bool cancel)
{
    for (auto& it : items_)
    {
        if (cancel)
            it.b->set (it.start);
        it.b->end();
    }
    items_.clear();
}

// ---- helpers ----------------------------------------------------------------------------------------------------------

void drawNeonCurve (juce::Graphics& g, GlowCache& cache, const juce::Path& path, juce::Colour c, bool live, bool off, float alpha,
                    std::uint64_t key)
{
    if (path.isEmpty())
        return;
    if (off)   // S:1670: a plain grey line
    {
        g.setColour (juce::Colour (0xff5a5a5a));
        g.strokePath (path, juce::PathStrokeType (1.0f));
        return;
    }
    cache.draw (g, path, c, live ? kIconLiveRecipe : kIconRecipe, key, alpha);
}

std::vector<juce::String> wrapWords (const juce::String& text, const juce::Font& font, float width)
{
    std::vector<juce::String> lines;
    juce::StringArray words;
    words.addTokens (text, " ", "");
    words.removeEmptyStrings();
    juce::String cur;
    for (auto w : words)
    {
        const auto next = cur.isEmpty() ? w : cur + " " + w;
        if (cur.isNotEmpty() && juce::GlyphArrangement::getStringWidth (font, next) > width)
        {
            lines.push_back (cur);
            cur = w;
        }
        else
            cur = next;
    }
    if (cur.isNotEmpty())
        lines.push_back (cur);
    return lines;
}

// ---- ChoiceGrid -------------------------------------------------------------------------------------------------------

ChoiceGrid::ChoiceGrid (int cols, int colGap, int glyphW, int glyphH, int nameGap, juce::Colour colour)
    : colour_ (colour), cols_ (std::max (1, cols)), colGap_ (colGap), glyphW_ (glyphW), glyphH_ (glyphH), nameGap_ (nameGap)
{
}

ChoiceGrid::~ChoiceGrid() = default;

void ChoiceGrid::setCells (std::vector<Cell> c)
{
    cells_ = std::move (c);
    nameW_.assign (cells_.size(), 0.0f);
    const auto font = nameFont();
    for (size_t i = 0; i < cells_.size(); ++i)
        nameW_[i] = juce::GlyphArrangement::getStringWidth (font, cells_[i].name);
    selected_ = hover_ = pressed_ = -1;
    ++gen_;
    glow_.clear();
    repaint();
}

void ChoiceGrid::setSelected (int index)
{
    if (index == selected_)
        return;
    const int old = selected_;
    selected_ = index;
    for (int k : { old, index })
        if (k >= 0 && k < count())
            repaint (cellBounds (k).expanded (12));
}

void ChoiceGrid::setDim (int i, bool dim)
{
    if (i < 0 || i >= count() || cells_[static_cast<size_t> (i)].dim == dim)
        return;
    cells_[static_cast<size_t> (i)].dim = dim;
    repaint (cellBounds (i).expanded (12));
}

void ChoiceGrid::setDimAll (bool dim)
{
    for (int i = 0; i < count(); ++i)
        setDim (i, dim);
}

bool ChoiceGrid::isDim (int i) const { return i >= 0 && i < count() && cells_[static_cast<size_t> (i)].dim; }

void ChoiceGrid::setColour (juce::Colour c)
{
    colour_ = c;
    ++gen_;
    glow_.clear();
    repaint();
}

juce::String ChoiceGrid::nameOf (int i) const { return i >= 0 && i < count() ? cells_[static_cast<size_t> (i)].name : juce::String(); }

void ChoiceGrid::click (int i)
{
    if (i >= 0 && i < count() && onSelect)
        onSelect (i);
}

juce::Rectangle<int> ChoiceGrid::cellBounds (int i) const
{
    if (i < 0 || i >= count())
        return {};
    // grid-template-columns: repeat(n, 1fr) with a column gap (S:76, 128)
    const float colW = static_cast<float> (getWidth() - (cols_ - 1) * colGap_) / static_cast<float> (cols_);
    const int c = i % cols_, r = i / cols_;
    const int x0 = juce::roundToInt (static_cast<float> (c) * (colW + static_cast<float> (colGap_)));
    const int x1 = juce::roundToInt (static_cast<float> (c) * (colW + static_cast<float> (colGap_)) + colW);
    return { x0, r * kCellH, x1 - x0, kCellH };
}

int ChoiceGrid::indexAt (juce::Point<int> p) const
{
    for (int i = 0; i < count(); ++i)
        if (cellBounds (i).contains (p))
            return i;
    return -1;
}

void ChoiceGrid::setHover (int i)
{
    if (i == hover_)
        return;
    const int old = hover_;
    hover_ = i;
    for (int k : { old, i })
        if (k >= 0 && k < count())
            repaint (cellBounds (k).expanded (12));
    if (onHover)
        onHover (i);
}

void ChoiceGrid::resized()
{
    ++gen_;
    glow_.clear();
}

void ChoiceGrid::paint (juce::Graphics& g)
{
    for (int i = 0; i < count(); ++i)
    {
        const auto& cell = cells_[static_cast<size_t> (i)];
        const auto b = cellBounds (i);
        const bool on = selected_ == i, hov = hover_ == i;
        const juce::Colour ink = cell.dim ? grey::dim : on ? colour_ : hov ? grey::hover : grey::iconOff;
        const juce::Colour nm = cell.dim ? grey::t3 : (on || hov) ? grey::t1 : grey::t2;

        const float gy = static_cast<float> (b.getY()) + (kCellH - glyphH_) * 0.5f;
        if (cell.drawGlyph)
            cell.drawGlyph (g, { static_cast<float> (b.getX()), gy, static_cast<float> (glyphW_), static_cast<float> (glyphH_) }, on && ! cell.dim,
                            hov);
        else
        {
            juce::Path glyph (cell.glyph);
            glyph.applyTransform (juce::AffineTransform::translation (static_cast<float> (b.getX()), gy));
            if (on && ! cell.dim && ! glyph.isEmpty())
                glow_.draw (g, glyph, ink, kCellGlow, (static_cast<std::uint64_t> (gen_) << 8) | static_cast<std::uint64_t> (i));
            g.setColour (ink);
            g.strokePath (glyph, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        g.setColour (nm);
        g.setFont (nameFont());
        g.drawText (cell.name, b.getX() + glyphW_ + nameGap_, b.getY(), static_cast<int> (std::ceil (nameW_[static_cast<size_t> (i)])) + 2,
                    kCellH, juce::Justification::centredLeft, false);
    }
}

void ChoiceGrid::mouseMove (const juce::MouseEvent& e) { setHover (indexAt (e.getPosition())); }
void ChoiceGrid::mouseExit (const juce::MouseEvent&) { setHover (-1); }
void ChoiceGrid::mouseDown (const juce::MouseEvent& e) { pressed_ = e.mods.isLeftButtonDown() ? indexAt (e.getPosition()) : -1; }

void ChoiceGrid::mouseUp (const juce::MouseEvent& e)
{
    const int i = indexAt (e.getPosition());
    const int p = pressed_;
    pressed_ = -1;
    if (p >= 0 && i == p)
        click (i);
}


// ---- the mouse watch of the squares -----------------------------------------------------------------------------------

struct PanelDirt::Hover final : juce::MouseListener
{
    explicit Hover (PanelDirt& o) : owner (o) {}
    void mouseEnter (const juce::MouseEvent&) override { owner.refreshLine(); }
    void mouseMove (const juce::MouseEvent&) override { owner.refreshLine(); }
    void mouseExit (const juce::MouseEvent&) override { owner.refreshLine(); }
    void mouseDown (const juce::MouseEvent&) override { owner.refreshLine(); }
    void mouseUp (const juce::MouseEvent&) override { owner.refreshLine(); }
    PanelDirt& owner;
};

// ---- PanelDirt --------------------------------------------------------------------------------------------------------

PanelDirt::PanelDirt (UiContext& ctx)
    : Panel ("dirt", kContentW, kContentH),
      ctx_ (ctx),
      amount_ (ctx.proc, "dirtAmount", [this] { onParam(); }),
      char_ (ctx.proc, "dirtChar", [this] { onParam(); }),
      fine_ (ctx.proc, "dirtFine", [this] { onParam(); }),
      tone_ (ctx.proc, "dirtTone", [this] { onParam(); }),
      bite_ (ctx.proc, "dirtBite", [this] { onParam(); }),
      bias_ (ctx.proc, "dirtBias", [this] { onParam(); }),
      breakup_ (ctx.proc, "dirtBreakup", [this] { onParam(); }),
      sub_ (ctx.proc, "dirtSub", [this] { onParam(); }),
      grid_ (3, 4, 30, 14, 6, colourOf (Setting::dirt)),
      picA_ (ctx, kSq, kSq),
      picB_ (ctx, kSq, kSq)
{
    addAndMakeVisible (grid_);
    addAndMakeVisible (picA_);
    addAndMakeVisible (picB_);

    rebuildCells();
    grid_.onSelect = [this] (int i)
    {
        ctx_.begin();
        setCharacter (i);
        ctx_.end();
    };
    grid_.onHover = [this] (int i)
    {
        hoverCell_ = i;
        repaint (blurbRect());
    };

    picA_.handles = [this] { return makeHandles (0); };
    picA_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { paintSquare (g, c, 0); };
    picB_.handles = [this] { return makeHandles (1); };
    picB_.paintPicture = [this] (juce::Graphics& g, PicCanvas& c) { paintSquare (g, c, 1); };
    watch_ = std::make_unique<Hover> (*this);
    picA_.addMouseListener (watch_.get(), false);
    picB_.addMouseListener (watch_.get(), false);

    if (amount() > 0)
        lastAmount_ = amount();
    grid_.setSelected (static_cast<int> (character()));
    relayout();
}

PanelDirt::~PanelDirt()
{
    picA_.removeMouseListener (watch_.get());
    picB_.removeMouseListener (watch_.get());
}

ParamBinding& PanelDirt::fineBinding (Key k) noexcept
{
    switch (k)
    {
        case kTone: return tone_;
        case kBite: return bite_;
        case kBias: return bias_;
        case kBreakup: return breakup_;
        case kSub: return sub_;
    }
    return tone_;
}

dirt::Character PanelDirt::character() const
{
    return static_cast<dirt::Character> (std::clamp (jsRoundI (char_.plain()), 0, dirt::kCharacterCount - 1));
}

double PanelDirt::amount() const { return clampD (amount_.plain() / 100.0, 0.0, 1.0); }
bool PanelDirt::fineOn() const { return fine_.plain() >= 0.5; }

std::array<double, 5> PanelDirt::characterDefaults() const
{
    const auto& d = dirt::characterDef (character()).def;
    return { d.tone, d.bite, d.bias, d.breakup, d.sub };
}

std::array<double, 5> PanelDirt::fineValues() const
{
    if (! fineOn())
        return characterDefaults();
    return { tone_.plain(), bite_.plain(), bias_.plain(), breakup_.plain(), sub_.plain() };
}

bool PanelDirt::touched (Key k) const
{
    if (! fineOn())
        return false;
    return std::abs (fineValues()[static_cast<size_t> (k)] - characterDefaults()[static_cast<size_t> (k)]) > 0.0049;
}

juce::String PanelDirt::readout() const
{
    // the character in lower case and the amount (or off); two spaces keep the place of the arrows after the number
    const bool on = amount() > 0;
    return emph (juce::String (dirt::characterDef (character()).name).toLowerCase()) + "   "
           + emph (on ? juce::String (jsRoundI (amount() * 100.0)) : juce::String ("off")) + "  ";
}

int PanelDirt::hotHandle() const
{
    if (amtHeld_)
        return hAmt;
    if (picA_.heldId() != PicCanvas::kNone)
        return hA;
    if (picB_.heldId() != PicCanvas::kNone)
        return hB;
    if (picA_.hoverId() != PicCanvas::kNone || picA_.isMouseOver())
        return hA;
    if (picB_.hoverId() != PicCanvas::kNone || picB_.isMouseOver())
        return hB;
    return PicCanvas::kNone;
}

std::vector<PanelDirt::Span> PanelDirt::fineLine (int hot) const
{
    if (hot == hAmt)
        return { { "amount " + juce::String (jsRoundI (amount() * 100.0)), 2 } };

    constexpr Key order[4] = { kTone, kBite, kBias, kBreakup };
    const auto v = fineValues();
    std::vector<Span> out;
    for (const Key k : order)
    {
        const bool isHot = (hot == hA && (k == kTone || k == kBias)) || (hot == hB && (k == kBreakup || k == kBite));
        out.push_back ({ juce::String (kFineNames[k]) + " " + signedPct (v[static_cast<size_t> (k)], k == kTone), isHot ? 2 : touched (k) ? 1 : 0 });
    }
    return out;
}

juce::String PanelDirt::fineLineText (int hot) const
{
    juce::String s;
    for (const auto& sp : fineLine (hot))
        s << (s.isEmpty() ? "" : "   ") << sp.text;
    return s;
}

juce::String PanelDirt::blurbShown() const
{
    return juce::String (kBlurbs[hoverCell_ >= 0 ? hoverCell_ : static_cast<int> (character())]);
}

juce::String PanelDirt::hintShown() const
{
    if (amount() > 0)
        return "drag anywhere in a square - double-click = back to " + juce::String (dirt::characterDef (character()).name).toLowerCase();
    return "drag the dirt icon or the number to add dirt";
}

dirt::DirtParams PanelDirt::shownParams() const
{
    const double amt = amount();
    const auto v = fineValues();
    dirt::DirtParams p;
    p.amount = amt > 0 ? amt : lastAmount_;   // off: the picture shows the dirt at the last amount, grey
    p.character = character();
    p.tone = v[0];
    p.bite = v[1];
    p.bias = v[2];
    p.breakup = v[3];
    p.sub = v[4];
    return p;
}

namespace
{
    PanelDirt::Kick renderKick (const dirt::DirtParams& p)
    {
        constexpr int sr = 48000, step = 12, n = (PanelDirt::kBgPoints - 1) * step + 1;   // 0.3 s
        std::vector<float> x (static_cast<size_t> (n)), freq (static_cast<size_t> (n));
        double ph = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr, hz = 48.0 + 120.0 * std::exp (-t / 0.03);
            ph += 2.0 * 3.141592653589793 * hz / sr;
            freq[static_cast<size_t> (i)] = static_cast<float> (hz);
            x[static_cast<size_t> (i)] = static_cast<float> (0.9 * std::exp (-t / 0.2) * std::sin (ph));
        }
        dirt::DirtCtx ctx;
        ctx.note = 48.0;
        ctx.freq = freq.data();
        ctx.freqLen = n;
        const auto r = dirt::processEx (x.data(), n, p, ctx);

        PanelDirt::Kick k;
        k.clean.reserve (PanelDirt::kBgPoints);
        k.dirt.reserve (PanelDirt::kBgPoints);
        for (int j = 0; j < PanelDirt::kBgPoints; ++j)
        {
            k.clean.push_back (x[static_cast<size_t> (j * step)]);
            k.dirt.push_back (r.samples[static_cast<size_t> (j * step)]);
        }
        return k;
    }
}

const PanelDirt::Kick& PanelDirt::kick()
{
    const auto p = shownParams();
    CurveKey k;
    k.amount = p.amount;
    k.character = static_cast<int> (p.character);
    k.tone = p.tone;
    k.bite = p.bite;
    k.bias = p.bias;
    k.breakup = p.breakup;
    k.sub = p.sub;
    if (k == kickKey_ && ! kick_.clean.empty())
        return kick_;
    kickKey_ = k;
    ++kickRenders_;
    kick_ = renderKick (p);
    return kick_;
}

const std::vector<double>& PanelDirt::curve()
{
    const auto p = shownParams();
    CurveKey k;
    k.amount = p.amount;
    k.character = static_cast<int> (p.character);
    k.tone = p.tone;
    k.bite = p.bite;
    k.bias = p.bias;
    k.breakup = p.breakup;
    k.sub = p.sub;
    if (k == curveKey_ && ! curve_.empty())
        return curve_;
    curveKey_ = k;
    curve_ = uimath::dirtGlyph (p, 151);   // N = 151, periods 3-4
    return curve_;
}

// ---- reactions ----------------------------------------------------------------------------------------------------------

void PanelDirt::onParam()
{
    if (amount() > 0)
        lastAmount_ = amount();
    ++paramGen_;
    grid_.setSelected (static_cast<int> (character()));
    refreshReadout();
    grid_.repaint();
    picA_.repaint();
    picB_.repaint();
    repaint (blurbRect());
    repaint (lineRect());
    repaint (hintRect());
}

void PanelDirt::refreshLine()
{
    const int hot = hotHandle();
    if (hot == lastHot_)
        return;
    lastHot_ = hot;
    repaint (lineRect());
}

juce::Rectangle<int> PanelDirt::blurbRect() const
{
    const auto a = contentBounds();
    return { a.getX(), a.getY() + kBlurbY, kContentW, kBlurbH };
}

juce::Rectangle<int> PanelDirt::lineRect() const
{
    const auto a = contentBounds();
    return { a.getX(), a.getY() + kLineY, kContentW, kLineH };
}

juce::Rectangle<int> PanelDirt::hintRect() const
{
    const auto a = contentBounds();
    return { a.getX(), a.getY() + kHintY, kContentW, kHintH };
}

juce::Rectangle<int> PanelDirt::captionRect (int square) const
{
    const auto a = contentBounds();
    return { a.getX() + (square == 0 ? 0 : kSq + kSqGap), a.getY() + kCapY, kSq, kCapH };
}

void PanelDirt::layoutContent (juce::Rectangle<int> a)
{
    grid_.setBounds (a.getX(), a.getY() + kGridY, kContentW, kGridH);
    picA_.setBounds (a.getX(), a.getY() + kSqY, kSq, kSq);
    picB_.setBounds (a.getX() + kSq + kSqGap, a.getY() + kSqY, kSq, kSq);
}

void PanelDirt::rebuildCells()
{
    std::vector<ChoiceGrid::Cell> cells;
    for (int i = 0; i < dirt::kCharacterCount; ++i)
    {
        ChoiceGrid::Cell c;
        c.name = juce::String (dirt::characterDef (static_cast<dirt::Character> (i)).name).toLowerCase();   // the host name stays
        c.blurb = kBlurbs[i];
        c.drawGlyph = [this, i] (juce::Graphics& g, juce::Rectangle<float> box, bool on, bool hover)
        {
            // the glyph of a character at max(amount, 0.5); the open character shows its fine values
            const double pa = std::max (amount(), 0.5);
            const auto cur = static_cast<int> (character());
            dirt::Fine f;
            if (i == cur)
            {
                const auto v = fineValues();
                f = { v[0], v[1], v[2], v[3], v[4] };
            }
            drawDirtCharacterGlyph (g, static_cast<dirt::Character> (i), box, on, pa, i == cur ? &f : nullptr, hover);
        };
        cells.push_back (std::move (c));
    }
    grid_.setCells (std::move (cells));
}

// ---- edits (each one runs inside a UiContext edit; the host gesture is the ParamGesture) --------------------------------------

void PanelDirt::setCharacter (int index)
{
    index = std::clamp (index, 0, dirt::kCharacterCount - 1);
    if (index == static_cast<int> (character()))
        return;
    gesture_.touch (char_);
    char_.set (index);
    if (fineOn())   // the five values belong to the old character: the new one starts from its own
    {
        gesture_.touch (fine_);
        fine_.set (0.0);
    }
    gesture_.finish (false);
}

void PanelDirt::setAmount (double v)
{
    v = clampD (std::round (v * 1000.0) / 1000.0, 0.0, 1.0);
    gesture_.touch (amount_);
    amount_.set (v * 100.0);
}

void PanelDirt::toggleAmount()   // off, and back to where it was
{
    gesture_.touch (amount_);
    if (amount() > 0)
    {
        lastAmount_ = amount();
        amount_.set (0.0);
    }
    else
        amount_.set ((lastAmount_ > 0 ? lastAmount_ : 0.6) * 100.0);
    gesture_.finish (false);
}

void PanelDirt::ensureFine()
{
    if (fineOn())
        return;
    const auto d = characterDefaults();
    for (int k = 0; k < 5; ++k)
    {
        auto& b = fineBinding (static_cast<Key> (k));
        gesture_.touch (b);
        b.set (d[static_cast<size_t> (k)]);
    }
    gesture_.touch (fine_);
    fine_.set (1.0);
}

void PanelDirt::setFine (Key k, double v)
{
    ensureFine();
    v = clampD (std::round (v * 100.0) / 100.0, k == kTone ? -1.0 : 0.0, 1.0);
    auto& b = fineBinding (k);
    gesture_.touch (b);
    b.set (v);
}

void PanelDirt::resetFines (std::initializer_list<Key> keys)   // back to what the character has
{
    if (! fineOn())
        return;
    const auto d = characterDefaults();
    bool any = false;
    for (Key k : keys)
        if (touched (k))
        {
            auto& b = fineBinding (k);
            gesture_.touch (b);
            b.set (d[static_cast<size_t> (k)]);
            any = true;
        }
    if (! any)
        return;
    bool same = true;   // nothing left that differs: the character itself again (the switch goes off)
    for (int k = 0; k < 5; ++k)
        same = same && std::abs (fineBinding (static_cast<Key> (k)).plain() - d[static_cast<size_t> (k)]) <= 0.0049;
    if (same)
    {
        gesture_.touch (fine_);
        fine_.set (0.0);
    }
    gesture_.finish (false);
}

void PanelDirt::nudge (Key kx, Key ky, int lr, int ud, bool shift)
{
    const double st = shift ? 0.01 : 0.05;
    if (lr != 0)
        setFine (kx, fineValues()[static_cast<size_t> (kx)] + lr * st);
    if (ud != 0)
        setFine (ky, fineValues()[static_cast<size_t> (ky)] + ud * st);
    gesture_.finish (false);
}

// ---- the amount number of the head ----------------------------------------------------------------------------------------

float PanelDirt::amountTextW() const
{
    const juce::String t = amount() > 0 ? juce::String (jsRoundI (amount() * 100.0)) : juce::String ("off");
    return juce::GlyphArrangement::getStringWidth (mono (11.0f), t);
}

juce::Rectangle<int> PanelDirt::amountBounds() const
{
    const auto head = headBounds();
    const float trail = juce::GlyphArrangement::getStringWidth (mono (11.0f), "  ");
    const float right = static_cast<float> (head.getRight()) - trail;
    const int x = static_cast<int> (std::floor (right - amountTextW())) - 3;
    return { x, head.getY(), head.getRight() - x, 17 };
}

bool PanelDirt::amountPress (juce::Point<float> p)
{
    if (! amountBounds().toFloat().contains (p))
        return false;
    amtHeld_ = true;
    amtMoved_ = false;
    amtStart_ = amtDrag_ = amount();
    amtLastY_ = p.y;
    repaint (headBounds());
    return true;
}

void PanelDirt::amountMove (float y, bool shift)
{
    if (! amtHeld_)
        return;
    const float dy = y - amtLastY_;
    if (dy == 0.0f)
        return;
    amtLastY_ = y;
    const double k = shift ? PicCanvas::kShiftK : 1.0;
    amtDrag_ = clampD (amtDrag_ - dy * k * 0.005, 0.0, 1.0);   // 200 px = 0..100
    if (! amtMoved_)
    {
        amtMoved_ = true;
        ctx_.begin();
    }
    setAmount (amtDrag_);
}

void PanelDirt::amountRelease()
{
    if (! amtHeld_)
        return;
    const bool moved = amtMoved_;
    amtHeld_ = false;
    amtMoved_ = false;
    if (moved)
    {
        gesture_.finish (false);
        ctx_.end();
    }
    setWantsKeyboardFocus (false);
    repaint (headBounds());
    refreshLine();
}

bool PanelDirt::amountCancel()
{
    if (! amtHeld_)
        return false;
    const bool moved = amtMoved_;
    amtHeld_ = false;
    amtMoved_ = false;
    if (moved)
    {
        gesture_.finish (true);
        ctx_.end();
    }
    setWantsKeyboardFocus (false);
    repaint (headBounds());
    refreshLine();
    return true;
}

void PanelDirt::amountDoubleClick()
{
    ctx_.begin();
    toggleAmount();
    ctx_.end();
}

void PanelDirt::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isLeftButtonDown() && amountPress (e.position))
    {
        setWantsKeyboardFocus (true);
        grabKeyboardFocus();
    }
}

void PanelDirt::mouseDrag (const juce::MouseEvent& e) { amountMove (e.position.y, e.mods.isShiftDown()); }
void PanelDirt::mouseUp (const juce::MouseEvent&) { amountRelease(); }

void PanelDirt::mouseMove (const juce::MouseEvent& e)
{
    const bool h = amountBounds().toFloat().contains (e.position);
    if (h != amtHover_)
    {
        amtHover_ = h;
        repaint (headBounds());
    }
}

void PanelDirt::mouseExit (const juce::MouseEvent&)
{
    if (amtHover_)
    {
        amtHover_ = false;
        repaint (headBounds());
    }
}

void PanelDirt::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (amountBounds().toFloat().contains (e.position))
        amountDoubleClick();
}

bool PanelDirt::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey && amtHeld_)
        return amountCancel();
    return false;
}

juce::MouseCursor PanelDirt::getMouseCursor()
{
    if (amountBounds().toFloat().contains (getMouseXYRelative().toFloat()))
        return juce::MouseCursor::UpDownResizeCursor;
    return Panel::getMouseCursor();
}

// ---- the squares ----------------------------------------------------------------------------------------------------------

std::vector<PicHandle> PanelDirt::makeHandles (int sq)
{
    using G = Geom;
    const auto v = fineValues();
    const Key kx = sq == 0 ? kTone : kBreakup, ky = sq == 0 ? kBias : kBite;
    const double ux = sq == 0 ? (v[kTone] + 1.0) / 2.0 : v[kBreakup];
    const auto pc = [] (double x, bool sgn) { return signedPct (x, sgn); };

    PicHandle h;
    h.id = 0;
    h.kind = PicHandle::Kind::node;
    h.main = true;
    h.axis = HandleArt::Axis::xy;
    h.radius = 5.0f;
    h.off = ! (amount() > 0);
    h.colour = colourOf (Setting::dirt);
    h.x = static_cast<float> (G::lo + ux * G::span);
    h.y = static_cast<float> (G::lo + (1.0 - v[ky]) * G::span);
    h.start = [this, x = h.x, y = h.y]
    {
        dragA_ = x;
        dragB_ = y;
    };
    h.drag = [this, sq, kx, ky] (const DragInfo& d)
    {
        if (d.dx != 0.0f)
        {
            dragA_ = clampD (dragA_ + d.dx, G::lo, G::hi);
            const double u = (dragA_ - G::lo) / G::span;
            setFine (kx, sq == 0 ? u * 2.0 - 1.0 : u);
        }
        if (d.dy != 0.0f)
        {
            dragB_ = clampD (dragB_ + d.dy, G::lo, G::hi);
            setFine (ky, 1.0 - (dragB_ - G::lo) / G::span);
        }
    };
    h.end = [this] (bool cancel) { gesture_.finish (cancel); };
    h.dbl = [this, kx, ky] { resetFines ({ kx, ky }); };
    h.key = [this, kx, ky] (int lr, int ud, bool shift) { nudge (kx, ky, lr, ud, shift); };
    h.hint = [this, pc, sq]
    {
        const auto f = fineValues();
        return sq == 0 ? "tone " + pc (f[kTone], true) + "   bias " + pc (f[kBias], false)
                       : "break " + pc (f[kBreakup], false) + "   bite " + pc (f[kBite], false);
    };
    return { std::move (h) };
}

namespace
{
    void dashed (juce::Graphics& g, juce::Point<float> a, juce::Point<float> b)
    {
        juce::Path line, out;
        line.startNewSubPath (a);
        line.lineTo (b);
        const float dl[2] = { 2.0f, 3.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (out, line, dl, 2);
        g.fillPath (out);
    }

    // a word inside a square; rotate = quarter turns (-1 reads upwards, +1 downwards)
    void word (juce::Graphics& g, const juce::String& t, float cx, float cy, int rotate)
    {
        juce::Graphics::ScopedSaveState s (g);
        if (rotate != 0)
            g.addTransform (juce::AffineTransform::rotation (static_cast<float> (rotate) * juce::MathConstants<float>::halfPi, cx, cy));
        g.drawText (t, juce::Rectangle<float> (cx - 50.0f, cy - 6.0f, 100.0f, 12.0f), juce::Justification::centred, false);
    }
}

void PanelDirt::paintSquare (juce::Graphics& g, PicCanvas& c, int sq)
{
    using G = Geom;
    const auto C = colourOf (Setting::dirt);
    const bool off = ! (amount() > 0), live = c.live(), hot = c.hot (0) || c.isMouseOver();
    const auto v = fineValues();
    const float S = static_cast<float> (kSq);

    g.setColour (juce::Colour (0xff030303));
    g.fillRect (0.0f, 0.0f, S, S);
    g.setColour (juce::Colour (hot ? 0xff3a3a3a : 0xff262626));
    g.drawRect (0.0f, 0.0f, S, S, 1.0f);
    g.setColour (juce::Colour (0xff161616));
    g.fillRect (1.0f, G::cy, S - 2.0f, 1.0f);

    // the picture: grey = the clean wave, neon = the real dirt of it
    juce::Path clean, real;
    if (sq == 0)
    {
        constexpr int N = 151;
        const auto& y = curve();
        for (int j = 0; j <= N; ++j)
        {
            const float x = static_cast<float> (G::x0 + static_cast<double> (j) / N * G::w);
            const long i = uimath::kGlyphPeriod * 2 + static_cast<long> (jsRoundI (static_cast<double> (j) / N * uimath::kGlyphPeriod * 2));
            const double cl = 0.9 * std::sin (2.0 * 3.141592653589793 * static_cast<double> (i) / uimath::kGlyphPeriod);
            const float yc = static_cast<float> (G::cy - cl * G::amp);
            const float yr = static_cast<float> (G::cy - clampD (y[static_cast<size_t> (j)], -1.03, 1.03) * G::amp);
            if (j == 0)
            {
                clean.startNewSubPath (x, yc);
                real.startNewSubPath (x, yr);
            }
            else
            {
                clean.lineTo (x, yc);
                real.lineTo (x, yr);
            }
        }
    }
    else
    {
        const auto& k = kick();
        const int N = kBgPoints - 1;
        for (int j = 0; j <= N; ++j)
        {
            const float x = static_cast<float> (G::x0 + static_cast<double> (j) / N * G::w);
            const float yc = static_cast<float> (G::cy - clampD (k.clean[static_cast<size_t> (j)], -1.03, 1.03) * G::amp);
            const float yr = static_cast<float> (G::cy - clampD (k.dirt[static_cast<size_t> (j)], -1.03, 1.03) * G::amp);
            if (j == 0)
            {
                clean.startNewSubPath (x, yc);
                real.startNewSubPath (x, yr);
            }
            else
            {
                clean.lineTo (x, yc);
                real.lineTo (x, yr);
            }
        }
    }
    g.setColour (juce::Colour (0xff3a3a3a));
    g.strokePath (clean, juce::PathStrokeType (1.0f));

    std::uint64_t key = 0x9e3779b97f4a7c15ull + static_cast<std::uint64_t> (sq);
    for (double q : { amount() > 0 ? amount() : lastAmount_, v[0], v[1], v[2], v[3], v[4], static_cast<double> (static_cast<int> (character())) })
        key = mixKey (key, bitsOf (q));
    drawNeonCurve (g, sq == 0 ? glowA_ : glowB_, real, C, live, off, 1.0f, key);

    // the guides through the node
    const float nx = static_cast<float> (G::lo + (sq == 0 ? (v[kTone] + 1.0) / 2.0 : v[kBreakup]) * G::span);
    const float ny = static_cast<float> (G::lo + (1.0 - (sq == 0 ? v[kBias] : v[kBite])) * G::span);
    g.setColour (off ? juce::Colour (160, 160, 160).withAlpha (hot ? 0.4f : 0.2f) : C.withAlpha (hot ? 0.55f : 0.28f));
    dashed (g, { 1.0f, ny + 0.5f }, { S - 1.0f, ny + 0.5f });
    dashed (g, { nx + 0.5f, 1.0f }, { nx + 0.5f, S - 1.0f });

    // the words on the four sides
    g.setFont (mono (9.0f));
    g.setColour (juce::Colour (0xff6a6a6a));
    word (g, sq == 0 ? "lopsided" : "the whole note", S / 2, 8.0f, 0);
    word (g, sq == 0 ? "even" : "just the attack", S / 2, S - 8.0f, 0);
    word (g, sq == 0 ? "dark" : "holds", 6.0f, S / 2, -1);
    word (g, sq == 0 ? "bright" : "breaks up", S - 6.0f, S / 2, 1);
}

void PanelDirt::paintContent (juce::Graphics& g, juce::Rectangle<int> /*area*/)
{
    // the blurb of the hovered character, else of the open one: 10 px, 14 px lines, two at most
    {
        const auto r = blurbRect();
        const auto font = mono (10.0f);
        g.setFont (font);
        g.setColour (grey::t3);
        const auto lines = wrapWords (blurbShown(), font, static_cast<float> (r.getWidth()));
        for (size_t i = 0; i < lines.size() && i < 2; ++i)
            g.drawText (lines[i], r.getX(), r.getY() + static_cast<int> (i) * 14, r.getWidth(), 14, juce::Justification::centredLeft, false);
    }
    // the names of the squares
    g.setFont (mono (10.0f));
    g.setColour (grey::t2);
    g.drawText ("one wave", captionRect (0), juce::Justification::centredLeft, false);
    g.drawText ("the whole hit", captionRect (1).withTrimmedLeft (0), juce::Justification::centredLeft, false);
    // the line under the squares
    {
        const auto r = lineRect();
        const auto font = mono (10.0f);
        g.setFont (font);
        float x = static_cast<float> (r.getX());
        const float gap = juce::GlyphArrangement::getStringWidth (font, "   ");
        bool first = true;
        for (const auto& sp : fineLine (hotHandle()))
        {
            if (! first)
                x += gap;
            first = false;
            g.setColour (sp.state == 2 ? grey::t1 : sp.state == 1 ? grey::t2 : kLineBase);
            const float w = juce::GlyphArrangement::getStringWidth (font, sp.text);
            g.drawText (sp.text, juce::Rectangle<float> (x, static_cast<float> (r.getY()), w + 2.0f, static_cast<float> (r.getHeight())),
                        juce::Justification::centredLeft, false);
            x += w;
        }
    }
    // the last line: what to do
    {
        g.setFont (mono (10.0f));
        g.setColour (grey::t3);
        g.drawText (hintShown(), hintRect(), juce::Justification::centredLeft, false);
    }
    // the amount number: a dotted line under it and the up / down arrows after it
    {
        const auto head = headBounds();
        const bool hot = amtHeld_ || amtHover_;
        const auto C = colourOf (Setting::dirt);
        const auto ab = amountBounds();
        const float base = static_cast<float> (head.getY()) + 13.0f;
        const float numX0 = static_cast<float> (ab.getX()) + 3.0f, numX1 = numX0 + amountTextW();
        g.setColour (hot ? C : juce::Colour (0xff555555));
        for (float x = numX0; x < numX1; x += 2.0f)
            g.fillRect (x, base + 3.0f, 1.0f, 1.0f);
        juce::Path ch;
        ch.startNewSubPath (1.0f, 4.5f);
        ch.lineTo (3.0f, 2.0f);
        ch.lineTo (5.0f, 4.5f);
        ch.startNewSubPath (1.0f, 7.5f);
        ch.lineTo (3.0f, 10.0f);
        ch.lineTo (5.0f, 7.5f);
        ch.applyTransform (juce::AffineTransform::translation (static_cast<float> (head.getRight()) - 8.0f, base + 2.0f - 12.0f));
        g.setColour ((hot ? C : grey::t3).withAlpha (hot ? 1.0f : 0.5f));
        g.strokePath (ch, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

} // namespace bd::plugin::ui
