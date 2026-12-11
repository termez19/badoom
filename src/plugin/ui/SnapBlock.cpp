#include "plugin/ui/SnapBlock.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/History.h"
#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

namespace
{
    // part5h-below.html:6-7, 157-175.
    constexpr int kCellW = 89, kCellY = 22, kCellH = 82;
    constexpr int kRowY = 112, kRowH = 66, kBeforeW = 232, kNowGap = 240;

    juce::Colour playColour() { return colourOf (Hue::play); }

    // txt() of the mockup: the text's middle on y; al: left (x is the start), right (x is the end) or centred.
    void text (juce::Graphics& g, const juce::String& s, float x, float y, juce::Colour c, juce::Justification al,
               float px = 9.0f)
    {
        g.setColour (c);
        g.setFont (mono (px));
        constexpr float w = 400.0f, h = 16.0f;
        juce::Rectangle<float> r;
        if (al == juce::Justification::centredRight)
            r = { x - w, y - h * 0.5f, w, h };
        else if (al == juce::Justification::centred)
            r = { x - w * 0.5f, y - h * 0.5f, w, h };
        else
            r = { x, y - h * 0.5f, w, h };
        g.drawText (s, r, al, false);
    }

    // cellFrame of the mockup: a 1 px outline inside r, dashed 3/3 for an empty cell, an optional fill. Not draw::dashedRect: that
    // one is made of fillRect pieces, this one of drawDashedLine strokes (another raster); kept for pixel equality.
    void frameOf (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour col, bool dash, juce::Colour bg)
    {
        if (! bg.isTransparent())
        {
            g.setColour (bg);
            g.fillRect (r);
        }
        g.setColour (col);
        const auto f = r.toFloat().reduced (0.5f);
        if (! dash)
        {
            g.drawRect (f, 1.0f);
            return;
        }
        const float d[] = { 3.0f, 3.0f };
        g.drawDashedLine ({ f.getX(), f.getY(), f.getRight(), f.getY() }, d, 2, 1.0f);
        g.drawDashedLine ({ f.getRight(), f.getY(), f.getRight(), f.getBottom() }, d, 2, 1.0f);
        g.drawDashedLine ({ f.getRight(), f.getBottom(), f.getX(), f.getBottom() }, d, 2, 1.0f);
        g.drawDashedLine ({ f.getX(), f.getBottom(), f.getX(), f.getY() }, d, 2, 1.0f);
    }

    juce::String msText (const bd::WaveView& v) { return juce::String (juce::roundToInt (v.playedEndMs)) + " ms"; }

    // The plain value of a parameter in a snapshot; fallback when it is not there.
    double valueOf (const state::Snapshot& s, const char* id, double fallback)
    {
        for (const auto& v : s.values)
            if (v.def != nullptr && std::strcmp (v.def->id, id) == 0)
                return v.plain;
        return fallback;
    }

    template <typename V>
    std::size_t bytesOf (const V& v) { return v.capacity() * sizeof (typename V::value_type); }
} // namespace

SnapBlock::SnapBlock (UiContext& ctx) : ctx_ (ctx)
{
    setSize (kW, kH);
    setOpaque (false);
}

SnapBlock::~SnapBlock()
{
    stopTimer();
    if (held_ != none)   // the editor goes while a cell is held: the second voice lets go (no callback, the owner is going)
        ctx_.proc.previewSnapshot ({}, heldKey_.relMs, heldKey_.relC, heldKey_.pts, heldKey_.style, false);
}

// ---- model ----

SnapBlock::Cell* SnapBlock::cellAt (int index) noexcept
{
    return index >= 0 && index <= before ? &cells_[static_cast<std::size_t> (index)] : nullptr;
}

const SnapBlock::Cell* SnapBlock::cellAt (int index) const noexcept
{
    return index >= 0 && index <= before ? &cells_[static_cast<std::size_t> (index)] : nullptr;
}

bool SnapBlock::has (int index) const noexcept
{
    const auto* c = cellAt (index);
    return c != nullptr && c->used;
}

bool SnapBlock::waiting (int index) const noexcept
{
    const auto* c = cellAt (index);
    return c != nullptr && c->used && c->view == nullptr;
}

