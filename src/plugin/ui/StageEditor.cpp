#include "plugin/ui/StageEditor.h"

#include <algorithm>
#include <cmath>

#include "core/dsp/curves.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/StageText.h"
#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{
namespace
{
    using Kind = CurveEdit::Hit::Kind;
    using Env = CurveEdit::Env;

    // part3:164-165. Not the fms of StageView.cpp: this one rounds t * 10 first, so 9.96 prints "10 ms" (see StageText.h).
    std::string fms (double t)
    {
        const double r = std::round (t * 10.0) / 10.0;
        if (t < 10.0 && std::abs (r - std::round (r)) > 1e-9)
            return juce::String (r, 1).toStdString() + " ms";
        return std::to_string (static_cast<long long> (std::llround (t))) + " ms";
    }
    std::string pct (double g) { return pctText (g); }
    // part3:296-297. Not CurveEdit.cpp rnd / lvl (jsRound): a negative half and the sign of zero differ (see StageText.h).
    double rnd (double v) { return v < 10.0 ? std::round (v * 10.0) / 10.0 : std::round (v); }
    double lvl (double v) { return std::clamp (std::round (v * 100.0) / 100.0, 0.0, 1.0); }

    std::string bendWord (double c)
    {
        return std::abs (c) < 0.03 ? "straight" : c < 0 ? "fast at first, then slower" : "slow at first, then faster";
    }

    juce::Font plateFont() { return mono (9.0f); }
    float widthOf (const juce::Font& f, const std::string& s)
    {
        return juce::GlyphArrangement::getStringWidth (f, juce::String (s));
    }

    // part3 wrapT: words into lines of at most mw px.
    std::vector<std::string> wrap (const juce::Font& f, const std::string& text, float mw)
    {
        std::vector<std::string> out;
        std::string cur;
        std::size_t i = 0;
        while (i <= text.size())
        {
            const auto sp = std::min (text.find (' ', i), text.size());
            const std::string w = text.substr (i, sp - i);
            const std::string t = cur.empty() ? w : cur + " " + w;
            if (widthOf (f, t) > mw && ! cur.empty())
            {
                out.push_back (cur);
                cur = w;
            }
            else
                cur = t;
            i = sp + 1;
        }
        if (! cur.empty())
            out.push_back (cur);
        return out;
    }

    // w = the width of s in the current font, when it is known already (the plate keeps it)
    void textAtW (juce::Graphics& g, const std::string& s, float x, float yMid, float width, juce::Justification j = juce::Justification::centredLeft)
    {
        const float w = width + 2.0f;
        const float x0 = j == juce::Justification::centred ? x - w * 0.5f : x;
        g.drawText (juce::String (s), juce::Rectangle<float> (x0, yMid - 7.0f, w, 14.0f), j, false);
    }

    void textAt (juce::Graphics& g, const std::string& s, float x, float yMid, juce::Justification j = juce::Justification::centredLeft)
    {
        textAtW (g, s, x, yMid, widthOf (g.getCurrentFont(), s), j);
    }

    juce::MouseCursor cursorOf (StageEditor::Cursor c)
    {
        using C = StageEditor::Cursor;
        switch (c)
        {
            case C::grab:     return juce::MouseCursor (juce::MouseCursor::DraggingHandCursor);
            case C::grabbing: return juce::MouseCursor (juce::MouseCursor::DraggingHandCursor);
            case C::ns:       return juce::MouseCursor (HandleArt::cursorFor (HandleArt::Axis::y));
            case C::ew:       return juce::MouseCursor (HandleArt::cursorFor (HandleArt::Axis::x));
            case C::move:     return juce::MouseCursor (HandleArt::cursorFor (HandleArt::Axis::xy));
            case C::cross:    return juce::MouseCursor (juce::MouseCursor::CrosshairCursor);
            case C::pointer:  return juce::MouseCursor (juce::MouseCursor::PointingHandCursor);
            case C::normal:   break;
        }
        return juce::MouseCursor (juce::MouseCursor::NormalCursor);
    }

    constexpr float kPlateWrap = 270.0f, kLineH = 13.0f;
}

StageEditor::Slot::Slot (Processor& p, const char* id, std::function<void()> changed) : bind (p, id, std::move (changed)) {}

StageEditor::StageEditor (UiContext& ctx)
    : ctx_ (ctx),
      atMs_ (ctx.proc, "envAttackMs", [this] { paramChanged(); }),
      atLv_ (ctx.proc, "envAttackLevel", [this] { paramChanged(); }),
      hdMs_ (ctx.proc, "envSustainMs", [this] { paramChanged(); }),
      hdLv_ (ctx.proc, "envSustainLevel", [this] { paramChanged(); }),
      rel_ (ctx.proc, "envReleaseMs", [this] { paramChanged(); })
{
    setWantsKeyboardFocus (true);
    setOpaque (false);
    syncFromProcessor();
    ctx_.anim.addOnFrame (this);
}

StageEditor::~StageEditor()
{
    ctx_.anim.removeOnFrame (this);
    ctx_.anim.want (&growTag_, false);
    stopTimer();
    closeGesture();
}

// ---------------------------------------------------------------- inputs

void StageEditor::setGeom (const bd::uimath::StageGeom& g, bool)
{
    const bool resize = g.W != geom_.W || g.H != geom_.H;
    geom_ = g;
    model_.setGeom (g);
    if (resize || help_)
        repaint();
    rehover();
}

void StageEditor::setThMs (double ms)
{
    model_.setThMs (ms);
}

void StageEditor::setSnap (bool on)
{
    model_.setSnap (on);
    rehover();
}

void StageEditor::setTrigger (bool on)
{
    if (trigger_ == on && model_.trigger() == on)
        return;
    trigger_ = on;
    model_.setTrigger (on);
    if (help_)
        repaint();
    rehover();
}

// The env* parameters own the attack, the hold and the release time (C2): the same rule as specFromValues4 (a hold not at
// least 1 ms after the attack sits at attack + 1 ms).
CurveEdit::State StageEditor::withParams (CurveEdit::State s) const
{
    if (s.amp.size() >= 3)
    {
        auto& a = s.amp[1];
        a.t = atMs_.bind.plain();
        a.v = atLv_.bind.plain();
        auto& z = s.amp.back();
        z.t = std::max (hdMs_.bind.plain(), a.t + CurveEdit::kEnvGapMs);
        z.v = hdLv_.bind.plain();
    }
    s.relMs = rel_.bind.plain();
    return s;
}

void StageEditor::setCurves (const SoundSpec& sp)
{
    if (model_.dragging() || num_.active)
    {
        pending_ = true;
        return;
    }
    CurveEdit::State s = model_.state();
    s.pitch = sp.pitch;
    s.amp = sp.amp;
    s.hold = static_cast<int> (sp.amp.size()) - 1;
    s.relC = sp.release.c;
    s.relPts = sp.release.pts;
    s.length = sp.length;
    s = withParams (std::move (s));
    sentPitch_ = sp.pitch;
    sentAmp_ = sp.amp;
    sentHold_ = sp.ampHold;
    sentRelC_ = sp.release.c;
    sentRelPts_ = sp.release.pts;
    if (s == model_.state())
        return;
    model_.setState (s);
    rehover();
}

void StageEditor::setStageView (StageView* v)
{
    view_ = v;
    haveStates_ = false;
    refreshStates();
}

