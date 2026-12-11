#include "plugin/ui/IconControl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

#include "core/master/master_settings.h"
#include "core/ui_math.h"
#include "core/voice/glide_sync.h"
#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/UiNum.h"

namespace bd::plugin::ui
{

// ====================================================================================================================
// Axes
// ====================================================================================================================

namespace
{
    using Level = Axis::Level;

    constexpr double kGlideOff = -0.15;   // S:1285: below 0 the glide is off
    constexpr int kLastNote = bd::kGlideNoteCount - 1;

    // The parameters one gesture touches: begin on the first touch, the start values are kept for Esc.
    struct Gesture
    {
        struct Item { ParamBinding* b; double start; };
        std::vector<Item> items;

        void touch (ParamBinding& b)
        {
            for (auto& i : items)
                if (i.b == &b)
                    return;
            b.begin();
            items.push_back ({ &b, b.plain() });
        }
        void set (ParamBinding& b, double v)
        {
            touch (b);
            b.set (v);
        }
        void end()
        {
            for (auto& i : items)
                i.b->end();
            items.clear();
        }
        void cancel()
        {
            for (auto& i : items)
                i.b->set (i.start);
            end();
        }
    };


    // Common tail of every axis: the gesture functions of one Gesture.
    template <typename S>
    void wireGesture (Axis& a, const std::shared_ptr<S>& s)
    {
        a.begin = [s] { s->g.items.clear(); };
        a.end = [s] { s->g.end(); };
        a.cancel = [s] { s->g.cancel(); };
    }

    // dirt, filter, wide, clip: one amount, tap-less reset = off and back to the last value (S:1469-1470, 1504-1505).
    struct AmountSpec
    {
        const char* id;
        double scale;      // plain = u * scale
        double lo, hi;     // u range
        double lastDef;    // the value it comes back to the first time
        double px;
        bool bipolar;
        const char* word;
        int stage;         // -1 for dirt, else uimath::Stage
    };

    struct AmountState
    {
        AmountState (Processor& p, const char* id, std::function<void()> ch) : b (p, id, std::move (ch)) {}
        ParamBinding b;
        Gesture g;
        double last = 0.0;   // in u units
    };

    Axis amountAxis (UiContext& ctx, const AmountSpec& sp, std::function<void()> changed)
    {
        auto s = std::make_shared<AmountState> (ctx.proc, sp.id, std::move (changed));
        const double u0 = s->b.plain() / sp.scale;
        s->last = u0 != 0.0 ? u0 : sp.lastDef;
        const AmountSpec spec = sp;

        Axis a;
        a.owner = s;
        a.uLo = spec.lo;
        a.uHi = spec.hi;
        a.px = spec.px;
        a.step = 0.05;
        if (spec.bipolar)
        {
            a.hasZero = true;
            a.zero = 0.0;
            a.snap = 0.03;
        }
        a.getU = [s, spec] {
            const double u = s->b.plain() / spec.scale;
            if (u != 0.0)
                s->last = u;
            return u;
        };
        a.setU = [s, spec] (double u) {
            u = std::clamp (u, spec.lo, spec.hi);
            if (u != 0.0)
                s->last = u;
            s->g.set (s->b, u * spec.scale);
        };
        a.reset = [s, spec] {   // off, and back to where it was (S:1469)
            const double cur = s->b.plain() / spec.scale;
            if (cur != 0.0)
            {
                s->last = cur;
                s->g.set (s->b, 0.0);
            }
            else
                s->g.set (s->b, (s->last != 0.0 ? s->last : spec.lastDef) * spec.scale);
            s->g.end();
        };
        a.isOn = [s, spec] { return spec.bipolar ? s->b.plain() != 0.0 : s->b.plain() > 0.0; };
        a.level = [s, spec]() -> Level {
            const double u = s->b.plain() / spec.scale;
            if (spec.bipolar)   // from the centre: left = 50 - 40|a| % (low-pass), width 40|a| % (S:1875)
                return { static_cast<float> (u < 0 ? 0.5 - 0.4 * -u : 0.5), static_cast<float> (0.4 * std::abs (u)),
                         static_cast<float> (std::abs (u)) };
            return { 0.1f, static_cast<float> (0.8 * u), static_cast<float> (u) };
        };
        a.readout = [spec] (double u) -> juce::String {
            if (spec.stage < 0)
                return juce::String ("dirt ") + juce::String (static_cast<int> (jsRound (u * 100.0)));
            master::MasterSettings ms;
            if (spec.stage == static_cast<int> (uimath::Stage::filter))
                ms.filter.amount = u;
            else if (spec.stage == static_cast<int> (uimath::Stage::wide))
                ms.wide.amount = u;
            else
                ms.out.push = u;
            return juce::String (spec.word) + " " + juce::String (uimath::labelOf (static_cast<uimath::Stage> (spec.stage), ms));
        };
        wireGesture (a, s);
        return a;
    }