juce::String SnapBlock::beforeName() const
{
    const auto& b = cells_[before];
    return b.used ? "before " + b.name : juce::String();
}

const state::Snapshot* SnapBlock::snapshotOf (int index) const noexcept
{
    const auto* c = cellAt (index);
    return c != nullptr && c->used ? &c->snap : nullptr;
}

std::shared_ptr<const bd::WaveView> SnapBlock::viewOf (int index) const noexcept
{
    const auto* c = cellAt (index);
    return c != nullptr && c->used ? c->view : nullptr;
}

bool SnapBlock::ready() const
{
    return view_ != nullptr && view_->take != nullptr && view_->generation == ctx_.proc.takeStore().generation();
}

void SnapBlock::capture (Cell& c, int index)
{
    c.used = true;
    c.snap = ctx_.proc.captureSnapshot();
    c.gen = ctx_.proc.takeStore().generation();
    c.view = nullptr;
    c.peaks = {};
    if (ready())
        attach (c, view_, index);
}

void SnapBlock::attach (Cell& c, std::shared_ptr<const bd::WaveView> v, int index)
{
    c.view = std::move (v);
    c.peaks = peaksOf (*c.view, cellRect (index).getWidth() - 4);
}

bool SnapBlock::save (int slot)
{
    if (slot < 0 || slot >= kSlots || cells_[static_cast<std::size_t> (slot)].used)
        return false;
    capture (cells_[static_cast<std::size_t> (slot)], slot);
    flash_ = slot;
    startTimer (kFlashMs);
    repaint();
    return true;
}

bool SnapBlock::clear (int slot)
{
    if (slot < 0 || slot >= kSlots || ! cells_[static_cast<std::size_t> (slot)].used)
        return false;
    if (held_ == slot)
        letGo();
    cells_[static_cast<std::size_t> (slot)] = Cell {};
    if (flash_ == slot)
        flash_ = none;
    if (hover_ == kClear + slot)
        hover_ = none;
    repaint();
    return true;
}

bool SnapBlock::hold (int index)
{
    const auto* c = cellAt (index);
    if (c == nullptr || ! c->used || c->view == nullptr || c->view->take == nullptr)
        return false;
    if (held_ != none)
        letGo();
    // The release and the play style are not in the take (the voice plays them): the snapshot's own values.
    const auto& snap = c->snap;
    const auto o = c->view->playedOpts;
    const double relMs = valueOf (snap, "envReleaseMs", o.relMs);
    const auto style = static_cast<PlayStyle> (juce::jlimit (0, 1, juce::roundToInt (
        valueOf (snap, "playStyle", static_cast<double> (static_cast<int> (o.style))))));
    if (! ctx_.proc.previewSnapshot (c->view->take, relMs, snap.curves.release.c, snap.curves.release.pts, style, true))
        return false;
    heldKey_ = { relMs, snap.curves.release.c, snap.curves.release.pts, style };
    held_ = index;
    if (onShowView)
        onShowView (c->view);
    repaint();
    return true;
}

void SnapBlock::letGo()
{
    if (held_ == none)
        return;
    // The voice latches the release at the key up (Processor::takePreviewRequest): the same values as the key down.
    ctx_.proc.previewSnapshot ({}, heldKey_.relMs, heldKey_.relC, heldKey_.pts, heldKey_.style, false);
    held_ = none;
    if (onShowView)
        onShowView (nullptr);
    repaint();
}

bool SnapBlock::take (int index)
{
    const auto* c = cellAt (index);
    if (c == nullptr || ! c->used)
        return false;
    letGo();
    const auto snap = c->snap;   // a copy: the step may change the cells (setView from a listener)
    ctx_.begin();
    ctx_.proc.applySnapshot (snap);
    ctx_.end();
    refresh();
    return true;
}