void StageEditor::syncFromProcessor()
{
    setCurves (ctx_.proc.curves());
}

void StageEditor::paramChanged()
{
    if (applying_)
        return;
    if (model_.dragging() || num_.active)
    {
        pending_ = true;
        return;
    }
    const CurveEdit::State s = withParams (model_.state());
    if (s == model_.state())
        return;
    model_.setState (s);
    rehover();
}

// ---------------------------------------------------------------- applying a change

CurveEdit::Mods StageEditor::modsOf (const juce::ModifierKeys& m)
{
    return { m.isShiftDown(), m.isAltDown() };
}

bool StageEditor::curvesDiffer (const CurveEdit::Change& c) const
{
    return c.pitch != sentPitch_ || c.amp != sentAmp_ || c.hold != sentHold_ || c.relC != sentRelC_ || c.relPts != sentRelPts_;
}

void StageEditor::openGesture()
{
    if (open_)
        return;
    open_ = true;
    ctx_.begin();
}

void StageEditor::closeGesture()
{
    applying_ = true;
    for (Slot* s : { &atMs_, &atLv_, &hdMs_, &hdLv_, &rel_ })
        if (s->open)
        {
            s->open = false;
            s->bind.end();
        }
    applying_ = false;
    if (open_)
    {
        open_ = false;
        ctx_.end();
    }
}

void StageEditor::setSlot (Slot& s, double plain)
{
    if (! s.open)
    {
        s.open = true;
        s.bind.begin();
    }
    s.bind.set (plain);
}

// One result of the model. Nothing is sent when nothing changed (a hover never gets here). The whole amp goes to
// setCurves whenever it differs from what the processor holds (so curves() is the picture; the release points go along),
// the numbers the parameters own go to their rows. A drag keeps its history step open (keepOpen) until the mouse up.
void StageEditor::apply (const CurveEdit::Change& c, bool keepOpen)
{
    if (! c.message.empty())
        say (c.message);
    if (c.changed)
    {
        openGesture();
        applying_ = true;
        if (curvesDiffer (c))
        {
            ctx_.proc.setCurves (c.pitch, c.amp, c.hold, c.relC, c.relPts);
            sentPitch_ = c.pitch;
            sentAmp_ = c.amp;
            sentHold_ = c.hold;
            sentRelC_ = c.relC;
            sentRelPts_ = c.relPts;
        }
        if (c.attackMs)
            setSlot (atMs_, *c.attackMs);
        if (c.attackLevel)
            setSlot (atLv_, *c.attackLevel);
        if (c.holdMs)
            setSlot (hdMs_, *c.holdMs);
        if (c.holdLevel)
            setSlot (hdLv_, *c.holdLevel);
        if (c.relMs)
            setSlot (rel_, *c.relMs);
        applying_ = false;
        if (model_.dragging() || num_.active)
            setLive (true);
    }
    if (! keepOpen)
        closeGesture();
    refreshStates();
}

void StageEditor::setLive (bool on)
{
    if (live_ == on)
        return;
    live_ = on;
    if (onLive)
        onLive (on);
}

// A message: on the plate and in the hint line, both for kMessageMs.
void StageEditor::say (const std::string& text)
{
    flash_ = text;
    flashUntil_ = ctx_.anim.nowMs() + kMessageMs;
    hint (text);
    refreshStates();
}

// The hint line of StageView shows text for kMessageMs (from now; the same text again only moves the end), then rests.
void StageEditor::hint (const std::string& text)
{
    if (text.empty())
        return;
    hintUntil_ = ctx_.anim.nowMs() + kMessageMs;
    if (text != hint_)
    {
        hint_ = text;
        if (view_ != nullptr)
            view_->setHintMessage (juce::String (hint_));
    }
    armTimer();
}

// The limit a drag pushes against now: StageView marks it; its words (when there are any) go to the hint line.
void StageEditor::showLimit (const CurveEdit::EnvLimit& lim)
{
    const int which = lim.side == 0 ? -1 : lim.which, side = which < 0 ? 0 : lim.side;
    if (which != limitWhich_ || side != limitSide_)
    {
        limitWhich_ = which;
        limitSide_ = side;
        if (view_ != nullptr)
            view_->setEnvLimit (which, side);
    }
    if (which >= 0)
        hint (lim.text);
}

// One timer for the plate message and the hint line: it fires at the nearest end still ahead.
void StageEditor::armTimer()
{
    const double now = ctx_.anim.nowMs();
    double next = 0;
    for (const double until : { flash_.empty() ? 0.0 : flashUntil_, hint_.empty() ? 0.0 : hintUntil_ })
        if (until > now && (next == 0 || until < next))
            next = until;
    if (next > 0)
        startTimer (static_cast<int> (std::ceil (next - now)) + 50);
    else
        stopTimer();
}

std::string StageEditor::hintForTest() const
{
    return hint_;   // what was handed to StageView::setHintMessage and not cleared yet
}

std::string StageEditor::message() const
{
    return ctx_.anim.nowMs() < flashUntil_ ? flash_ : std::string();
}

void StageEditor::timerCallback()
{
    stopTimer();
    refreshStates();
    armTimer();   // the other end, if one is still ahead
}

// ---------------------------------------------------------------- the numbers of the top row (part3:249-262, 300-312)

double StageEditor::numValue (const CurveEdit::State& s, int id) const
{
    if (s.amp.size() < 3)
        return 0.0;
    switch (id)
    {
        case 0: return s.amp[1].t;
        case 1: return s.amp[1].v;
        case 2: return s.amp.back().t;
        case 3: return s.amp.back().v;
        default: return s.relMs;
    }
}

// The state with one number set, inside its limits: a time between its shown neighbours (1 ms apart, part3 tLim), a level
// 0..1 (the attack at least 0.01), the release 0.5..4000. L6: the hold and the release keep the whole sound within
// CurveEdit::kSoundMax; a value of `from` that is already past it (an old project) is not pulled back, it only may not grow.
CurveEdit::State StageEditor::numState (const CurveEdit::State& from, int id, double value) const
{
    CurveEdit::State s = from;
    const int n = static_cast<int> (s.amp.size());
    if (n < 3)
        return s;
    const double gap = CurveEdit::kEnvGapMs;
    const double ta = s.amp[1].t, ts = s.amp.back().t;
    double next = ts, prev = ta;   // the nearest shown extra dots (C2: only those between attack + 1 and hold - 1 show)
    for (int i = 2; i < n - 1; ++i)
    {
        const double t = s.amp[static_cast<std::size_t> (i)].t;
        if (CurveEdit::extraPlays (t, ta, ts))
        {
            next = std::min (next, t);
            prev = std::max (prev, t);
        }
    }
    switch (id)
    {
        case 0:
        {
            const double lo = CurveEdit::kAttackMin, hi = std::max (lo, std::min (CurveEdit::kAttackMax, next - gap));
            s.amp[1].t = std::clamp (value, lo, hi);
            break;
        }
        case 1: s.amp[1].v = std::clamp (value, CurveEdit::kAttackLevelMin, 1.0); break;
        case 2:
        {
            const double cap = std::min (CurveEdit::kHoldMax, CurveEdit::kSoundMax - std::max (s.relMs, CurveEdit::kRelMin));
            const double lo = prev + gap, hi = std::max ({ lo, cap, ts });
            s.amp.back().t = std::clamp (value, lo, hi);
            break;
        }
        case 3: s.amp.back().v = std::clamp (value, 0.0, 1.0); break;
        default:
        {
            const double cap = std::min (CurveEdit::kRelEnvMax, CurveEdit::kSoundMax - ts);
            s.relMs = std::clamp (value, CurveEdit::kRelMin, std::max ({ CurveEdit::kRelMin, cap, from.relMs }));
            break;
        }
    }
    return s;
}