    // ------------------------------------------------------------------------------------------------ wave (S:1484)
    struct WaveState
    {
        WaveState (Processor& p, std::function<void()> ch) : b (p, "wave", std::move (ch)) {}
        ParamBinding b;
        Gesture g;
    };

    Axis waveAxis (UiContext& ctx, std::function<void()> changed)
    {
        auto s = std::make_shared<WaveState> (ctx.proc, std::move (changed));
        Axis a;
        a.owner = s;
        a.uLo = 0.0;
        a.uHi = 3.0;
        a.px = 72.0;   // 24 px per shape
        a.step = 1.0;
        a.getU = [s] { return s->b.plain(); };
        a.setU = [s] (double u) { s->g.set (s->b, std::clamp (jsRound (u), 0.0, 3.0)); };
        a.reset = [s] { s->b.reset(); };
        a.isOn = [] { return true; };   // S:1484: the wave is always on
        a.readout = [] (double u) -> juce::String {
            const auto* def = findParam ("wave");
            const int i = std::clamp (static_cast<int> (jsRound (u)), 0, static_cast<int> (def->labels.size()) - 1);
            return def->labels[static_cast<std::size_t> (i)];
        };
        wireGesture (a, s);
        return a;
    }

    // ------------------------------------------------------------------------------------------------ glide (S:1257, 1265, 1285-1286)
    struct GlideState
    {
        GlideState (Processor& p, std::function<void()> ch)
            : mode (p, "glideMode", ch), ms (p, "glideMs", ch), sync (p, "glideSync", ch),
              note (p, "glideNote", ch), style (p, "playStyle", std::move (ch))
        {
            if (mode.plain() > 0.0)
                lastOn = mode.plain();
        }
        ParamBinding mode, ms, sync, note, style;
        Gesture g;
        double lastOn = 1.0;   // the mode glide comes back to when the drag leaves "off"

        bool isSync() const { return sync.plain() >= 0.5; }
        bool isOff() const { return mode.plain() < 0.5; }
        bool isNote() const { return style.plain() >= 0.5; }
    };

    Axis glideAxis (UiContext& ctx, std::function<void()> changed)
    {
        auto s = std::make_shared<GlideState> (ctx.proc, std::move (changed));
        Axis a;
        a.owner = s;
        a.uLo = kGlideOff;
        a.uHi = 1.0;
        a.px = 220.0;
        a.step = 0.04;
        a.getU = [s] {
            if (s->isOff())
                return kGlideOff;
            s->lastOn = s->mode.plain();
            // The plugin's note index runs from "1 bar" (0) down to "1/16T" (12); the axis grows with the time.
            if (s->isSync())
                return static_cast<double> (kLastNote - static_cast<int> (s->note.plain())) / kLastNote;
            return uimath::uOfG (s->ms.plain());
        };
        a.setU = [s] (double u) {
            if (u < 0.0)
            {
                if (! s->isOff())
                    s->g.set (s->mode, 0.0);
                return;
            }
            if (s->isOff())
                s->g.set (s->mode, s->lastOn);
            u = std::clamp (u, 0.0, 1.0);
            if (s->isSync())
                s->g.set (s->note, static_cast<double> (kLastNote - static_cast<int> (jsRound (u * kLastNote))));
            else
                s->g.set (s->ms, uimath::gRound (uimath::gOfU (u)));
        };
        a.reset = [s] {   // legato and 90 ms, or the default note in sync (S:1491)
            s->g.set (s->mode, s->mode.def());
            if (s->isSync())
                s->g.set (s->note, s->note.def());
            else
                s->g.set (s->ms, s->ms.def());
            s->g.end();
        };
        a.isOn = [s] { return ! s->isOff() && s->isNote(); };
        a.dimmed = [s] { return ! s->isNote(); };   // S:1272: dim in trigger
        a.level = [s]() -> Level {   // S:1271
            if (s->isOff() || ! s->isNote())
                return {};
            const double v = s->isSync() ? (kLastNote - s->note.plain() + 1.0) / (kLastNote + 1.0) : uimath::uOfG (s->ms.plain());
            return { 0.1f, static_cast<float> (0.8 * v), static_cast<float> (v) };
        };
        a.readout = [s] (double) -> juce::String {
            if (s->isOff())
                return "glide off";
            if (s->isSync())
                return juce::String ("glide ") + bd::glideNoteLabel (static_cast<int> (s->note.plain()));
            return "glide " + juce::String (static_cast<int> (jsRound (s->ms.plain()))) + " ms";
        };
        wireGesture (a, s);
        return a;
    }