void SnapBlock::setView (std::shared_ptr<const bd::WaveView> v)
{
    view_ = std::move (v);
    nowPeaks_ = view_ != nullptr ? peaksOf (*view_, cellRect (now).getWidth() - 4) : Peaks {};

    if (view_ != nullptr && view_->take != nullptr)
    {
        std::unique_ptr<state::Snapshot> cur;   // captured once, only when a late cell needs it
        for (int i = 0; i <= before; ++i)
        {
            auto& c = cells_[static_cast<std::size_t> (i)];
            if (! c.used || c.view != nullptr || view_->generation < c.gen)
                continue;
            if (view_->generation == c.gen)
            {
                attach (c, view_, i);
                continue;
            }
            // A newer sound came first: the saved one never rendered. Same sound again: it is this view; else lost.
            if (cur == nullptr)
                cur = std::make_unique<state::Snapshot> (ctx_.proc.captureSnapshot());
            if (History::sameSnapshot (c.snap, *cur))
                attach (c, view_, i);
            else
                c = Cell {};
        }
    }
    updateSame();
    repaint();
}

void SnapBlock::refresh()
{
    updateSame();
    repaint();
}

void SnapBlock::onPanelOpened (const juce::String& name)
{
    auto& b = cells_[before];
    if (held_ == before)
        letGo();
    capture (b, before);
    b.name = name.toLowerCase();
    same_ = true;   // just taken from the current sound
    repaint();
}

void SnapBlock::updateSame()
{
    const auto& b = cells_[before];
    same_ = b.used && History::sameSnapshot (b.snap, ctx_.proc.captureSnapshot());
}

std::size_t SnapBlock::memoryBytes() const
{
    std::size_t n = 0;
    std::unordered_set<const void*> seen;
    for (const auto& c : cells_)
    {
        if (! c.used)
            continue;
        n += sizeof (Cell) + bytesOf (c.snap.values) + bytesOf (c.peaks.hi) + bytesOf (c.peaks.lo);
        const auto* v = c.view.get();
        if (v == nullptr || ! seen.insert (v).second)
            continue;
        n += sizeof (bd::WaveView) + bytesOf (v->raw) + bytesOf (v->played) + bytesOf (v->playedR) + bytesOf (v->topMs)
             + bytesOf (v->botMs) + bytesOf (v->heatMs) + bytesOf (v->biteMs) + bytesOf (v->inPeakDb);
        for (const auto& l : v->levels)
            n += bytesOf (l.mn) + bytesOf (l.mx);
        for (const auto& s : v->stems)
            n += bytesOf (s.topMs) + bytesOf (s.botMs);
        const auto* t = v->take.get();
        if (t != nullptr && seen.insert (t).second)
            n += sizeof (bd::NoteTake) + bytesOf (t->o) + bytesOf (t->h) + bytesOf (t->oR) + bytesOf (t->hR) + bytesOf (t->rel);
    }
    return n;
}

// ---- geometry ----

juce::Rectangle<int> SnapBlock::cellRect (int index) noexcept
{
    if (index >= 0 && index < kSlots)
    {
        const double gap = (kPW - kSlots * kCellW) / static_cast<double> (kSlots - 1);
        return { static_cast<int> (std::lround (kX0 + index * (kCellW + gap))), kCellY, kCellW, kCellH };
    }
    if (index == before)
        return { kX0, kRowY, kBeforeW, kRowH };
    if (index == now)
        return { kX0 + kNowGap, kRowY, kPW - kNowGap, kRowH };
    return {};
}

juce::Rectangle<int> SnapBlock::clearRect (int slot) noexcept
{
    const auto r = cellRect (slot);
    return { r.getRight() - 16, r.getY(), 16, 16 };
}

int SnapBlock::hitAt (juce::Point<int> p) const noexcept
{
    for (int i = 0; i < kSlots; ++i)
        if (has (i) && clearRect (i).contains (p))
            return kClear + i;
    for (int i = 0; i <= now; ++i)
        if (cellRect (i).contains (p))
            return i;
    return none;
}

// ---- gestures ----

void SnapBlock::press (juce::Point<int> p)
{
    const int k = hitAt (p);
    if (k == none || k == now)
        return;
    if (k >= kClear)
    {
        clear (k - kClear);
        return;
    }
    if (k < kSlots && ! has (k))
    {
        save (k);
        return;
    }
    hold (k);
}

void SnapBlock::release()
{
    letGo();
}

void SnapBlock::doubleClick (juce::Point<int> p)
{
    const int k = hitAt (p);
    if (k == none || k == now || k >= kClear)
        return;
    take (k);
}