CurveEdit::Change StageEditor::changeTo (const CurveEdit::State& before, const CurveEdit::State& after) const
{
    CurveEdit::Change c;
    c.changed = ! (before == after);
    c.pitch = after.pitch;
    c.amp = after.amp;
    c.hold = after.hold;
    c.relC = after.relC;
    c.relPts = after.relPts;
    if (before.relMs != after.relMs)
        c.relMs = after.relMs;
    if (before.amp.size() >= 3 && after.amp.size() >= 3)
    {
        if (before.amp[1].t != after.amp[1].t)
            c.attackMs = after.amp[1].t;
        if (before.amp[1].v != after.amp[1].v)
            c.attackLevel = after.amp[1].v;
        if (before.amp.back().t != after.amp.back().t)
            c.holdMs = after.amp.back().t;
        if (before.amp.back().v != after.amp.back().v)
            c.holdLevel = after.amp.back().v;
    }
    return c;
}

CurveEdit::Change StageEditor::setNum (int id, double value)
{
    const CurveEdit::State before = model_.state();
    const CurveEdit::State after = numState (before, id, value);
    const auto c = changeTo (before, after);
    if (c.changed)
        model_.setState (after);
    return c;
}

// ---------------------------------------------------------------- what is under the pointer (part3 envHit)

StageEditor::Over StageEditor::overAt (juce::Point<float> p) const
{
    Over o;
    if (help_)
    {
        o.kind = Over::Kind::help;
        return o;
    }
    if (p.y < 30.0f && p.x > static_cast<float> (geom_.W) - 36.0f)
    {
        o.kind = Over::Kind::q;
        return o;
    }
    const auto h = model_.hitTest (p, modsOf (mods_));
    if (h.kind == Kind::dot || h.kind == Kind::rHandle || h.kind == Kind::rPoint || h.kind == Kind::bend)
    {
        o.kind = Over::Kind::model;
        o.hit = h;
        return o;
    }
    if (view_ != nullptr)
    {
        const auto nums = view_->numRects();
        for (int k = 0; k < 5; ++k)
            if (nums[static_cast<std::size_t> (k)].contains (p))
                return { Over::Kind::num, k, {} };
        const auto bands = view_->bandRects();
        for (int k = 0; k < 4; ++k)
            if (k != 1 && bands[static_cast<std::size_t> (k)].contains (p))   // the fall (band 1) has no words and no plate
                return { Over::Kind::band, k, {} };
    }
    if (h.kind == Kind::line || h.kind == Kind::rLine || h.kind == Kind::empty)
    {
        o.kind = Over::Kind::model;
        o.hit = h;
    }
    return o;
}

StageEditor::Over StageEditor::current() const
{
    return model_.dragging() || num_.active ? press_ : hover_;
}

// ---------------------------------------------------------------- pointer

bool StageEditor::hitTest (int, int) { return true; }

void StageEditor::mouseMove (const juce::MouseEvent& e)
{
    mouse_ = e.position;
    mods_ = e.mods;
    hover_ = overAt (e.position);
    refreshStates();
}

void StageEditor::mouseExit (const juce::MouseEvent&)
{
    if (model_.dragging() || num_.active)
        return;
    mouse_.reset();
    hover_ = {};
    refreshStates();
}

void StageEditor::modifierKeysChanged (const juce::ModifierKeys& m)
{
    if (! mouse_ || model_.dragging() || num_.active)
        return;
    mods_ = m;
    rehover();
}

void StageEditor::rehover()
{
    hover_ = mouse_ && ! model_.dragging() && ! num_.active ? overAt (*mouse_) : Over {};
    refreshStates();
}

void StageEditor::setHelp (bool on)
{
    if (help_ == on)
        return;
    help_ = on;
    repaint();
    rehover();
}

void StageEditor::mouseDown (const juce::MouseEvent& e)
{
    mouse_ = e.position;
    mods_ = e.mods;
    if (model_.dragging() || num_.active)
        return;
    grabKeyboardFocus();
    if (help_)   // part3:324: any click closes the help
    {
        setHelp (false);
        return;
    }
    const auto m = modsOf (e.mods);
    const auto o = overAt (e.position);
    if (e.mods.isPopupMenu())   // right-click or ctrl-click: the menu of an amp handle
    {
        if (o.kind == Over::Kind::model && o.hit.kind == Kind::dot && o.hit.env == Env::amp && o.hit.direct)
        {
            model_.press (e.position, m);   // selects the dot ...
            model_.release();               // ... and starts no gesture
            refreshStates();
            openMenu (o.hit.index);
        }
        else if (o.kind == Over::Kind::model && o.hit.kind == Kind::rPoint)
            openMenu (kMenuRel + o.hit.index);   // a release point is not selected (Del acts on the hover)
        return;
    }
    if (! e.mods.isLeftButtonDown())
        return;
    if (o.kind == Over::Kind::q)
    {
        setHelp (true);
        return;
    }
    press_ = o;
    lastDrag_ = e.position;
    way_ = HandleArt::Axis::none;
    if (o.kind == Over::Kind::num)
    {
        num_ = { true, o.id, e.position.y, model_.state() };
        refreshStates();
        return;
    }
    apply (model_.press (e.position, m), model_.dragging());
}

void StageEditor::mouseDrag (const juce::MouseEvent& e)
{
    mouse_ = e.position;
    mods_ = e.mods;
    if (num_.active)
    {
        // part3 dragTo 'num': up = more; the levels 1 per 200 px, the times and the release by exp (Shift: a fifth)
        const double dy = (e.position.y - num_.y0) * (e.mods.isShiftDown() ? 0.2 : 1.0);
        const double v0 = numValue (num_.start, num_.id);
        double v = v0;
        switch (num_.id)
        {
            case 0: v = rnd (v0 * std::exp (-dy * 0.04)); break;
            case 1: v = std::max (CurveEdit::kAttackLevelMin, lvl (v0 - dy / 200.0)); break;
            case 2: v = rnd (v0 * std::exp (-dy * 0.03)); break;
            case 3: v = lvl (v0 - dy / 200.0); break;
            default: v = rnd (v0 * std::exp (-dy * 0.03)); break;
        }
        way_ = HandleArt::Axis::y;
        const CurveEdit::State before = model_.state();
        const CurveEdit::State after = numState (num_.start, num_.id, v);
        const auto c = changeTo (before, after);
        if (c.changed)
            model_.setState (after);
        apply (c, true);
        return;
    }
    if (! model_.dragging())
        return;
    const auto d = e.position - lastDrag_;
    lastDrag_ = e.position;
    const auto k = press_.hit.kind;
    if (k == Kind::rHandle)
        way_ = HandleArt::Axis::x;
    else if (k == Kind::bend)
        way_ = HandleArt::Axis::y;
    else if (d.x != 0.0f || d.y != 0.0f)
        way_ = std::abs (d.x) >= std::abs (d.y) ? HandleArt::Axis::x : HandleArt::Axis::y;
    const auto c = model_.drag (e.position, modsOf (e.mods));
    apply (c, model_.dragging());
    showLimit (model_.dragging() ? c.limit : CurveEdit::EnvLimit {});
    updateGrow();
}