    // ------------------------------------------------------------------------------------------------ play (S:1492-1494, backlog)
    struct PlayState
    {
        PlayState (Processor& p, std::function<void()> ch) : b (p, "playStyle", std::move (ch)) {}
        ParamBinding b;
        Gesture g;
    };

    Axis playAxis (UiContext& ctx, std::function<void()> changed)
    {
        auto s = std::make_shared<PlayState> (ctx.proc, std::move (changed));
        Axis a;
        a.owner = s;
        a.uLo = 0.0;
        a.uHi = 1.0;
        a.px = 48.0;
        a.step = 1.0;
        a.clickToggles = true;
        a.getU = [s] { return s->b.plain(); };
        a.setU = [s] (double u) { s->g.set (s->b, u >= 0.5 ? 1.0 : 0.0); };
        a.toggle = [s] {   // one click = one gesture
            s->g.set (s->b, s->b.plain() >= 0.5 ? 0.0 : 1.0);
            s->g.end();
        };
        a.isOn = [] { return true; };   // S:1295: always on
        a.readout = [] (double u) -> juce::String { return u >= 0.5 ? "note" : "trigger"; };
        wireGesture (a, s);
        return a;
    }

    // ------------------------------------------------------------------------------------------------ layer (MIX lanes)
    // The icon is one fader for the three LAYERS lanes of MIX together (owner 2026-12-11): a drag moves the dB of tick,
    // sample and noise by the same amount, so their balance stays; their on / off switches are not touched. u is the
    // height in MIX (MixStrip::hFrac) of the loudest of the three. Every lane goes from its dB at the start of the
    // gesture, so a lane pressed down to -60 comes back to its place when the drag goes up again.
    struct LayerState
    {
        static constexpr int kCount = 3;
        static constexpr const char* kDb[kCount] = { "mixHitDb", "mixSampleDb", "mixNoiseDb" };
        static constexpr const char* kOn[kCount] = { "mixHitOn", "mixSampleOn", "mixNoiseOn" };

        LayerState (Processor& p, const std::function<void()>& ch) : proc (p)
        {
            for (std::size_t i = 0; i < kCount; ++i)
            {
                db[i] = std::make_unique<ParamBinding> (p, kDb[i], ch);
                on[i] = std::make_unique<ParamBinding> (p, kOn[i], ch);
            }
        }
        Processor& proc;
        std::array<std::unique_ptr<ParamBinding>, kCount> db, on;
        Gesture g;
        bool held = false;                     // a gesture is open: start / topStart hold
        std::array<double, kCount> start {};   // the dB of each lane at the start of the gesture
        double topStart = -60.0;