void SnapBlock::setHover (int k)
{
    if (k == hover_)
        return;
    hover_ = k;
    setMouseCursor (k == none || k == now ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
    repaint();
}

void SnapBlock::mouseMove (const juce::MouseEvent& e) { setHover (hitAt (e.getPosition())); }

void SnapBlock::mouseExit (const juce::MouseEvent&)
{
    if (held_ == none)
        setHover (none);
}

void SnapBlock::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isLeftButtonDown())
        press (e.getPosition());
}

void SnapBlock::mouseUp (const juce::MouseEvent&) { release(); }

void SnapBlock::mouseDoubleClick (const juce::MouseEvent& e) { doubleClick (e.getPosition()); }

void SnapBlock::timerCallback()
{
    stopTimer();
    flash_ = none;
    repaint();
}

// ---- paint ----

SnapBlock::Peaks SnapBlock::peaksOf (const bd::WaveView& v, int columns)
{
    // peaksOf of the mockup over the played sound (per ms top / bottom of L and R).
    Peaks p;
    const auto n = std::min (v.topMs.size(), v.botMs.size());
    if (columns <= 0 || n == 0)
        return p;
    p.hi.assign (static_cast<std::size_t> (columns), 0.0f);
    p.lo.assign (static_cast<std::size_t> (columns), 0.0f);
    const auto w = static_cast<std::size_t> (columns);
    for (std::size_t x = 0; x < w; ++x)
    {
        const auto a = x * n / w;
        const auto b = std::max (a + 1, (x + 1) * n / w);
        float mx = 0.0f, mn = 0.0f;
        for (auto i = a; i < b && i < n; ++i)
        {
            mx = std::max (mx, v.topMs[i]);
            mn = std::min (mn, v.botMs[i]);
        }
        p.hi[x] = mx;
        p.lo[x] = mn;
    }
    return p;
}

void SnapBlock::paintWave (juce::Graphics& g, const Peaks& p, juce::Rectangle<float> a, juce::Colour col, float alpha)
{
    // miniWave of the mockup: a 1 px middle line, one 1 px column per peak pair, amplitude 0.85 = the half height.
    const float mid = a.getY() + a.getHeight() * 0.5f, amp = a.getHeight() * 0.5f / 0.85f;
    g.setColour (col.withMultipliedAlpha (alpha));
    g.fillRect (a.getX(), std::round (mid), a.getWidth(), 1.0f);
    for (std::size_t i = 0; i < p.hi.size(); ++i)
    {
        const float t = std::max (a.getY(), mid - p.hi[i] * amp), b = std::min (a.getBottom(), mid - p.lo[i] * amp);
        g.fillRect (a.getX() + static_cast<float> (i), std::round (t), 1.0f, std::max (1.0f, std::round (b - t)));
    }
}

void SnapBlock::paintSlot (juce::Graphics& g, int i) const
{
    const auto r = cellRect (i);
    const auto& c = cells_[static_cast<std::size_t> (i)];
    const bool hov = hover_ == i, isHeld = held_ == i;
    const auto play = playColour();
    frameOf (g, r, isHeld ? play : hov ? grey::t2 : grey::dim, ! c.used,
             isHeld ? play.withAlpha (0.06f) : juce::Colours::transparentBlack);
    const float x = static_cast<float> (r.getX()), y = static_cast<float> (r.getY());
    const float w = static_cast<float> (r.getWidth()), h = static_cast<float> (r.getHeight());
    text (g, juce::String (i + 1), x + 6.0f, y + 9.0f, isHeld ? play : grey::t3, juce::Justification::centredLeft);

    if (! c.used)
    {
        const auto col = hov ? grey::t2 : grey::axis;
        text (g, "+", x + w * 0.5f, y + h * 0.5f - 12.0f, col, juce::Justification::centred, 13.0f);
        text (g, "save now", x + w * 0.5f, y + h * 0.5f + 1.0f, col, juce::Justification::centred, 10.0f);
    }
    else
    {
        if (c.view == nullptr)
            text (g, juce::String::fromUTF8 ("\xe2\x80\xa6"), x + w * 0.5f, y + h * 0.5f, grey::t2, juce::Justification::centred, 13.0f);
        else
        {
            paintWave (g, c.peaks, { x + 2.0f, y + 17.0f, w - 4.0f, h - 32.0f }, isHeld ? play : grey::t1,
                       hov || isHeld ? 1.0f : 0.8f);
            text (g, msText (*c.view), x + 6.0f, y + h - 8.0f, grey::t3, juce::Justification::centredLeft);
        }
        const bool xh = hover_ == kClear + i;
        g.setColour (xh ? grey::t1 : grey::t3);
        const float rx = x + w, ry = y;
        g.drawLine (rx - 12.0f, ry + 5.0f, rx - 6.0f, ry + 11.0f, 1.2f);
        g.drawLine (rx - 6.0f, ry + 5.0f, rx - 12.0f, ry + 11.0f, 1.2f);
    }
    if (flash_ == i)
        text (g, "saved", x + w - 8.0f, y + h - 8.0f, play, juce::Justification::centredRight);
}