// L6: the hand pushes the right edge with the hold or the release: the axis grows, the node follows the edge; the hand back
// inside (or the sound limit reached, the drag over) stops it. Frames are wanted only while it grows.
void StageEditor::updateGrow()
{
    const bool on = model_.pushingEdge() && view_ != nullptr && geom_.V < kGrowMaxV;
    if (on == grow_)
        return;
    grow_ = on;
    growLast_ = ctx_.anim.nowMs();
    ctx_.anim.want (&growTag_, on);
}

void StageEditor::onFrame (double nowMs)
{
    if (! grow_)
        return;
    if (! model_.pushingEdge() || view_ == nullptr)
    {
        updateGrow();
        return;
    }
    const double dt = std::clamp (nowMs - growLast_, 0.0, 100.0);   // a stalled frame does not jump the axis
    growLast_ = nowMs;
    view_->growView (std::min (kGrowMaxV, geom_.V * std::pow (kGrowPerSec, dt / 1000.0)));   // -> setGeom: the model rebases
    const auto c = model_.follow();
    apply (c, true);
    showLimit (c.limit);
    updateGrow();
}

void StageEditor::mouseUp (const juce::MouseEvent& e)
{
    mouse_ = e.position;
    mods_ = e.mods;
    if (model_.dragging() || num_.active)
        endDrag();
}

void StageEditor::endDrag()
{
    if (model_.dragging())
        model_.release();
    updateGrow();
    num_.active = false;
    closeGesture();
    setLive (false);
    showLimit ({});   // the mark goes with the hand; its words stay their time in the hint line
    way_ = HandleArt::Axis::none;
    if (pending_)
    {
        pending_ = false;
        syncFromProcessor();
    }
    rehover();
}

void StageEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    mouse_ = e.position;
    mods_ = e.mods;
    if (e.mods.isPopupMenu() || help_ || model_.dragging() || num_.active)
        return;
    const auto o = overAt (e.position);
    if (o.kind == Over::Kind::num)   // part3:343: a number goes back to its default
        apply (setNum (o.id, kNumDefault[static_cast<std::size_t> (o.id)]), false);
    else if (o.kind == Over::Kind::model || o.kind == Over::Kind::none)
        apply (model_.doubleClick (e.position, modsOf (e.mods)), false);
    rehover();
}

void StageEditor::cancelDrag()
{
    if (num_.active)
    {
        const CurveEdit::State before = model_.state();
        const auto c = changeTo (before, num_.start);
        if (c.changed)
            model_.setState (num_.start);
        num_.active = false;
        apply (c, false);
    }
    else
        apply (model_.cancel(), false);
    updateGrow();
    setLive (false);
    showLimit ({});
    way_ = HandleArt::Axis::none;
    if (pending_)
    {
        pending_ = false;
        syncFromProcessor();
    }
    rehover();
}

// ---------------------------------------------------------------- the plate (part3 plateText / drawEnvPlate)

StageEditor::Plate StageEditor::plateOf (const Over& o) const
{
    const auto& s = model_.state();
    if (s.amp.size() < 3)
        return {};
    const auto& a = s.amp[1];
    const auto& z = s.amp.back();
    const int n = static_cast<int> (s.amp.size());
    const bool note = ! trigger_, mu = z.v < 0.005;
    const double r = s.relMs;
    switch (o.kind)
    {
        case Over::Kind::none:
        case Over::Kind::help:
            return {};
        case Over::Kind::q:
            return { "how the envelope works", { "click: attack, hold, release in 3 steps." }, {} };
        case Over::Kind::band:
        {
            switch (o.id)
            {
                case 0:
                    return { "attack  " + fms (a.t) + "  " + pct (a.v),
                             { "from silence up to " + pct (a.v) + " in " + fms (a.t) + "."
                               + (a.t <= 0.5 ? " 0.5 ms is the shortest: the sound always comes in at least that long, so there is no click." : "") }, {} };
                case 2:
                    return { "hold  " + fms (z.t) + "  " + pct (z.v),
                             { note ? (mu ? "the fall lands at 0% after " + fms (z.t) + ": the sound ends there by itself, a held key adds nothing. raise hold to keep the sound while the key is down."
                                          : "the fall lands at " + pct (z.v) + " after " + fms (z.t) + ", and the sound stays there for as long as the key is held.")
                                    : "trigger: the fall lands at " + pct (z.v) + " after " + fms (z.t) + ". the key does not matter, the release follows at once." }, {} };
                case 3:
                    return { "release  " + fms (r),
                             { "when the key goes up, the sound fades from where it is to exactly 0 in " + fms (r) + "."
                               + (note ? "" : " trigger: it follows hold at once.")
                               + (r < 3 ? " every end fades at least 0.5 ms: no click." : "") }, {} };
                default:   // the fall has no words and no plate
                    return {};
            }
        }
        case Over::Kind::num:
        {
            static const char* const lines[] = {
                "how long the sound takes to come in: 0.5 ms (the shortest) to 2000 ms.",
                "how loud the peak of the attack is: 1 to 100%.",
                "when the fall lands on hold: up to 3000 ms. hold + release: the whole sound, up to 4 s.",
                "the level the sound stays at while the key is down: 0 to 100%. at 0 the sound ends by itself.",
                "how long the fade to exactly 0 takes after key up: 0.5 ms (the shortest, no click) up to what fits in 4 s with hold." };
            const std::string heads[] = { "attack  " + fms (a.t), "attack peak  " + pct (a.v), "hold  " + fms (z.t),
                                          "hold level  " + pct (z.v), "release  " + fms (r) };
            const auto k = static_cast<std::size_t> (std::clamp (o.id, 0, 4));
            return { heads[k], { lines[k] }, "drag up / down  /  double-click: default" };
        }
        case Over::Kind::model:
            break;
    }

    const auto& h = o.hit;
    if (h.env == Env::pitch || h.kind == Kind::empty)
    {
        const std::string t = mouse_ ? model_.readout (*mouse_, modsOf (mods_)) : std::string();
        if (t.empty())
            return {};
        return { t, {}, h.kind == Kind::dot ? "drag  /  double-click or del: remove" : std::string() };
    }
    switch (h.kind)
    {
        case Kind::line:
        case Kind::rLine:
            return { "the line", { "double-click: add a point here (up to " + std::to_string (CurveEdit::kMaxExtra) + " extra, now "
                                   + std::to_string (model_.extraAll()) + ")." }, {} };
        case Kind::bend:
        {
            const int ri = h.index - n;   // n + i: the release segment that leaves release point i
            const double c = h.index == n - 1 ? s.relC
                           : h.index >= n ? (ri < static_cast<int> (s.relPts.size()) ? s.relPts[static_cast<std::size_t> (ri)].c : 0.0)
                                          : s.amp[static_cast<std::size_t> (std::clamp (h.index, 0, n - 1))].c;
            const bool rel = h.index >= n - 1;
            const std::string name = h.index == 0 ? "attack" : rel ? "release" : "fall";
            return { "bend of the " + name + "  " + bendWord (c),
                     { std::string ("bends this segment: ")
                       + (c < -0.03 ? "the change comes early, then slows (the kick shape)." : c > 0.03 ? "the change comes late, then speeds up." : "a straight line.") },
                     "drag up / down: bend  /  double-click: straight" };
        }
        case Kind::rHandle:
            return { "release  " + fms (r),
                     { note ? "after the key goes up the sound fades from where it is to exactly 0 in " + fms (r) + ". sideways only: from 0.5 ms, the whole sound up to 4 s."
                            : "trigger: the sound fades to exactly 0 in " + fms (r) + " right after hold. sideways only: from 0.5 ms, the whole sound up to 4 s." },
                     "drag sideways  /  always stays" };
        case Kind::rPoint:
        {
            if (h.index < 0 || h.index >= static_cast<int> (s.relPts.size()))
                return {};
            const auto& d = s.relPts[static_cast<std::size_t> (h.index)];
            return { "point  +" + fms (d.u * r) + "  " + pct (z.v * d.k), { "a point you added on the release: drag it to shape the fade." },
                     "drag  /  double-click or del: remove" };
        }
        case Kind::dot:
        {
            if (h.index == 1)
                return { "attack  " + fms (a.t) + "  " + pct (a.v),
                         { "how the sound comes in: sideways = how fast (0.5 to 2000 ms), up / down = how loud the peak is." },
                         "drag  /  always stays" };
            if (h.index == n - 1)
            {
                Plate p { "hold  " + fms (z.t) + "  " + pct (z.v),
                          { note ? (mu ? "the level is 0%, so the sound ends by itself and a held key adds nothing: drag up to keep the sound while the key is down."
                                       : "the sound stays at " + pct (z.v) + " for as long as you hold the key; let go and the release starts from here.")
                                 : "the fall lands here. trigger: the key does not matter, the release follows at once." },
                          "drag  /  always stays" };
                if (note)
                    p.lines.push_back ("sideways = when the fall lands (up to 3000 ms, the whole sound up to 4 s), up / down = the level.");
                return p;
            }
            if (h.index > 1 && h.index < n - 1)
            {
                const auto& d = s.amp[static_cast<std::size_t> (h.index)];
                return { "point  " + fms (d.t) + "  " + pct (d.v), { "a point you added: drag it to shape the fall." },
                         "drag  /  double-click or del: remove" };
            }
            return {};
        }
        default:
            return {};
    }
}