        double top() const   // the loudest dB of the three
        {
            double t = -60.0;
            for (const auto& b : db)
                t = std::max (t, b->plain());
            return t;
        }
        bool sounds (std::size_t i) const
        {
            if (i == 1 && proc.layerSample() == nullptr)
                return false;   // no file: the sample lane is silent whatever its switch says
            return on[i]->plain() >= 0.5 && db[i]->plain() > -60.0;
        }
        double topSounding() const   // the loudest dB of the lanes that sound, -60 when none does
        {
            double t = -60.0;
            for (std::size_t i = 0; i < kCount; ++i)
                if (sounds (i))
                    t = std::max (t, db[i]->plain());
            return t;
        }
        void hold()
        {
            for (std::size_t i = 0; i < kCount; ++i)
                start[i] = db[i]->plain();
            topStart = top();
            held = true;
        }
    };

    Axis layerAxis (UiContext& ctx, std::function<void()> changed)
    {
        auto s = std::make_shared<LayerState> (ctx.proc, changed);
        Axis a;
        a.owner = s;
        a.uLo = 0.0;
        a.uHi = 1.0;
        a.px = 180.0;
        a.step = 0.05;
        a.getU = [s] { return MixStrip::hFrac (s->top()); };
        a.setU = [s] (double u) {
            if (! s->held)
                s->hold();
            const double delta = MixStrip::dbOfFrac (std::clamp (u, 0.0, 1.0)) - s->topStart;
            for (std::size_t i = 0; i < LayerState::kCount; ++i)
            {
                // std::round as MixStrip::applyLevel: the same 0.1 dB grid as a drag in MIX
                const double d = std::clamp (std::round ((s->start[i] + delta) * 10.0) / 10.0, -60.0, 12.0);
                if (d != s->db[i]->plain())
                    s->g.set (*s->db[i], d);
            }
        };
        a.reset = [s] {   // every lane at its default dB
            for (auto& b : s->db)
                s->g.set (*b, b->def());
            s->g.end();
        };
        a.isOn = [s] {
            for (std::size_t i = 0; i < LayerState::kCount; ++i)
                if (s->sounds (i))
                    return true;
            return false;
        };
        a.level = [s]() -> Level {
            const double u = MixStrip::hFrac (s->topSounding());
            return { 0.1f, static_cast<float> (0.8 * u), static_cast<float> (u) };
        };
        a.readout = [s] (double) -> juce::String {   // the change of this gesture
            if (s->top() <= -60.0)
                return "layers off";
            const double d = s->held ? std::round ((s->top() - s->topStart) * 10.0) / 10.0 : 0.0;
            return juce::String ("layers ") + (d > 0.0 ? "+" : "") + juce::String (d, 1) + " dB";
        };
        a.begin = [s] {
            s->g.items.clear();
            s->hold();
        };
        a.end = [s] {
            s->g.end();
            s->held = false;
        };
        a.cancel = [s] {
            s->g.cancel();
            s->held = false;
        };
        return a;
    }
}

Axis makeAxis (Setting setting, UiContext& ctx, std::function<void()> changed)
{
    switch (setting)
    {
        case Setting::play:   return playAxis (ctx, std::move (changed));
        case Setting::wave:   return waveAxis (ctx, std::move (changed));
        case Setting::glide:  return glideAxis (ctx, std::move (changed));
        case Setting::dirt:   return amountAxis (ctx, { "dirtAmount", 100.0, 0.0, 1.0, 0.6, 180.0, false, "dirt", -1 }, std::move (changed));
        case Setting::filter: return amountAxis (ctx, { "filterAmount", 1.0, -1.0, 1.0, -0.5, 360.0, true, "filter", static_cast<int> (uimath::Stage::filter) }, std::move (changed));
        case Setting::wide:   return amountAxis (ctx, { "wideAmount", 1.0, 0.0, 1.0, 0.5, 180.0, false, "wide", static_cast<int> (uimath::Stage::wide) }, std::move (changed));
        case Setting::clip:   return amountAxis (ctx, { "outPush", 1.0, 0.0, 1.0, 0.4, 180.0, false, "clip", static_cast<int> (uimath::Stage::out) }, std::move (changed));
        case Setting::layer:  return layerAxis (ctx, std::move (changed));
    }
    return {};
}

// ====================================================================================================================
// Look
// ====================================================================================================================

juce::Colour inkFor (juce::Colour hue, IconLook::State st)
{
    switch (st)
    {
        case IconLook::off:   return grey::iconOff;
        case IconLook::hover: return grey::dim.interpolatedWith (hue, 0.55f);   // 55 % of the hue over #2a2a2a (S:44)
        case IconLook::on:
        case IconLook::open:  return hue;
        case IconLook::dim:
        case IconLook::dis:   return grey::dim;
    }
    return grey::iconOff;
}

namespace
{
    // The closed hand of the grabbing cursor (JUCE has only the open one).
    juce::MouseCursor grabbingCursor()
    {
        static const juce::MouseCursor cursor = [] {
            constexpr int n = 24;
            juce::Image img (juce::Image::ARGB, n, n, true);
            juce::Graphics g (img);
            juce::Path hand;
            hand.addRoundedRectangle (6.5f, 11.0f, 12.0f, 8.5f, 3.0f);
            for (int i = 0; i < 4; ++i)
                hand.addEllipse (7.0f + 3.0f * static_cast<float> (i), 8.2f, 3.4f, 3.8f);
            hand.addEllipse (3.8f, 12.0f, 4.4f, 3.6f);
            g.setColour (juce::Colours::black);
            g.strokePath (hand, juce::PathStrokeType (2.2f));
            g.setColour (juce::Colours::white);
            g.fillPath (hand);
            return juce::MouseCursor (img, n / 2, n / 2);
        }();
        return cursor;
    }
}

// The readout plate under the icon while dragging (S:53, 1404-1408): black, 11 px #e6e6e6, padding 4 / 7. It lives in
// the nearest ancestor that has room for it, because the icon row is shorter than icon + plate.
class IconControl::Plate final : public juce::Component
{
public:
    Plate() { setInterceptsMouseClicks (false, false); }

