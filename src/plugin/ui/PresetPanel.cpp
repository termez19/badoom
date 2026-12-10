#include "plugin/ui/PresetPanel.h"

#include <algorithm>
#include <cmath>

#include "core/preset.h"
#include "plugin/ui/Theme.h"

namespace bd::plugin::ui
{

namespace
{
    juce::String js (const std::string& s)
    {
        return juce::String::fromUTF8 (s.c_str(), static_cast<int> (s.size()));
    }

    std::string utf8 (const juce::String& s)
    {
        return s.toStdString();
    }

    bool sameName (const std::string& a, const std::string& b)
    {
        return js (a).equalsIgnoreCase (js (b));   // page pSame (S:2110)
    }

    juce::Font preset (float px, float kerning)
    {
        return mono (px).withExtraKerningFactor (kerning);
    }

    float textWidth (const juce::Font& f, const juce::String& s)
    {
        return juce::GlyphArrangement::getStringWidth (f, s);
    }

    const juce::Colour kHeadGrey { 0xff444444 };   // S:234, S:246
    const juce::Colour kIconGrey { 0xff4a4a4a };   // S:243

    // The page's 14 x 12 row actions (S:2292) and the 28 x 15 button glyphs (S:2293-2295).
    juce::Path svg (const char* d)
    {
        return juce::Drawable::parseSVGPath (d);
    }
} // namespace

// ======================================================================================================================
// PresetModel
// ======================================================================================================================

PresetModel::PresetModel (PresetStore& store, PresetHooks hooks, Jobs jobs) : store_ (store), hooks_ (std::move (hooks)), jobs_ (jobs)
{
    for (const auto& p : factoryPresets())
    {
        PresetEntry e;
        e.preset = p;
        e.factory = true;
        entries_.push_back (std::move (e));
    }
    cur_ = { entries_.front().preset.name, true };
    setKeyFromSound();
    if (jobs_ == Jobs::background)
        pool_ = std::make_unique<juce::ThreadPool> (juce::ThreadPool::Options {}.withNumberOfThreads (1));
    refresh();
}

PresetModel::~PresetModel()
{
    *alive_ = false;
    if (pool_ != nullptr)
    {
        store_.setStop (true);   // a long import stops between presets, the window does not wait for the whole bank
        pool_->removeAllJobs (true, 10000);
        store_.setStop (false);
    }
}

void PresetModel::waitForJobs()
{
    if (pool_ == nullptr)
        return;
    while (pool_->getNumJobs() > 0)
        juce::Thread::sleep (1);
}

int PresetModel::factoryCount() const noexcept
{
    int n = 0;
    while (n < size() && entries_[static_cast<std::size_t> (n)].factory)
        ++n;
    return n;
}

void PresetModel::run (Work work, Done done)
{
    if (jobs_ == Jobs::inlineForTests)
    {
        Outcome o;
        work (store_, o);
        o.listing = store_.list();
        applyListing (std::move (o.listing));
        if (done)
            done (o);
        return;
    }

    auto out = std::make_shared<Outcome>();
    auto alive = alive_;
    PresetStore* store = &store_;
    pool_->addJob ([store, alive, out, work = std::move (work), done = std::move (done), this]
                   {
                       work (*store, *out);
                       out->listing = store->list();
                       juce::MessageManager::callAsync ([alive, out, done, this]
                                                        {
                                                            if (! *alive)
                                                                return;
                                                            applyListing (std::move (out->listing));
                                                            if (done)
                                                                done (*out);
                                                        });
                   });
}

void PresetModel::refresh()
{
    run ([] (PresetStore&, Outcome&) {}, {});
}

void PresetModel::applyListing (PresetListing&& l)
{
    entries_ = std::move (l.entries);
    warnings_ = std::move (l.warnings);
    notifyChanged();
}

void PresetModel::notifyChanged()
{
    editedValid_ = false;
    listeners_.call ([] (Listener& l) { l.presetsChanged(); });
}

int PresetModel::indexOfName (const std::string& name, bool factory) const
{
    for (int i = 0; i < size(); ++i)
    {
        const auto& e = entries_[static_cast<std::size_t> (i)];
        if (e.factory == factory && sameName (e.preset.name, name))
            return i;
    }
    return -1;
}

int PresetModel::index() const
{
    return indexOfName (cur_.name, cur_.factory);
}

void PresetModel::setKeyFromSound()
{
    key_ = hooks_.capture ? fromSnapshot ("", hooks_.capture()) : Preset {};
    hasKey_ = hooks_.capture != nullptr;
    editedValid_ = false;
}

bool PresetModel::edited() const
{
    if (! editedValid_)
    {
        edited_ = ! hasKey_ || ! hooks_.capture || ! sameSound (fromSnapshot ("", hooks_.capture()), key_);
        editedValid_ = true;
    }
    return edited_;
}

void PresetModel::soundChanged()
{
    editedValid_ = false;
    listeners_.call ([] (Listener& l) { l.editedMayHaveChanged(); });
}

bool PresetModel::applyEntry (int idx)
{
    if (idx < 0 || idx >= size() || ! hooks_.onApply || ! hooks_.capture)
        return false;
    const auto& e = entries_[static_cast<std::size_t> (idx)];
    const std::string name = e.preset.name;
    const bool factory = e.factory;
    hooks_.onApply (toSnapshot (e.preset, hooks_.capture()));
    cur_ = { name, factory };
    setKeyFromSound();
    return true;
}

bool PresetModel::load (int idx)
{
    if (step_.active || idx < 0 || idx >= size() || (hooks_.busy && hooks_.busy()))
        return false;
    if (hooks_.beginEdit)
        hooks_.beginEdit();
    const bool ok = applyEntry (idx);
    if (hooks_.endEdit)
        hooks_.endEdit();
    notifyChanged();
    return ok;
}

bool PresetModel::loadStart808()
{
    return load (0);
}

bool PresetModel::stepBegin()
{
    if (step_.active || size() == 0 || ! hooks_.capture || (hooks_.busy && hooks_.busy()))
        return false;
    step_ = {};
    step_.active = true;
    step_.index = std::max (0, index());
    step_.start = hooks_.capture();
    step_.cur = cur_;
    step_.key = key_;
    step_.hasKey = hasKey_;
    if (hooks_.beginEdit)
    {
        hooks_.beginEdit();
        step_.begun = true;
    }
    return true;
}

bool PresetModel::stepTo (int raw)
{
    if (! step_.active || size() == 0)
        return false;
    const int n = size();
    const int i = ((raw % n) + n) % n;
    if (i == step_.index)
        return true;
    // A gesture opened by stepBegin itself makes busy() true (Editor: history_.gestureOpen()); a foreign one was refused in stepBegin.
    if (! step_.begun && hooks_.busy && hooks_.busy())
        return false;
    if (! applyEntry (i))
        return false;
    step_.index = i;
    notifyChanged();
    return true;
}

void PresetModel::stepEnd()
{
    if (! step_.active)
        return;
    const bool begun = step_.begun;
    step_ = {};
    if (begun && hooks_.endEdit)
        hooks_.endEdit();
    notifyChanged();
}

void PresetModel::stepCancel()
{
    if (! step_.active)
        return;
    auto s = std::move (step_);
    step_ = {};
    if (hooks_.onApply)
        hooks_.onApply (s.start);
    cur_ = s.cur;
    key_ = std::move (s.key);
    hasKey_ = s.hasKey;
    editedValid_ = false;
    if (s.begun && hooks_.endEdit)
        hooks_.endEdit();
    notifyChanged();
}

// ---- store jobs ------------------------------------------------------------------------------------------------------

void PresetModel::save (const std::string& name, bool replace, std::function<void (const StoreResult&)> done)
{
    auto snap = std::make_shared<state::Snapshot> (hooks_.capture ? hooks_.capture() : state::Snapshot {});
    run ([name, replace, snap] (PresetStore& s, Outcome& o) { o.sr = s.save (name, *snap, replace); },
         [this, snap, done = std::move (done)] (Outcome& o)
         {
             if (o.sr.ok)
             {
                 cur_ = { o.sr.name, false };
                 key_ = fromSnapshot ("", *snap);   // the sound as it was when the button was pressed (page S:2232)
                 hasKey_ = true;
                 editedValid_ = false;
             }
             say (js (o.sr.message));
             if (done)
                 done (o.sr);
             notifyChanged();
         });
}

void PresetModel::rename (const std::string& from, const std::string& to, std::function<void (const StoreResult&)> done)
{
    run ([from, to] (PresetStore& s, Outcome& o) { o.sr = s.rename (from, to); },
         [this, from, done = std::move (done)] (Outcome& o)
         {
             if (o.sr.ok && ! cur_.factory && sameName (cur_.name, from))
                 cur_.name = o.sr.name;
             say (js (o.sr.message));
             if (done)
                 done (o.sr);
             notifyChanged();
         });
}

void PresetModel::remove (const std::string& name)
{
    run ([name] (PresetStore& s, Outcome& o) { o.sr = s.remove (name); },
         [this, name] (Outcome& o)
         {
             if (o.sr.ok)
             {
                 putBackAvailable_ = true;
                 if (! cur_.factory && sameName (cur_.name, name))
                     hasKey_ = false;   // the sound stays, but it is stored nowhere now: marked as edited (page S:2243)
             }
             say (js (o.sr.message), o.sr.ok);
             notifyChanged();
         });
}

void PresetModel::putBack()
{
    if (! putBackAvailable_)
    {
        say ("nothing to put back");
        return;
    }
    run ([] (PresetStore& s, Outcome& o) { o.sr = s.putBack(); },
         [this] (Outcome& o)
         {
             if (o.sr.ok)
             {
                 putBackAvailable_ = false;
                 if (! cur_.factory && sameName (cur_.name, o.sr.name))
                 {
                     const int i = indexOfName (o.sr.name, false);
                     if (i >= 0)
                     {
                         cur_.name = entries_[static_cast<std::size_t> (i)].preset.name;
                         // what loading it would give (a stored preset is cut and synced by the codec, so the stored text is not the key)
                         key_ = fromSnapshot ("", toSnapshot (entries_[static_cast<std::size_t> (i)].preset, hooks_.capture()));
                         hasKey_ = true;
                     }
                 }
             }
             say (js (o.sr.message));
             notifyChanged();
         });
}

void PresetModel::importFiles (const std::vector<juce::File>& files)
{
    if (files.empty())
        return;
    run ([files] (PresetStore& s, Outcome& o)
         {
             for (const auto& f : files)
                 o.imports.push_back (s.importFile (f));
         },
         [this] (Outcome& o)
         {
             const Preset* toLoad = nullptr;
             for (const auto& r : o.imports)
             {
                 say (js (r.message));
                 if (r.toLoad)
                     toLoad = &*r.toLoad;
             }
             if (toLoad != nullptr)
             {
                 // one preset in a file: it is also loaded (page S:2283); the list of a bank only fills
                 int i = indexOfName (toLoad->name, true);
                 if (i < 0 || ! sameSound (entries_[static_cast<std::size_t> (i)].preset, *toLoad))
                     i = indexOfName (toLoad->name, false);
                 if (i >= 0)
                     load (i);
             }
             notifyChanged();
         });
}

void PresetModel::exportOne (int idx, const juce::File& target)
{
    if (idx < 0 || idx >= size())
        return;
    const std::string name = entries_[static_cast<std::size_t> (idx)].preset.name;
    run ([name, target] (PresetStore& s, Outcome& o) { o.sr = s.exportOne (name, target); },
         [this] (Outcome& o) { say (js (o.sr.message)); });
}

void PresetModel::exportAll (const juce::File& target)
{
    run ([target] (PresetStore& s, Outcome& o) { o.sr = s.exportAll (target); }, [this] (Outcome& o) { say (js (o.sr.message)); });
}

// ---- messages ----------------------------------------------------------------------------------------------------------

void PresetModel::say (const juce::String& text, bool withPutBack)
{
    message_ = text;
    messageWithPutBack_ = withPutBack;
    ++messageSerial_;
    listeners_.call ([&] (Listener& l) { l.presetMessage (text, withPutBack); });
}

juce::String PresetModel::hintText()
{
    return "click a name = load it. drop a .json on the plugin = import";
}

juce::String PresetModel::idleText() const
{
    if (warnings_.empty())
        return hintText();
    auto t = js (warnings_.front());
    if (warnings_.size() > 1)
        t << " (and " << static_cast<int> (warnings_.size()) - 1 << " more)";
    return t;
}

std::string PresetModel::freeName (const std::string& base0) const
{
    auto taken = [this] (const std::string& n)
    {
        for (const auto& e : entries_)
            if (sameName (e.preset.name, n))
                return true;
        return false;
    };
    std::string base = cleanPresetName (base0);
    if (base.empty())
        base = "preset";
    if (! taken (base))
        return base;
    for (int i = 2; i < 1000; ++i)
    {
        const std::string tag = " " + std::to_string (i);
        auto b = js (base);
        const int keep = 32 - static_cast<int> (tag.size());
        if (b.length() > keep)
            b = b.substring (0, keep);
        const std::string n = utf8 (b.trimEnd()) + tag;
        if (! taken (n))
            return n;
    }
    return base;
}

// ======================================================================================================================
// PresetNameLine
// ======================================================================================================================

PresetNameLine::PresetNameLine (PresetModel& m) : model_ (m)
{
    setSize (kWidth, kHeight);
    setWantsKeyboardFocus (true);
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    setTitle (describe());
    model_.addListener (this);
}

PresetNameLine::~PresetNameLine()
{
    model_.removeListener (this);
}

float PresetNameLine::nameTextW() const
{
    const auto name = js (model_.currentName());
    if (name != widthFor_)
    {
        widthFor_ = name;
        width_ = textWidth (preset (11.0f, 0.06f), name);
    }
    return width_;
}

juce::Rectangle<int> PresetNameLine::nameRect() const
{
    const float dot = model_.edited() ? 12.0f : 0.0f;   // gap 7 + dot 5 (S:221, S:225)
    const int w = std::min (kMaxNameW, static_cast<int> (std::ceil (nameTextW() + dot)) + 2 * kPad);
    return { 0, 0, w, kHeight };
}

juce::String PresetNameLine::describe() const
{
    const bool ed = model_.edited();
    return "preset, " + js (model_.currentName()) + (ed ? ", edited" : "") + ". tap = list, drag = step through the presets, double-click = "
           + js (model_.entries().front().preset.name);
}

bool PresetNameLine::hitTest (int x, int y)
{
    return nameRect().contains (x, y);
}

void PresetNameLine::setOpen (bool o)
{
    if (open_ == o)
        return;
    open_ = o;
    repaint();
}

void PresetNameLine::presetsChanged()
{
    setTitle (describe());
    repaint();
}

void PresetNameLine::editedMayHaveChanged()
{
    repaint();
}

void PresetNameLine::presetMessage (const juce::String& text, bool)
{
    if (model_.panelOpen())
        return;   // the panel's word line says it (page pSay)
    msg_ = text;
    msgOn_ = true;
    startTimer (kMessageMs);
    repaint();
}

void PresetNameLine::timerCallback()
{
    expireMessage();
}

void PresetNameLine::expireMessage()
{
    stopTimer();
    if (! msgOn_)
        return;
    msgOn_ = false;
    repaint();
}

void PresetNameLine::paint (juce::Graphics& g)
{
    const auto r = nameRect();
    const bool hot = hover_ || open_ || dragging();
    const auto col = hot ? grey::t1 : grey::t2;
    const bool ed = model_.edited();
    const float dotW = ed ? 12.0f : 0.0f;
    const float textX = static_cast<float> (r.getX() + kPad);
    const float textW = std::min (nameTextW(), static_cast<float> (r.getWidth() - 2 * kPad) - dotW);

    g.setFont (preset (11.0f, 0.06f));
    g.setColour (col);
    g.drawText (js (model_.currentName()), juce::Rectangle<float> (textX, 0.0f, textW + 1.0f, static_cast<float> (kHeight)),
                juce::Justification::centredLeft, true);

    if (ed)
    {
        // S:225: a 5 px dot in #e6e6e6 with a 5 px glow (rings, no blur)
        const float cx = textX + textW + 7.0f + 2.5f, cy = static_cast<float> (kHeight) * 0.5f;
        g.setColour (grey::t1.withAlpha (0.07f));
        g.fillEllipse (cx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
        g.setColour (grey::t1.withAlpha (0.14f));
        g.fillEllipse (cx - 3.8f, cy - 3.8f, 7.6f, 7.6f);
        g.setColour (grey::t1);
        g.fillEllipse (cx - 2.5f, cy - 2.5f, 5.0f, 5.0f);
    }

    if (open_)
    {
        // S:227-228: a 1 px line at the bottom, glow 4 px
        const auto line = juce::Rectangle<float> (static_cast<float> (r.getX() + kPad), static_cast<float> (kHeight - 2),
                                                  static_cast<float> (r.getWidth() - 2 * kPad), 1.0f);
        g.setColour (grey::t1.withAlpha (0.18f));
        g.fillRect (line.expanded (0.0f, 2.0f));
        g.setColour (grey::t1);
        g.fillRect (line);
    }

    if (msgOn_ && ! model_.panelOpen())
    {
        g.setFont (preset (10.0f, 0.04f));
        g.setColour (grey::t2);
        g.drawText (msg_, juce::Rectangle<float> (static_cast<float> (r.getRight() + kMsgGap), 0.0f, static_cast<float> (kMsgW),
                                                  static_cast<float> (kHeight)),
                    juce::Justification::centredLeft, true);
    }
}

// ---- gestures (S:1371-1427 with the list as the value) --------------------------------------------------------------------

void PresetNameLine::press (juce::Point<float> p)
{
    held_ = true;
    moved_ = false;
    last_ = p;
    acc_ = 0.0f;
    v_ = 0.0f;
}

void PresetNameLine::move (juce::Point<float> p, bool shift)
{
    if (! held_)
        return;
    // up or right = more: dy is the page's ((y - y0) - (x - x0))
    const float dy = (p.y - last_.y) - (p.x - last_.x);
    last_ = p;
    if (! moved_)
    {
        acc_ += dy;
        if (std::abs (acc_) < kTapPx)
            return;
        moved_ = true;
        stepOn_ = model_.stepBegin();   // refused while another drag is going on: the gesture then only does nothing
        v_ = static_cast<float> (std::max (0, model_.stepIndex()));
        repaint();
    }
    v_ -= dy * (shift ? kFineK : 1.0f) / static_cast<float> (kStepPx);
    if (stepOn_)
        model_.stepTo (static_cast<int> (std::floor (v_ + 0.5f)));   // JS Math.round
}

void PresetNameLine::release (bool tapAllowed)
{
    if (! held_)
        return;
    const bool m = moved_;
    held_ = false;
    moved_ = false;
    if (m)
    {
        if (stepOn_)
            model_.stepEnd();
        stepOn_ = false;
    }
    else if (tapAllowed && onTap)
        onTap();
    repaint();
}

bool PresetNameLine::cancelGesture()
{
    if (! held_)
        return false;
    const bool m = moved_;
    held_ = false;
    moved_ = false;
    if (m && stepOn_)
        model_.stepCancel();
    stepOn_ = false;
    repaint();
    return true;
}

void PresetNameLine::doubleClick()
{
    // the page: close the panel the first tap opened, then reset (S:1425)
    if (onCloseRequest)
        onCloseRequest();
    model_.loadStart808();
}

bool PresetNameLine::arrow (int lr, int ud)
{
    const int dir = lr != 0 ? lr : ud;
    if (dir == 0)
        return false;
    const int n = model_.size();
    if (n == 0)
        return true;
    const int i = std::max (0, model_.index()) + (dir > 0 ? 1 : -1);
    model_.load (((i % n) + n) % n);
    return true;
}

void PresetNameLine::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    grabKeyboardFocus();
    press (e.position);
}

void PresetNameLine::mouseDrag (const juce::MouseEvent& e)
{
    move (e.position, e.mods.isShiftDown());
}

void PresetNameLine::mouseUp (const juce::MouseEvent& e)
{
    release (e.getNumberOfClicks() < 2);
}

void PresetNameLine::mouseDoubleClick (const juce::MouseEvent&)
{
    doubleClick();
}

void PresetNameLine::mouseEnter (const juce::MouseEvent&)
{
    hover_ = true;
    repaint();
}

void PresetNameLine::mouseExit (const juce::MouseEvent&)
{
    hover_ = false;
    repaint();
}

bool PresetNameLine::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey)
        return cancelGesture();
    if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
    {
        if (onTap)
            onTap();
        return true;
    }
    const auto code = k.getKeyCode();
    const int lr = code == juce::KeyPress::rightKey ? 1 : code == juce::KeyPress::leftKey ? -1 : 0;
    const int ud = code == juce::KeyPress::upKey ? 1 : code == juce::KeyPress::downKey ? -1 : 0;
    return arrow (lr, ud);
}