std::optional<juce::Point<float>> StageEditor::anchorOf (const Over& o) const
{
    const auto f = [] (juce::Point<double> p) { return juce::Point<float> (static_cast<float> (p.x), static_cast<float> (p.y)); };
    switch (o.kind)
    {
        case Over::Kind::q:
            return juce::Point<float> (static_cast<float> (geom_.W) - 20.0f, 18.0f);
        case Over::Kind::num:
            if (view_ != nullptr)
            {
                const auto r = view_->numRects()[static_cast<std::size_t> (std::clamp (o.id, 0, 4))];
                return juce::Point<float> (r.getX(), r.getBottom());
            }
            return std::nullopt;
        case Over::Kind::band:
            if (view_ != nullptr)
                return juce::Point<float> (view_->bandRects()[static_cast<std::size_t> (std::clamp (o.id, 0, 3))].getX(),
                                           static_cast<float> (geom_.WB));
            return std::nullopt;
        case Over::Kind::model:
            switch (o.hit.kind)
            {
                case Kind::dot:
                {
                    const auto sel = model_.selection();
                    const int i = model_.dragging() && sel && sel->env == o.hit.env ? sel->index : o.hit.index;
                    return f (model_.dotPos (o.hit.env, i));
                }
                case Kind::rHandle:
                    return f (model_.rHandlePos());
                case Kind::rPoint:
                    return f (model_.relPtPos (o.hit.index));
                case Kind::bend:
                    if (o.hit.env == Env::amp)
                        if (const auto b = model_.bendPos (Env::amp, o.hit.index))
                            return f (*b);
                    break;
                default:
                    break;
            }
            return mouse_;
        case Over::Kind::none:
        case Over::Kind::help:
            break;
    }
    return std::nullopt;
}

StageEditor::Plate StageEditor::plate() const
{
    if (help_)
        return {};
    const auto o = current();
    if (const auto m = message(); ! m.empty())
    {
        if (anchorOf (o) || model_.selection() || mouse_)
            return { m, {}, {} };
        return {};
    }
    return plateOf (o);
}

// The wrap measures whole lines, so it is not cheap: it is done again only when the plate changed.
const StageEditor::PlateLayout& StageEditor::layoutOf (const Plate& pl) const
{
    if (layout_.key == pl && layout_.count > 0)
        return layout_;
    const auto font = plateFont();
    PlateLayout n;
    n.key = pl;
    n.headW = widthOf (font, pl.head);
    n.w = n.headW;
    n.count = 1;
    for (const auto& l : pl.lines)
        for (auto& s : wrap (font, l, kPlateWrap))
        {
            const float sw = widthOf (font, s);
            n.w = std::max (n.w, sw);
            n.widths.push_back (sw);
            n.rows.push_back (std::move (s));
            ++n.count;
        }
    if (! pl.hint.empty())
    {
        n.hintW = widthOf (font, pl.hint);
        n.w = std::max (n.w, n.hintW);
        ++n.count;
    }
    layout_ = std::move (n);
    return layout_;
}

juce::Rectangle<float> StageEditor::plateBox (const Plate& pl) const
{
    if (pl.empty())
        return {};
    const auto o = current();
    auto a = anchorOf (o);
    if (! a)
    {
        if (const auto s = model_.selection())
        {
            const auto q = model_.dotPos (s->env, s->index);
            a = juce::Point<float> (static_cast<float> (q.x), static_cast<float> (q.y));
        }
        else
            a = mouse_;
    }
    if (! a)
        return {};
    const auto& lay = layoutOf (pl);
    const float w = lay.w + 16.0f;
    const float hh = static_cast<float> (lay.count) * kLineH + 8.0f;
    const float W = static_cast<float> (geom_.W), WB = static_cast<float> (geom_.WB);
    float x = a->x + 14.0f, y = a->y + 14.0f;
    if (x + w > W - 6.0f)
        x = a->x - 14.0f - w;
    if (y + hh > WB - 6.0f)
        y = a->y - 14.0f - hh;
    x = std::clamp (x, 4.0f, std::max (4.0f, W - w - 4.0f));
    y = std::max (y, 28.0f);
    if (o.kind == Over::Kind::band && message().empty())
    {
        x = std::clamp (a->x - 2.0f, 4.0f, std::max (4.0f, W - w - 4.0f));
        y = WB - hh - 12.0f;
    }
    return { x, y, w, hh };
}

juce::Rectangle<float> StageEditor::plateRect() const
{
    return plateBox (plate());
}

// ---------------------------------------------------------------- the states handed to StageView, repaints, the cursor

std::optional<double> StageEditor::activeDotT() const
{
    const auto o = current();
    if (o.kind != Over::Kind::model || o.hit.kind != Kind::dot)
        return std::nullopt;
    const auto sel = model_.selection();
    const Env e = o.hit.env;
    const int i = model_.dragging() && sel && sel->env == e ? sel->index : o.hit.index;
    const auto& pts = e == Env::amp ? model_.state().amp : model_.state().pitch;
    if (i < 0 || i >= static_cast<int> (pts.size()))
        return std::nullopt;
    return pts[static_cast<std::size_t> (i)].t;
}