    void setText (const juce::String& t)
    {
        text_ = t;
        font_ = mono (11.0f);
        w_ = juce::GlyphArrangement::getStringWidthInt (font_, t) + 14;
        h_ = static_cast<int> (std::ceil (font_.getHeight())) + 8;
        repaint();
    }
    int plateW() const noexcept { return w_; }
    int plateH() const noexcept { return h_; }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (grey::bg);
        g.setColour (grey::t1);
        g.setFont (font_);
        g.drawText (text_, getLocalBounds(), juce::Justification::centred, false);
    }

private:
    juce::String text_;
    juce::Font font_ { mono (11.0f) };
    int w_ = 0, h_ = 0;
};

// ====================================================================================================================
// IconControl
// ====================================================================================================================

IconControl::IconControl (UiContext& ctx, Setting setting, Axis axis, GlyphFn glyph)
    : ctx_ (ctx), setting_ (setting), axis_ (std::move (axis)), glyph_ (std::move (glyph))
{
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (true);
    updateCursor();
}

IconControl::~IconControl()
{
    hidePlate();
}

void IconControl::setGlyph (GlyphFn fn)
{
    glyph_ = std::move (fn);
    invalidate();
}

void IconControl::setOpen (bool o)
{
    if (open_ == o)
        return;
    open_ = o;
    invalidate();
}

void IconControl::refresh()
{
    invalidate();
}

void IconControl::invalidate()
{
    const auto r = getLocalBounds();
    if (repaintHookForTest)
        repaintHookForTest (r);
    repaint (r);
}

IconLook IconControl::look() const
{
    IconLook l;
    if (axis_.level)
        l.amount = axis_.level().amount;
    if (open_)
        l.state = IconLook::open;   // the later rule of the page wins over dim (S:98)
    else if (axis_.dimmed && axis_.dimmed())
        l.state = IconLook::dim;
    else if (axis_.isOn && axis_.isOn())
        l.state = IconLook::on;
    else if (hover_)
        l.state = IconLook::hover;
    else
        l.state = IconLook::off;
    return l;
}