// ======================================================================================================================
// PresetPanel parts
// ======================================================================================================================

// A flat button: a glyph and a word (S:182 buttons, S:258 the put back link).
class PresetPanel::Flat final : public juce::Component
{
public:
    Flat (juce::String label, const char* glyphPath, float gw, float gh, float fontPx, float kern, juce::Colour iconBase,
          juce::Colour labelBase, float gap, bool underline = false)
        : label_ (std::move (label)), gw_ (gw), gh_ (gh), font_ (preset (fontPx, kern)), iconBase_ (iconBase), labelBase_ (labelBase), gap_ (gap),
          underline_ (underline)
    {
        if (glyphPath != nullptr)
            glyph_ = svg (glyphPath);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    std::function<void()> onClick;

    void setLabel (const juce::String& s)
    {
        label_ = s;
        repaint();
    }
    const juce::String& label() const noexcept { return label_; }
    void setBright (bool b)
    {
        bright_ = b;
        repaint();
    }
    float widthFor (const juce::String& s) const
    {
        return (glyph_.isEmpty() ? 0.0f : gw_ + gap_) + textWidth (font_, s);
    }

    void paint (juce::Graphics& g) override
    {
        const bool hot = hover_ || bright_;
        const float h = static_cast<float> (getHeight());
        float x = 0.0f;
        if (! glyph_.isEmpty())
        {
            auto p = glyph_;
            p.applyTransform (juce::AffineTransform::translation (0.0f, (h - gh_) * 0.5f));
            const auto col = hot ? grey::t1 : iconBase_;
            if (bright_)
            {
                // S:253: a glow round the icon (cached look: wider strokes with low alpha, drawn only while asking)
                g.setColour (col.withAlpha (0.14f));
                g.strokePath (p, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (col.withAlpha (0.3f));
                g.strokePath (p, juce::PathStrokeType (2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            x = gw_ + gap_;
        }
        g.setFont (font_);
        g.setColour (hot ? grey::t1 : labelBase_);
        g.drawText (label_, juce::Rectangle<float> (x, 0.0f, static_cast<float> (getWidth()) - x, h), juce::Justification::centredLeft, false);
        if (underline_)
        {
            g.setColour (juce::Colour (0xff555555));   // S:258
            const float w = textWidth (font_, label_);
            g.fillRect (x, h * 0.5f + 7.0f, w, 1.0f);
        }
    }

    void mouseEnter (const juce::MouseEvent&) override
    {
        hover_ = true;
        repaint();
    }
    void mouseExit (const juce::MouseEvent&) override
    {
        hover_ = false;
        repaint();
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mouseWasClicked() && getLocalBounds().contains (e.getPosition()) && onClick)
            onClick();
    }

private:
    juce::String label_;
    juce::Path glyph_;
    float gw_, gh_;
    juce::Font font_;
    juce::Colour iconBase_, labelBase_;
    float gap_;
    bool underline_, hover_ = false, bright_ = false;
};

// The text field (S:247-250): no box, a line under it that turns light with the focus.
class PresetPanel::Field final : public juce::TextEditor
{
public:
    explicit Field (const juce::String& placeholder)
    {
        setMultiLine (false);
        setReturnKeyStartsNewLine (false);
        setScrollbarsShown (false);
        setFont (preset (11.0f, 0.06f));
        setJustification (juce::Justification::centredLeft);
        setIndents (0, 0);
        setBorder ({});
        setInputRestrictions (kNameMax);
        setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::TextEditor::textColourId, grey::t1);
        setColour (juce::TextEditor::highlightedTextColourId, grey::t1);
        setColour (juce::TextEditor::highlightColourId, juce::Colour (0x40e6e6e6));
        setColour (juce::CaretComponent::caretColourId, grey::t1);
        setTextToShowWhenEmpty (placeholder, kHeadGrey);
        setSelectAllWhenFocused (false);
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        juce::TextEditor::paintOverChildren (g);
        g.setColour (hasKeyboardFocus (true) ? grey::t1 : juce::Colour (0xff333333));
        g.fillRect (0, getHeight() - 1, getWidth(), 1);
    }
};

// The rows (S:234-246): factory, then yours; the actions show on the hovered row and on the current one.
class PresetPanel::Body final : public juce::Component
{
public:
    static constexpr int kPad = 6;   // S:233: the list has 6 px of side padding

    Body (PresetPanel& owner, PresetModel& model) : owner_ (owner), model_ (model)
    {
        folder_ = std::make_unique<Flat> ("show folder", "M1.5 2.5H5.5L7 4H12.5V10.5H1.5Z", 14.0f, 12.0f, 10.0f, 0.06f, kHeadGrey, kHeadGrey, 6.0f);
        folder_->onClick = [this] { owner_.clickShowFolder(); };
        addAndMakeVisible (*folder_);
        ren_ = svg ("M2 11.5L2.8 8.6L9.6 1.8L11.7 3.9L4.9 10.7ZM8.3 3.1L10.4 5.2");
        exp_ = svg ("M7 8.5V1.5M4.2 4.2L7 1.5L9.8 4.2M2 8V11.5H12V8");
        del_ = svg ("M3 2.5L11 10.5M11 2.5L3 10.5");
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    int nf() const { return model_.factoryCount(); }
    int nu() const { return model_.size() - nf(); }
    int yoursHeadY() const { return kHeadRowH + nf() * kRowH + 8; }   // S:235: 8 px before the second header
    int rowY (int i) const
    {
        return i < nf() ? kHeadRowH + i * kRowH : yoursHeadY() + kHeadRowH + (i - nf()) * kRowH;
    }
    int heightForRows() const { return yoursHeadY() + kHeadRowH + std::max (1, nu()) * kRowH; }
    juce::Rectangle<int> rowRect (int i) const { return { 0, rowY (i), getWidth(), kRowH }; }
    int innerRight() const { return getWidth() - kPad; }

    void rebuild (int width)
    {
        setSize (width, heightForRows());
        if (edit_ != nullptr)
        {
            // a refused rename re-reads the list: the field stays where its preset now is; a preset that is gone ends it
            int row = -1;
            for (int i = nf(); i < model_.size(); ++i)
                if (model_.entries()[static_cast<std::size_t> (i)].preset.name == editName_)
                    row = i;
            if (row < 0)
                endRename();
            else
            {
                editRow_ = row;
                edit_->setBounds (kPad + 10, rowY (row) + 1, innerRight() - (kPad + 10), kRowH - 2);
            }
        }
        const float fw = folder_->widthFor ("show folder");
        folder_->setBounds (juce::Rectangle<int> (innerRight() - static_cast<int> (std::ceil (fw)), yoursHeadY(), static_cast<int> (std::ceil (fw)), kHeadRowH));
        if (hover_ >= model_.size())
            hover_ = -1;
        repaint();
    }

    void setHover (int row, int act)
    {
        hover_ = row;
        hoverAct_ = act;
        repaint();
    }

    // ---- hit testing
    struct Hit
    {
        int row = -1, act = -1;   // act: 0 rename, 1 export, 2 delete
        bool operator== (const Hit& o) const { return row == o.row && act == o.act; }
    };

    juce::Rectangle<int> actRect (int row, int act) const
    {
        const bool factory = row < nf();
        const int right = innerRight();
        const int slot = factory ? 0 : (2 - act);   // user: rename, export, delete from the left (S:2312)
        return { right - 24 - slot * 26, rowY (row), 24, kRowH };
    }

    bool actionsShown (int row) const { return row == hover_ || row == model_.index(); }

    Hit hitAt (juce::Point<int> p) const
    {
        Hit h;
        for (int i = 0; i < model_.size(); ++i)
        {
            if (! rowRect (i).contains (p))
                continue;
            h.row = i;
            if (actionsShown (i))
            {
                const bool factory = i < nf();
                for (int a = 0; a < 3; ++a)
                {
                    if (factory && a != 1)
                        continue;
                    if (actRect (i, a).contains (p))
                        h.act = a;
                }
            }
            break;
        }
        return h;
    }

    // ---- rename (S:2326-2334): the name becomes a field
    void beginRename (int row)
    {
        if (row < nf() || row >= model_.size())
            return;
        endRename();
        editRow_ = row;
        editName_ = model_.entries()[static_cast<std::size_t> (row)].preset.name;
        edit_ = std::make_unique<Field> ("name");
        edit_->setText (js (model_.entries()[static_cast<std::size_t> (row)].preset.name), false);
        edit_->setBounds (kPad + 10, rowY (row) + 1, innerRight() - (kPad + 10), kRowH - 2);
        edit_->onReturnKey = [this] { owner_.finishRename (true, edit_->getText()); };
        edit_->onEscapeKey = [this] { owner_.finishRename (false, {}); };
        edit_->onFocusLost = [this]
        {
            juce::Component::SafePointer<Body> self (this);
            juce::MessageManager::callAsync ([self]
                                             {
                                                 if (self != nullptr)
                                                     self->endRename();
                                             });
        };
        addAndMakeVisible (*edit_);
        edit_->grabKeyboardFocus();
        edit_->selectAll();
        repaint();
    }
    void endRename()
    {
        if (edit_ == nullptr)
            return;
        auto e = std::move (edit_);
        editRow_ = -1;
        removeChildComponent (e.get());
        repaint();
    }
    bool renaming() const { return edit_ != nullptr; }
    int renameRow() const { return editRow_; }
    Field* editor() { return edit_.get(); }

    void paint (juce::Graphics& g) override
    {
        const int cur = model_.index();
        const bool ed = model_.edited();
        const auto head = preset (10.0f, 0.08f);
        g.setFont (head);
        g.setColour (kHeadGrey);
        g.drawText ("factory", juce::Rectangle<int> (kPad, 0, 200, kHeadRowH), juce::Justification::centredLeft, false);
        g.drawText ("yours", juce::Rectangle<int> (kPad, yoursHeadY(), 200, kHeadRowH), juce::Justification::centredLeft, false);

        const auto nameFont = preset (11.0f, 0.06f);
        for (int i = 0; i < model_.size(); ++i)
        {
            const auto r = rowRect (i);
            if (! g.getClipBounds().intersects (r))
                continue;
            const bool on = i == cur, hv = i == hover_;
            const bool factory = i < nf();
            const bool showActs = actionsShown (i) && ! (renaming() && renameRow() == i);

            if (on)
            {
                // S:237-238: a 1 px line at the left, 6 px in from the top and the bottom, with a glow
                g.setColour (grey::t1.withAlpha (0.2f));
                g.fillRect (static_cast<float> (kPad) - 1.5f, static_cast<float> (r.getY() + 6), 4.0f, static_cast<float> (kRowH - 12));
                g.setColour (grey::t1);
                g.fillRect (kPad, r.getY() + 6, 1, kRowH - 12);
            }

            if (! (renaming() && renameRow() == i))
            {
                const int actsW = showActs ? (factory ? 24 : 76) : 0;
                const float nameX = static_cast<float> (kPad + 10);
                const float avail = static_cast<float> (innerRight() - actsW) - nameX - 7.0f - 5.0f;
                const auto name = js (model_.entries()[static_cast<std::size_t> (i)].preset.name);
                const float nw = std::min (textWidth (nameFont, name), avail);
                g.setFont (nameFont);
                g.setColour (on || hv ? grey::t1 : grey::t2);
                g.drawText (name, juce::Rectangle<float> (nameX, static_cast<float> (r.getY()), nw + 1.0f, static_cast<float> (kRowH)),
                            juce::Justification::centredLeft, true);
                if (on && ed)
                {
                    const float cx = nameX + nw + 7.0f + 2.5f, cy = static_cast<float> (r.getY()) + static_cast<float> (kRowH) * 0.5f;
                    g.setColour (grey::t1.withAlpha (0.07f));
                    g.fillEllipse (cx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
                    g.setColour (grey::t1.withAlpha (0.14f));
                    g.fillEllipse (cx - 3.8f, cy - 3.8f, 7.6f, 7.6f);
                    g.setColour (grey::t1);
                    g.fillEllipse (cx - 2.5f, cy - 2.5f, 5.0f, 5.0f);
                }
            }

            if (showActs)
            {
                for (int a = 0; a < 3; ++a)
                {
                    if (factory && a != 1)
                        continue;
                    const auto ar = actRect (i, a);
                    auto p = a == 0 ? ren_ : a == 1 ? exp_ : del_;
                    p.applyTransform (juce::AffineTransform::translation (static_cast<float> (ar.getX() + 5), static_cast<float> (ar.getY() + 6)));
                    g.setColour (hv && hoverAct_ == a ? grey::t1 : kIconGrey);
                    g.strokePath (p, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
            }
        }

        if (nu() == 0)
        {
            g.setFont (preset (10.0f, 0.0f));
            g.setColour (kHeadGrey);
            g.drawText ("nothing saved yet", juce::Rectangle<int> (kPad + 10, yoursHeadY() + kHeadRowH, 250, kRowH), juce::Justification::centredLeft, false);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto h = hitAt (e.getPosition());
        if (h.row != hover_ || h.act != hoverAct_)
            setHover (h.row, h.act);
    }
    void mouseExit (const juce::MouseEvent&) override
    {
        if (hover_ != -1)
            setHover (-1, -1);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        down_ = hitAt (e.getPosition());
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const auto h = hitAt (e.getPosition());
        if (! e.mouseWasClicked() || h.row < 0 || ! (h == down_))
            return;
        if (h.act == 0)
            owner_.clickRename (h.row);
        else if (h.act == 1)
            owner_.clickExport (h.row);
        else if (h.act == 2)
            owner_.clickDelete (h.row);
        else
            owner_.clickRow (h.row);
    }

private:
    static constexpr int kRowH = PresetPanel::kRowH, kHeadRowH = PresetPanel::kHeadRowH;

    PresetPanel& owner_;
    PresetModel& model_;
    std::unique_ptr<Flat> folder_;
    std::unique_ptr<Field> edit_;
    juce::Path ren_, exp_, del_;
    int hover_ = -1, hoverAct_ = -1, editRow_ = -1;
    std::string editName_;
    Hit down_;
};

// ======================================================================================================================
// PresetPanel
// ======================================================================================================================

PresetPanel::PresetPanel (PresetModel& m) : Panel ("presets", kContentW, 200), model_ (m)
{
    body_ = std::make_unique<Body> (*this, model_);
    view_ = std::make_unique<juce::Viewport>();
    view_->setViewedComponent (body_.get(), false);
    view_->setScrollBarsShown (true, false);
    view_->setScrollBarThickness (6);
    view_->getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, juce::Colour (0xff2a2a2a));
    view_->getVerticalScrollBar().setColour (juce::ScrollBar::backgroundColourId, juce::Colours::transparentBlack);
    view_->getVerticalScrollBar().setColour (juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (*view_);

    field_ = std::make_unique<Field> ("name");
    field_->setTitle ("name for the saved preset");
    field_->onReturnKey = [this] { pressSave(); };
    field_->onEscapeKey = [this]
    {
        if (ask_.isNotEmpty())
        {
            askOff();
            setWord (model_.idleText(), false);
        }
        else
            field_->giveAwayKeyboardFocus();
    };
    field_->onTextChange = [this]
    {
        if (ask_.isNotEmpty())
        {
            askOff();
            setWord (model_.idleText(), false);
        }
    };
    addAndMakeVisible (*field_);

    saveBtn_ = std::make_unique<Flat> ("save", "M8 1.5H18L20.5 4V13.5H8ZM11 1.5V5.5H16.5V1.5M11 13.5V9.5H17.5V13.5", 28.0f, 15.0f, 11.0f, 0.06f, kIconGrey,
                                       grey::t2, 7.0f);
    saveBtn_->setTitle ("save the whole sound under this name");
    saveBtn_->onClick = [this] { pressSave(); };
    addAndMakeVisible (*saveBtn_);
    exportAllBtn_ = std::make_unique<Flat> ("export all", "M14 10V1.5M10.5 5L14 1.5L17.5 5M6 9.5V13.5H22V9.5", 28.0f, 15.0f, 11.0f, 0.06f, kIconGrey, grey::t2, 7.0f);
    exportAllBtn_->setTitle ("all your presets as one .json file");
    exportAllBtn_->onClick = [this] { clickExportAll(); };
    addAndMakeVisible (*exportAllBtn_);
    importBtn_ = std::make_unique<Flat> ("import", "M14 1.5V10M10.5 6.5L14 10L17.5 6.5M6 9.5V13.5H22V9.5", 28.0f, 15.0f, 11.0f, 0.06f, kIconGrey, grey::t2, 7.0f);
    importBtn_->setTitle ("add presets from a .json file. Dropping the file on the plugin does the same");
    importBtn_->onClick = [this] { clickImport(); };
    addAndMakeVisible (*importBtn_);
    putBackBtn_ = std::make_unique<Flat> ("put back", nullptr, 0.0f, 0.0f, 10.0f, 0.04f, grey::t1, grey::t1, 0.0f, true);
    putBackBtn_->onClick = [this] { clickPutBack(); };
    addChildComponent (*putBackBtn_);

    word_ = model_.idleText();
    model_.addListener (this);
    rebuildLists();
}

PresetPanel::~PresetPanel()
{
    model_.removeListener (this);
    model_.setPanelOpen (false);
}

juce::String PresetPanel::readout() const
{
    return emph (js (model_.currentName())) + "  " + (model_.edited() ? "edited" : model_.currentIsFactory() ? "factory" : "yours");
}

void PresetPanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black);   // S:232: solid, no icon shows through the list
    Panel::paint (g);
}

void PresetPanel::paintContent (juce::Graphics& g, juce::Rectangle<int>)
{
    // the line over the save block (S:251), the word line (S:2296, S:259)
    g.setColour (juce::Colour (0xff1c1c1c));
    g.fillRect (ruleRect_);
    g.setFont (preset (10.0f, 0.04f));
    g.setColour (wordHot_ ? grey::t2 : grey::t3);
    auto r = wordRect_;
    if (putBackShown_)
        r.removeFromRight (64);
    g.drawFittedText (word_, r, juce::Justification::topLeft, 2, 1.0f);
}

void PresetPanel::layoutContent (juce::Rectangle<int> area)
{
    if (view_ == nullptr)
        return;
    const int listH = std::min (body_->heightForRows(), kListMaxH);
    int y = area.getY() + 8;
    view_->setBounds (area.getX() - Body::kPad, y, area.getWidth() + 2 * Body::kPad, listH);
    body_->rebuild (std::max (100, view_->getMaximumVisibleWidth()));
    y += listH + 12;
    ruleRect_ = { area.getX(), y, area.getWidth(), 1 };
    y += 1 + 10;
    const int btnW = static_cast<int> (std::ceil (std::max (saveBtn_->widthFor ("save"), saveBtn_->widthFor ("replace"))));
    saveBtn_->setBounds (area.getRight() - btnW, y, btnW, 30);
    field_->setBounds (area.getX(), y + 4, area.getWidth() - btnW - 16, 22);
    y += 30 + 2;
    const int ew = static_cast<int> (std::ceil (exportAllBtn_->widthFor ("export all")));
    const int iw = static_cast<int> (std::ceil (importBtn_->widthFor ("import")));
    exportAllBtn_->setBounds (area.getX(), y, ew, 30);
    importBtn_->setBounds (area.getX() + ew + 16, y, iw, 30);
    y += 30 + 8;
    wordRect_ = { area.getX(), y, area.getWidth(), 28 };
    putBackBtn_->setBounds (area.getRight() - 56, y, 56, 14);
}

int PresetPanel::contentHeight() const
{
    return 8 + std::min (body_->heightForRows(), kListMaxH) + 12 + 1 + 10 + 30 + 2 + 30 + 8 + 28;
}

void PresetPanel::relayoutAll()
{
    const int h = contentHeight();
    if (h != contentBounds().getHeight())
        setContentSize (kContentW, h);   // resized -> layoutContent
    else
        layoutContent (contentBounds());
    repaint();
}

void PresetPanel::rebuildLists()
{
    relayoutAll();
    refreshReadout();
}

void PresetPanel::setWord (const juce::String& text, bool hot)
{
    word_ = text;
    wordHot_ = hot;
    if (! hot || ! model_.messageHasPutBack())
        putBackShown_ = false;
    putBackBtn_->setVisible (putBackShown_);
    repaint (wordRect_.expanded (2));
}

void PresetPanel::presetsChanged()
{
    rebuildLists();
}

void PresetPanel::presetMessage (const juce::String& text, bool withPutBack)
{
    putBackShown_ = withPutBack;
    setWord (text, true);
    putBackShown_ = withPutBack;
    putBackBtn_->setVisible (putBackShown_);
}

void PresetPanel::askOff()
{
    ask_ = {};
    saveBtn_->setLabel ("save");
    saveBtn_->setBright (false);
}

void PresetPanel::visibilityChanged()
{
    if (isVisible())
    {
        model_.setPanelOpen (true);
        opened();
    }
    else
    {
        model_.setPanelOpen (false);
        askOff();
        body_->endRename();
        if (field_->hasKeyboardFocus (true))
            field_->giveAwayKeyboardFocus();
    }
}

void PresetPanel::opened()
{
    askOff();
    model_.forgetRemoved();
    putBackShown_ = false;
    putBackBtn_->setVisible (false);
    setWord (model_.idleText(), false);
    const int i = model_.index();
    const bool mine = i >= 0 && ! model_.entries()[static_cast<std::size_t> (i)].factory;
    field_->setText (mine ? js (model_.entries()[static_cast<std::size_t> (i)].preset.name)
                          : js (model_.freeName (model_.currentName().empty() ? "kick" : model_.currentName())),
                     false);
    relayoutAll();
    if (i >= 0)
    {
        // block: nearest (S:2356)
        const auto r = body_->rowRect (i);
        const int top = view_->getViewPositionY(), h = view_->getMaximumVisibleHeight();
        if (r.getY() < top)
            view_->setViewPosition (0, r.getY());
        else if (r.getBottom() > top + h)
            view_->setViewPosition (0, r.getBottom() - h);
    }
}

// ---- what the buttons do -------------------------------------------------------------------------------------------------

void PresetPanel::clickRow (int index)
{
    askOff();
    if (index < 0 || index >= model_.size())
        return;
    const auto name = js (model_.entries()[static_cast<std::size_t> (index)].preset.name);
    if (model_.load (index))
        model_.say ("loaded \"" + name + "\"");
}

void PresetPanel::clickRename (int index)
{
    body_->beginRename (index);
}

bool PresetPanel::renaming() const noexcept
{
    return body_->renaming();
}

void PresetPanel::finishRename (bool accept, const juce::String& text)
{
    const int row = body_->renameRow();
    if (row < 0 || row >= model_.size())
    {
        body_->endRename();
        return;
    }
    if (! accept)
    {
        body_->endRename();
        return;
    }
    const auto from = model_.entries()[static_cast<std::size_t> (row)].preset.name;
    juce::Component::SafePointer<PresetPanel> self (this);
    model_.rename (from, cleanPresetName (utf8 (text)),
                   [self] (const StoreResult& r)
                   {
                       if (self == nullptr)
                           return;
                       if (r.ok)
                           self->body_->endRename();   // a refused name keeps the field open (page S:2331)
                       else if (auto* e = self->body_->editor())
                           e->grabKeyboardFocus();
                   });
}

void PresetPanel::clickDelete (int index)
{
    if (index < 0 || index >= model_.size() || model_.entries()[static_cast<std::size_t> (index)].factory)
        return;
    model_.remove (model_.entries()[static_cast<std::size_t> (index)].preset.name);
}

void PresetPanel::pick (PickKind kind, const juce::File& suggested, std::function<void (std::vector<juce::File>)> done)
{
    if (pickFile)
    {
        pickFile (kind, suggested, std::move (done));
        return;
    }
    chooser_ = std::make_unique<juce::FileChooser> (kind == PickKind::saveFile ? "export preset" : "import presets", suggested, "*.json");
    const int flags = kind == PickKind::saveFile
                          ? juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                | juce::FileBrowserComponent::warnAboutOverwriting
                          : juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                | juce::FileBrowserComponent::canSelectMultipleItems;
    chooser_->launchAsync (flags,
                           [done = std::move (done)] (const juce::FileChooser& fc)
                           {
                               std::vector<juce::File> files;
                               for (const auto& f : fc.getResults())
                                   files.push_back (f);
                               done (std::move (files));
                           });
}

void PresetPanel::clickExport (int index)
{
    if (index < 0 || index >= model_.size())
        return;
    const auto name = model_.entries()[static_cast<std::size_t> (index)].preset.name;
    const auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (js (PresetStore::exportFileName (name)));
    PresetModel* m = &model_;
    pick (PickKind::saveFile, start,
          [m, name] (std::vector<juce::File> files)
          {
              if (files.empty())
                  return;
              for (int i = 0; i < m->size(); ++i)
                  if (m->entries()[static_cast<std::size_t> (i)].preset.name == name)
                  {
                      m->exportOne (i, files.front());
                      return;
                  }
          });
}

void PresetPanel::clickExportAll()
{
    const auto start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (PresetStore::kBankFileName);
    PresetModel* m = &model_;
    pick (PickKind::saveFile, start,
          [m] (std::vector<juce::File> files)
          {
              if (! files.empty())
                  m->exportAll (files.front());
          });
}

void PresetPanel::clickImport()
{
    PresetModel* m = &model_;
    pick (PickKind::openFiles, juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
          [m] (std::vector<juce::File> files) { m->importFiles (files); });
}

void PresetPanel::clickShowFolder()
{
    const auto dir = model_.directory();
    if (reveal)
        reveal (dir);
    else if (dir.isDirectory())
        dir.revealToUser();
    else
        model_.say ("no folder yet: it is made when you save a preset");
}

void PresetPanel::clickPutBack()
{
    model_.putBack();
}

void PresetPanel::pressSave()
{
    const auto n = js (cleanPresetName (utf8 (field_->getText())));
    const bool sure = ask_.isNotEmpty() && ask_ == n.toLowerCase();
    juce::Component::SafePointer<PresetPanel> self (this);
    model_.save (utf8 (n), sure,
                 [self, n] (const StoreResult& r)
                 {
                     if (self == nullptr)
                         return;
                     if (r.taken)
                     {
                         self->ask_ = n.toLowerCase();
                         self->saveBtn_->setLabel ("replace");
                         self->saveBtn_->setBright (true);
                     }
                     else
                     {
                         self->askOff();
                         if (r.ok)
                             self->field_->setText (js (r.name), false);
                     }
                 });
}

void PresetPanel::setNameText (const juce::String& t)
{
    field_->setText (t, false);
    if (field_->onTextChange)
        field_->onTextChange();   // what typing does (the editor posts it, the tests have no message loop)
}

juce::String PresetPanel::nameText() const
{
    return field_->getText();
}

juce::String PresetPanel::saveLabel() const
{
    return saveBtn_->label();
}

juce::Rectangle<int> PresetPanel::rowBounds (int index) const
{
    auto r = body_->rowRect (index);
    return r.translated (view_->getX() - view_->getViewPositionX(), view_->getY() - view_->getViewPositionY());
}

void PresetPanel::setHoverForTest (int index)
{
    body_->setHover (index, -1);
}

int PresetPanel::listHeight() const
{
    return view_->getHeight();
}

} // namespace bd::plugin::ui