juce::Rectangle<int> StageEditor::guideRect (double t) const
{
    return { static_cast<int> (std::floor (geom_.xOf (t))) - 1, static_cast<int> (geom_.PT), 4, static_cast<int> (geom_.PB - geom_.PT) + 1 };
}

void StageEditor::refreshStates()
{
    // the hint line rests again once its message has had its time (the timer gets here; so does any event before it)
    if (! hint_.empty() && ctx_.anim.nowMs() >= hintUntil_)
    {
        hint_.clear();
        if (view_ != nullptr)
            view_->setHintMessage ({});
    }
    // the dots (S:718): rest 0, hover 1, selected 2, selected + hover 3
    StageView::DotStates ns;
    const auto o = current();
    const bool dragging = model_.dragging() || num_.active;
    std::optional<CurveEdit::Selection> hot;
    if (o.kind == Over::Kind::model && o.hit.kind == Kind::dot)
        hot = model_.dragging() && model_.selection() ? model_.selection() : CurveEdit::Selection { o.hit.env, o.hit.index };
    const auto sel = model_.selection();
    for (int env = 0; env < 2; ++env)
    {
        const auto e = env == 0 ? Env::amp : Env::pitch;
        auto& arr = env == 0 ? ns.amp : ns.pitch;
        for (int i = 0; i < 8; ++i)
        {
            const bool isSel = sel && sel->env == e && sel->index == i;
            const bool isHot = hot && hot->env == e && hot->index == i;
            arr[static_cast<std::size_t> (i)] = static_cast<std::uint8_t> (isSel ? (isHot ? 3 : 2) : isHot ? 1 : 0);
        }
    }

    // the handle under the hand or in it (C10): its HandleArt state and, while dragging, the way it goes
    if (o.kind == Over::Kind::model)
    {
        const int n = static_cast<int> (model_.state().amp.size());
        using SK = StageView::Kind;
        StageView::DotStates::Hot hh;
        const auto& h = o.hit;
        if (h.kind == Kind::dot)
        {
            hh.index = hot ? hot->index : h.index;
            hh.kind = h.env == Env::pitch ? SK::pitch : hh.index == 1 ? SK::attack : hh.index == n - 1 ? SK::hold : SK::mid;
        }
        else if (h.kind == Kind::rHandle)
        {
            hh.kind = SK::release;
            hh.index = n - 1;
        }
        else if (h.kind == Kind::rPoint)
        {
            hh.kind = SK::relPoint;
            hh.index = h.index;
        }
        else if (h.kind == Kind::bend && h.env == Env::amp)
        {
            // CurveEdit: n + i = the segment that leaves release point i; StageView numbers it kRelBendBase + i
            hh.kind = SK::bend;
            hh.index = h.index >= n ? StageView::kRelBendBase + (h.index - n) : h.index;
        }
        if (hh.kind != SK::none)
        {
            hh.state = dragging ? HandleArt::State::drag : HandleArt::State::hover;
            hh.active = dragging ? way_ : HandleArt::Axis::none;
            ns.env = hh;
        }
    }
    ns.num = o.kind == Over::Kind::num ? o.id : -1;
    ns.band = o.kind == Over::Kind::band ? o.id : -1;
    if (! haveStates_ || ! (ns == states_))
    {
        states_ = ns;
        haveStates_ = true;
        if (view_ != nullptr)
            view_->setDotStates (ns);
    }

    // the guide of the active dot (S:735)
    const auto gt = activeDotT();
    if (gt != guideOld_)
    {
        if (guideOld_)
            repaint (guideRect (*guideOld_));
        if (gt)
            repaint (guideRect (*gt));
        guideOld_ = gt;
    }

    // the "?" lights under the hand
    if (const bool q = o.kind == Over::Kind::q; q != qHotOld_)
    {
        qHotOld_ = q;
        repaint (helpButtonRect().expanded (3.0f).getSmallestIntegerContainer());
    }

    // the plate
    const auto pl = plate();
    const auto pr = pl.empty() ? juce::Rectangle<int>() : plateBox (pl).getSmallestIntegerContainer().expanded (1);
    if (pr != plateOld_ || ! (pl == plateTextOld_))
    {
        repaint (plateOld_);
        repaint (pr);
        plateOld_ = pr;
        plateTextOld_ = pl;
    }
    refreshCursor();
}

void StageEditor::refreshCursor()
{
    Cursor c = Cursor::normal;
    const auto o = current();
    switch (o.kind)
    {
        case Over::Kind::q:   c = Cursor::pointer; break;
        case Over::Kind::num: c = Cursor::ns; break;
        case Over::Kind::model:
            switch (o.hit.kind)
            {
                case Kind::dot:     c = Cursor::move; break;
                case Kind::rHandle: c = Cursor::ew; break;
                case Kind::rPoint:  c = Cursor::move; break;
                case Kind::bend:    c = Cursor::ns; break;
                case Kind::line:
                case Kind::rLine:   c = Cursor::pointer; break;
                case Kind::empty:   c = Cursor::cross; break;
                default:            break;
            }
            break;
        case Over::Kind::band:
        case Over::Kind::help:
        case Over::Kind::none:
            break;
    }
    if (c == cursor_)
        return;
    cursor_ = c;
    setMouseCursor (cursorOf (c));
}

void StageEditor::resized()
{
    repaint();
}

// ---------------------------------------------------------------- painting

void StageEditor::paint (juce::Graphics& g)
{
    const auto clip = g.getClipBounds();

    // the guide of the active dot: dashed, #444 (S:735)
    if (const auto gt = activeDotT(); gt && ! help_)
        if (clip.intersects (guideRect (*gt)))
        {
            const float x = std::floor (static_cast<float> (geom_.xOf (*gt))) + 0.5f;
            const float dash[] = { 3.0f, 3.0f };
            g.setColour (juce::Colour (0xff444444));
            g.drawDashedLine (juce::Line<float> (x, static_cast<float> (geom_.PT), x, static_cast<float> (geom_.PB)), dash, 2, 1.0f);
        }

    if (help_)
        paintHelp (g);
    else
        paintPlate (g);
    paintQ (g);
}

juce::Rectangle<float> StageEditor::helpButtonRect() const
{
    return { static_cast<float> (geom_.W) - 28.0f, 10.0f, 16.0f, 16.0f };
}

// part3:131-133: the "?" toggle
void StageEditor::paintQ (juce::Graphics& g) const
{
    const auto r = helpButtonRect();
    if (! g.getClipBounds().toFloat().intersects (r.expanded (2.0f)))
        return;
    const auto amp = colourOf (Hue::amp);
    const bool q = help_ || current().kind == Over::Kind::q;
    g.setColour (juce::Colours::black);
    g.fillEllipse (r);
    g.setColour (help_ ? amp : q ? grey::t2 : juce::Colour (0xff444444));
    g.drawEllipse (r, 1.2f);
    g.setFont (plateFont());
    g.setColour (help_ ? amp : grey::t2);
    textAt (g, "?", r.getCentreX(), r.getCentreY() + 0.5f, juce::Justification::centred);
}