void SnapBlock::paintBefore (juce::Graphics& g) const
{
    const auto r = cellRect (before);
    const auto& b = cells_[before];
    const bool hov = hover_ == before, isHeld = held_ == before;
    const auto play = playColour();
    frameOf (g, r, isHeld ? play : hov ? grey::t2 : grey::dim, false,
             isHeld ? play.withAlpha (0.06f) : juce::Colours::transparentBlack);
    if (! b.used)
        return;
    const float x = static_cast<float> (r.getX()), y = static_cast<float> (r.getY());
    const float w = static_cast<float> (r.getWidth()), h = static_cast<float> (r.getHeight());
    text (g, beforeName(), x + 6.0f, y + 9.0f, isHeld ? play : grey::t2, juce::Justification::centredLeft);
    text (g, same_ ? "same as now" : "hold to hear", x + w - 6.0f, y + 9.0f, same_ ? grey::axis : grey::t3,
          juce::Justification::centredRight);
    if (b.view == nullptr)
    {
        text (g, juce::String::fromUTF8 ("\xe2\x80\xa6"), x + w * 0.5f, y + h * 0.5f + 2.0f, grey::t2, juce::Justification::centred, 13.0f);
        return;
    }
    paintWave (g, b.peaks, { x + 2.0f, y + 16.0f, w - 4.0f, h - 28.0f }, isHeld ? play : grey::t1, hov || isHeld ? 1.0f : 0.8f);
    text (g, msText (*b.view), x + 6.0f, y + h - 7.0f, grey::t3, juce::Justification::centredLeft);
}

void SnapBlock::paintNow (juce::Graphics& g) const
{
    const auto r = cellRect (now);
    frameOf (g, r, grey::line2, false, juce::Colours::transparentBlack);
    const float x = static_cast<float> (r.getX()), y = static_cast<float> (r.getY());
    const float w = static_cast<float> (r.getWidth()), h = static_cast<float> (r.getHeight());
    text (g, "now", x + 6.0f, y + 9.0f, grey::t1, juce::Justification::centredLeft);
    if (view_ == nullptr)
        return;
    paintWave (g, nowPeaks_, { x + 2.0f, y + 16.0f, w - 4.0f, h - 28.0f }, grey::t1, 0.8f);
    text (g, msText (*view_), x + 6.0f, y + h - 7.0f, grey::t3, juce::Justification::centredLeft);
}

void SnapBlock::paint (juce::Graphics& g)
{
    const float right = static_cast<float> (kX0 + kPW);
    text (g, "snapshots", kX0, 12.0f, grey::t2, juce::Justification::centredLeft);
    g.setColour (grey::frame);
    g.fillRect (0, 0, kW, 1);
    if (held_ != none)
    {
        const auto what = held_ == before ? juce::String ("before") : juce::String (held_ + 1);
        text (g, "hearing " + what + ", release to go back", right, 12.0f, playColour(), juce::Justification::centredRight);
    }
    else
        text (g, "click empty: save   hold: hear   dbl-click: take", right, 12.0f, grey::t3, juce::Justification::centredRight);

    for (int i = 0; i < kSlots; ++i)
        paintSlot (g, i);
    paintBefore (g);
    paintNow (g);
    text (g, "the stage shows what you hear; the grey line is your sound", kX0, 191.0f, grey::axis,
          juce::Justification::centredLeft);
}

} // namespace bd::plugin::ui