void IconControl::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const IconLook lk = look();
    const auto hue = colourOf (setting_);

    // S:213, 217 (glyph = min(80 % of the width, 108 px), aspect 26:14)
    const float gw = std::min (0.8f * b.getWidth(), 108.0f), gh = gw * 14.0f / 26.0f;
    const juce::Rectangle<float> r (b.getCentreX() - gw * 0.5f, b.getCentreY() - gh * 0.5f, gw, gh);
    if (glyph_)
        glyph_ (g, r, lk);
    else
    {
        g.setColour (inkFor (hue, lk.state));
        g.drawLine (r.getX(), r.getCentreY(), r.getRight(), r.getCentreY(), 1.6f);
    }

    // The level hairline (.lv: bottom 11 px, 1 px, a soft 4 px glow beside it).
    if (axis_.level)
    {
        const auto lv = axis_.level();
        if (lv.w > 0.0f)
        {
            const float x = b.getX() + b.getWidth() * lv.x, w = b.getWidth() * lv.w, y = b.getBottom() - 12.0f;
            g.setColour (hue.withAlpha (0.22f));
            g.fillRect (x - 1.0f, y - 1.5f, w + 2.0f, 4.0f);
            g.setColour (hue);
            g.fillRect (x, y, w, 1.0f);
        }
    }

    // The underline of the open icon (S:98-99: left/right 14 %, bottom 3 px, glow 4 px).
    if (open_)
    {
        const float x = b.getX() + b.getWidth() * 0.14f, w = b.getWidth() * 0.72f, y = b.getBottom() - 4.0f;
        g.setColour (hue.withAlpha (0.22f));
        g.fillRect (x - 1.0f, y - 1.5f, w + 2.0f, 4.0f);
        g.setColour (hue);
        g.fillRect (x, y, w, 1.0f);
    }
}

bool IconControl::verticalOnly (Setting s) noexcept
{
    switch (s)
    {
        case Setting::dirt:
        case Setting::filter:
        case Setting::wide:
        case Setting::clip:
        case Setting::glide:
        case Setting::wave:
        case Setting::layer:  return true;
        case Setting::play:   return false;
    }
    return false;
}

void IconControl::updateCursor()
{
    if (axis_.canDrag() && verticalOnly (setting_))
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);   // the main value goes by height only (PLAN 4.14)
    else if (dragging_)
        setMouseCursor (grabbingCursor());
    else
        setMouseCursor (axis_.clickToggles ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::DraggingHandCursor);
}

void IconControl::mouseEnter (const juce::MouseEvent&)
{
    if (hover_)
        return;
    hover_ = true;
    invalidate();
}

void IconControl::mouseExit (const juce::MouseEvent&)
{
    if (! hover_)
        return;
    hover_ = false;
    invalidate();
}

double IconControl::snapU (double u) const
{
    if (axis_.hasZero && std::abs (u - axis_.zero) < axis_.snap * (axis_.uHi - axis_.uLo))
        return axis_.zero;
    return u;
}

void IconControl::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;
    pressed_ = true;
    moved_ = false;
    dragging_ = false;
    cancelled_ = false;
    downPos_ = lastPos_ = e.position;
    if (axis_.canDrag())
        dragU_ = axis_.getU();
}

void IconControl::mouseDrag (const juce::MouseEvent& e)
{
    if (! pressed_ || cancelled_)
        return;

    const auto last = lastPos_;
    lastPos_ = e.position;

    if (! moved_)
    {
        if ((e.position - downPos_).getDistanceFromOrigin() < static_cast<float> (num::kTapPx))   // S:1415
            return;
        moved_ = true;
        if (! axis_.canDrag())
            return;   // PLAY: a drag does nothing
        dragging_ = true;
        if (open_ && onTap)
            onTap (setting_);   // the page closes the panel when a drag starts (S:1415)
        ctx_.begin();
        if (axis_.begin)
            axis_.begin();
        updateCursor();
    }
    if (! dragging_)
        return;

    // Up = more (S:1414); every icon that drags ignores the horizontal move.
    const auto d = e.position - last;
    applyDrag (static_cast<double> ((verticalOnly (setting_) ? 0.0f : d.x) - d.y), e.mods.isShiftDown());
}

void IconControl::applyDrag (double delta, bool shift)
{
    dragU_ = std::clamp (dragU_ + delta * (shift ? axis_.fine : 1.0) / axis_.px * (axis_.uHi - axis_.uLo), axis_.uLo, axis_.uHi);
    axis_.setU (snapU (dragU_));
    if (axis_.readout)
        showPlate (axis_.readout (axis_.getU()));
    invalidate();
}