void StageEditor::paintPlate (juce::Graphics& g) const
{
    const auto pl = plate();
    if (pl.empty())
        return;
    const auto box = plateBox (pl);
    if (box.isEmpty() || ! g.getClipBounds().toFloat().intersects (box))
        return;
    g.setColour (juce::Colour::fromFloatRGBA (0.0f, 0.0f, 0.0f, 0.95f));
    g.fillRect (box);
    g.setColour (grey::dim);
    g.drawRect (box, 1.0f);
    const auto font = plateFont();
    g.setFont (font);
    float y = box.getY() + 10.0f;
    g.setColour (grey::t1);
    const auto& lay = layoutOf (pl);
    textAtW (g, pl.head, box.getX() + 8.0f, y, lay.headW);
    g.setColour (grey::t2);
    for (std::size_t i = 0; i < lay.rows.size(); ++i)
        textAtW (g, lay.rows[i], box.getX() + 8.0f, y += kLineH, lay.widths[i]);
    if (! pl.hint.empty())
    {
        g.setColour (grey::t3);
        textAtW (g, pl.hint, box.getX() + 8.0f, y += kLineH, lay.hintW);
    }
}

// ---------------------------------------------------------------- the help (part3 drawEnvHelp)

struct StageEditor::HelpText
{
    juce::Rectangle<float> box;
    float cw = 0;
    bool note = true, mu = false;
    std::array<std::string, 3> title;
    std::array<std::vector<std::string>, 3> body;
    int rows = 0;
    std::vector<std::string> l1, l2;
};

StageEditor::HelpText StageEditor::helpText() const
{
    HelpText h;
    const auto& s = model_.state();
    if (s.amp.size() < 3)
        return h;
    const auto font = plateFont();
    const auto& a = s.amp[1];
    const auto& z = s.amp.back();
    const int ex = model_.extraCount();
    h.note = ! trigger_;
    h.mu = z.v < 0.005;
    const bool narrow = geom_.W < 700;
    const float bx = narrow ? 12.0f : static_cast<float> (geom_.PL) + 20.0f;
    const float bw = narrow ? static_cast<float> (geom_.W) - 24.0f : static_cast<float> (geom_.PR - geom_.PL) - 40.0f;
    const float by = static_cast<float> (geom_.PT) + 8.0f;
    h.cw = (bw - 32.0f) / 3.0f;
    const std::string r = fms (s.relMs);
    if (h.note)
    {
        h.title = { "press the key", "keep holding", "let go" };
        const std::string t0 = "attack: " + fms (a.t) + " up to " + pct (a.v) + ". then the line falls to hold: " + pct (z.v) + " at " + fms (z.t)
                               + (ex > 0 ? " (through " + std::to_string (ex) + " extra point" + (ex > 1 ? "s" : "") + ")" : std::string()) + ".";
        const std::string t1 = h.mu ? "hold is at 0%: the sound has ended by itself, a held key adds nothing. drag hold up to keep the sound while the key is down."
                                    : "the sound stays at " + pct (z.v) + " for as long as you hold the key, until you let go.";
        const std::string t2 = "release: the sound fades from where it is to exactly 0 in " + r
                               + ". let go before hold and it fades from that moment. the shortest fade is 0.5 ms: no click.";
        h.body = { wrap (font, t0, h.cw - 20.0f), wrap (font, t1, h.cw - 20.0f), wrap (font, t2, h.cw - 20.0f) };
    }
    else
    {
        h.title = { "press the key", "hold it", "then" };
        const std::string t0 = "attack " + fms (a.t) + " up to " + pct (a.v) + ", then the line falls to hold: " + pct (z.v) + " at " + fms (z.t) + ".";
        const std::string t1 = "the key does not matter in trigger mode: there is no wait at hold.";
        const std::string t2 = "the release follows right after hold: " + r + " to exactly 0."
                               + (h.mu ? " hold is at 0%, so the sound has ended already." : "");
        h.body = { wrap (font, t0, h.cw - 20.0f), wrap (font, t1, h.cw - 20.0f), wrap (font, t2, h.cw - 20.0f) };
    }
    for (const auto& b : h.body)
        h.rows = std::max (h.rows, static_cast<int> (b.size()));
    h.l1 = wrap (font, "the green line is the sound; the red wave under it is exactly what you hear. at the end of the release both are 0.", bw - 32.0f);
    h.l2 = wrap (font, "three nodes always stay: attack, hold and release. extra points are up to you: double-click the line or the release slope "
                       "to add one (up to "
                       + std::to_string (CurveEdit::kMaxExtra)
                       + " in all), double-click a point, right-click it or press del to remove it. the small dots bend a segment; double-click: straight. "
                         "drag the numbers up / down. drag hold or release past the right edge: the view grows, keep dragging (the whole "
                         "sound is up to 4 s). the play button in the top bar: trigger mode.",
                 bw - 32.0f);
    const float bh = 16.0f + 18.0f + 58.0f + 14.0f + static_cast<float> (h.rows) * kLineH + 14.0f
                     + static_cast<float> (h.l1.size() + h.l2.size()) * kLineH + 16.0f;
    h.box = { bx, by, bw, bh };
    return h;
}

std::vector<std::string> StageEditor::helpLinesForTest() const
{
    const auto h = helpText();
    std::vector<std::string> out;
    for (std::size_t i = 0; i < 3; ++i)
    {
        out.push_back (h.title[i]);
        out.insert (out.end(), h.body[i].begin(), h.body[i].end());
    }
    out.insert (out.end(), h.l1.begin(), h.l1.end());
    out.insert (out.end(), h.l2.begin(), h.l2.end());
    return out;
}

juce::Rectangle<float> StageEditor::helpRect() const
{
    return help_ ? helpText().box : juce::Rectangle<float>();
}