void IconControl::mouseUp (const juce::MouseEvent& e)
{
    if (! pressed_)
        return;
    const bool wasDrag = dragging_, wasMoved = moved_, wasCancelled = cancelled_;
    pressed_ = moved_ = dragging_ = cancelled_ = false;

    if (wasDrag)
    {
        if (axis_.end)
            axis_.end();
        ctx_.end();
        hidePlate();
        updateCursor();
        invalidate();
        return;
    }
    if (wasCancelled || wasMoved)
        return;
    // The second click of a double-click is not a tap (a double-click is one toggle for PLAY, a reset elsewhere).
    if (e.getNumberOfClicks() != 1)
        return;

    if (axis_.clickToggles)
    {
        ctx_.begin();
        if (axis_.toggle)
            axis_.toggle();
        ctx_.end();
    }
    else if (onTap)
        onTap (setting_);
}

void IconControl::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (axis_.clickToggles || e.mouseWasDraggedSinceMouseDown() || ! axis_.reset)
        return;
    if (open_ && onTap)
        onTap (setting_);   // the first tap opened the panel; the double-click closes it and resets (S:1424)
    ctx_.begin();
    axis_.reset();
    ctx_.end();
}

bool IconControl::cancelDrag()
{
    if (! dragging_)
        return false;
    if (axis_.cancel)
        axis_.cancel();
    ctx_.end();
    dragging_ = false;
    cancelled_ = true;
    hidePlate();
    updateCursor();
    invalidate();
    return true;
}

void IconControl::step (int dir, bool shift)
{
    const double st = axis_.step * (shift ? 0.2 : 1.0);
    const double u = std::clamp (axis_.getU() + dir * st, axis_.uLo, axis_.uHi);   // a step does not snap to zero (it would stick there)
    ctx_.begin();
    if (axis_.begin)
        axis_.begin();
    axis_.setU (u);
    if (axis_.end)
        axis_.end();
    ctx_.end();
    invalidate();
}

bool IconControl::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey)
        return cancelDrag();
    if (pressed_)
        return false;
    if (k.getKeyCode() == juce::KeyPress::returnKey)
    {
        if (axis_.clickToggles)
        {
            ctx_.begin();
            if (axis_.toggle)
                axis_.toggle();
            ctx_.end();
        }
        else if (onTap)
            onTap (setting_);
        return true;
    }
    const auto code = k.getKeyCode();
    const bool up = code == juce::KeyPress::upKey || code == juce::KeyPress::rightKey;
    const bool down = code == juce::KeyPress::downKey || code == juce::KeyPress::leftKey;
    if ((! up && ! down) || ! axis_.getU || ! axis_.setU)
        return false;
    step (up ? 1 : -1, k.getModifiers().isShiftDown());
    return true;
}

void IconControl::showPlate (const juce::String& text)
{
    // The nearest ancestor whose bounds hold the plate (the Frame in the editor).
    const auto icon = getLocalBounds();
    juce::Component* host = getParentComponent();
    if (host == nullptr)
        return;
    if (plate_ == nullptr)
        plate_ = std::make_unique<Plate>();
    plate_->setText (text);
    const int w = plate_->plateW(), h = plate_->plateH();
    for (;;)
    {
        const auto area = host->getLocalArea (this, icon);
        const juce::Rectangle<int> want (area.getCentreX() - w / 2, area.getBottom() + 2, w, h);   // S:1408
        if (host->getLocalBounds().contains (want) || host->getParentComponent() == nullptr)
        {
            if (plate_->getParentComponent() != host)
                host->addAndMakeVisible (*plate_);
            plate_->setBounds (want);
            plate_->toFront (false);
            return;
        }
        host = host->getParentComponent();
    }
}

void IconControl::hidePlate()
{
    if (plate_ != nullptr)
    {
        if (auto* p = plate_->getParentComponent())
            p->removeChildComponent (plate_.get());
        plate_.reset();
    }
}

} // namespace bd::plugin::ui