void StageEditor::paintHelp (juce::Graphics& g) const
{
    const auto h = helpText();
    if (h.box.isEmpty())
        return;
    const auto& s = model_.state();
    const auto amp = colourOf (Hue::amp);
    const auto& box = h.box;
    g.setColour (juce::Colour::fromFloatRGBA (0.0f, 0.0f, 0.0f, 0.96f));
    g.fillRect (box);
    g.setColour (grey::dim);
    g.drawRect (box, 1.0f);
    g.setFont (plateFont());

    const double th = s.amp.back().t, sg = s.amp.back().v, ta = s.amp[1].t;
    const std::array<double, 3> wd = h.note ? std::array<double, 3> { 0.5, h.mu ? 0.08 : 0.22, 0.3 } : std::array<double, 3> { 0.58, 0.0, 0.42 };
    const double sum = wd[0] + wd[1] + wd[2];
    const std::array<double, 4> cum { 0.0, wd[0] / sum, (wd[0] + wd[1]) / sum, 1.0 };
    const auto level = [&] (int part, double u) {
        if (part == 0)
            return model_.ampAt (u * th);
        if (part == 1)
            return sg;
        return model_.relLevelAt (u);   // the real release slope, with its points
    };

    for (int k = 0; k < 3; ++k)
    {
        const float x0 = box.getX() + 16.0f + static_cast<float> (k) * h.cw, w = h.cw - 20.0f, y0 = box.getY() + 16.0f;
        g.setColour (amp);
        textAt (g, std::to_string (k + 1), x0, y0);
        g.setColour (grey::t1);
        textAt (g, h.title[static_cast<std::size_t> (k)], x0 + 14.0f, y0);
        // the key: down (filled) while it is held
        const bool down = h.note ? k < 2 : k == 0;
        const juce::Rectangle<float> key (x0 + w - 26.0f, y0 - 4.0f + (down ? 4.0f : 0.0f), 26.0f, down ? 6.0f : 10.0f);
        g.setColour (down ? amp.withAlpha (0.9f) : juce::Colours::black);
        g.fillRect (key);
        g.setColour (down ? amp : grey::t3);
        g.drawRect (key.reduced (0.5f), 1.0f);

        // the glyph: the real envelope squeezed into a box, the part of this step bright
        const float gx = x0, gy = y0 + 18.0f, gw = w, gh = 58.0f;
        const auto X = [&] (double u) { return gx + static_cast<float> (u) * gw; };
        const auto Y = [&] (double v) { return gy + gh - 4.0f - static_cast<float> (v) * (gh - 10.0f); };
        g.setColour (juce::Colour (0xff1c1c1c));
        g.fillRect (gx, std::floor (Y (0.0)), gw, 1.0f);
        for (int i = 0; i < 3; ++i)
        {
            const auto ci = static_cast<std::size_t> (i);
            if (cum[ci + 1] - cum[ci] <= 0.001)
                continue;
            juce::Path p;
            for (int j = 0; j <= 24; ++j)
            {
                const double u = cum[ci] + (cum[ci + 1] - cum[ci]) * j / 24.0;
                const float px = X (u), py = Y (level (i, j / 24.0));
                if (j == 0)
                    p.startNewSubPath (px, py);
                else
                    p.lineTo (px, py);
            }
            const bool on = i == k;
            g.setColour (on ? amp : juce::Colour (0xff333333));
            const juce::PathStrokeType st (on ? 2.0f : 1.2f);
            if (i == 1)
            {
                juce::Path dashed;
                const float dash[] = { 3.0f, 3.0f };
                st.createDashedStroke (dashed, p, dash, 2);
                g.fillPath (dashed);
            }
            else
                g.strokePath (p, st);
        }
        const int n = static_cast<int> (s.amp.size());
        g.setColour (k == 0 ? amp : juce::Colour (0xff333333));
        for (int i = 1; i < n; ++i)
        {
            const auto& q = s.amp[static_cast<std::size_t> (i)];
            if (i != 1 && i != n - 1 && (q.t <= ta + CurveEdit::kEnvGapMs || q.t >= th - CurveEdit::kEnvGapMs))
                continue;   // a hidden extra dot (C2)
            const float u = X (cum[1] * q.t / std::max (th, 1e-9)), v = Y (q.v);
            g.fillEllipse (u - 1.8f, v - 1.8f, 3.6f, 3.6f);
        }
        g.setColour (amp);
        if (h.note && k != 2 && ! h.mu)
            textAt (g, "hold", X (cum[1]), Y (sg) - 11.0f, juce::Justification::centred);
        textAt (g, "release", X (1.0) - widthOf (g.getCurrentFont(), "release") - 2.0f, Y (0.0) - 11.0f);
        g.setColour (grey::t2);
        const auto& body = h.body[static_cast<std::size_t> (k)];
        for (std::size_t j = 0; j < body.size(); ++j)
            textAt (g, body[j], x0, gy + gh + 14.0f + static_cast<float> (j) * kLineH);
    }
    const float fy = box.getY() + 16.0f + 18.0f + 58.0f + 14.0f + static_cast<float> (h.rows) * kLineH + 14.0f;
    g.setColour (grey::t1);
    for (std::size_t j = 0; j < h.l1.size(); ++j)
        textAt (g, h.l1[j], box.getX() + 16.0f, fy + static_cast<float> (j) * kLineH);
    g.setColour (grey::t3);
    for (std::size_t j = 0; j < h.l2.size(); ++j)
        textAt (g, h.l2[j], box.getX() + 16.0f, fy + static_cast<float> (h.l1.size() + j) * kLineH + 4.0f);
}

// ---------------------------------------------------------------- the menu and the keys

void StageEditor::openMenu (int ampIndex)
{
    if (menuOverrideForTest)
    {
        menuOverrideForTest (ampIndex);
        return;
    }
    const auto& amp = model_.state().amp;
    const bool rel = ampIndex >= kMenuRel;
    if (rel ? ampIndex - kMenuRel >= model_.relCount() : ampIndex < 0 || ampIndex >= static_cast<int> (amp.size()))
        return;
    juce::PopupMenu menu;
    const bool perm = ! rel && model_.permanent (Env::amp, ampIndex);
    menu.addItem (menuRemove, perm ? "this point always stays" : "remove point", ! perm);
    const auto q = rel ? model_.relPtPos (ampIndex - kMenuRel) : model_.dotPos (Env::amp, ampIndex);
    const juce::Rectangle<int> area (static_cast<int> (q.x) - 11, static_cast<int> (q.y) - 11, 22, 22);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (area)),
                        [safe = juce::Component::SafePointer<StageEditor> (this), ampIndex] (int result) {
                            if (safe != nullptr)
                                safe->menuResult (result, ampIndex);
                        });
}

void StageEditor::menuResult (int id, int ampIndex)
{
    if (model_.dragging() || num_.active || id != menuRemove)
        return;
    if (ampIndex >= kMenuRel)
        apply (model_.removeRelPt (ampIndex - kMenuRel), false);
    else
        apply (model_.removeDot (Env::amp, ampIndex), false);   // the attack and the hold answer kPermMsg
    rehover();
}

// Arrows (Shift = fine) on the selected dot; Delete / Backspace on the handle under the pointer (part3 keydown), else on the
// selected dot; Esc ends a drag (back to its start) or closes the help. Anything else is left to the host.
bool StageEditor::keyPressed (const juce::KeyPress& k)
{
    if (k.isKeyCode (juce::KeyPress::escapeKey))
    {
        if (model_.dragging() || num_.active)
        {
            cancelDrag();
            return true;
        }
        if (help_)
        {
            setHelp (false);
            return true;
        }
        return false;
    }
    const auto mods = k.getModifiers();
    if (mods.isCommandDown() || mods.isCtrlDown() || model_.dragging() || num_.active || help_)
        return false;
    using Key = CurveEdit::Key;
    if (k.isKeyCode (juce::KeyPress::deleteKey) || k.isKeyCode (juce::KeyPress::backspaceKey))
    {
        if (mouse_)
        {
            const auto o = overAt (*mouse_);
            if (o.kind == Over::Kind::model && (o.hit.kind == Kind::dot || o.hit.kind == Kind::rHandle || o.hit.kind == Kind::rPoint))
            {
                apply (model_.deleteAt (*mouse_), false);
                rehover();
                return true;
            }
        }
        if (! model_.selection())
            return false;
        apply (model_.key (Key::del, modsOf (mods)), false);
        rehover();
        return true;
    }
    std::optional<Key> key;
    if (k.isKeyCode (juce::KeyPress::leftKey))
        key = Key::left;
    else if (k.isKeyCode (juce::KeyPress::rightKey))
        key = Key::right;
    else if (k.isKeyCode (juce::KeyPress::upKey))
        key = Key::up;
    else if (k.isKeyCode (juce::KeyPress::downKey))
        key = Key::down;
    if (! key || ! model_.selection())
        return false;
    apply (model_.key (*key, modsOf (mods)), false);
    rehover();
    return true;
}

} // namespace bd::plugin::ui
