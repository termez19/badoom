#include "plugin/ui/Editor.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <limits>
#include <mutex>
#include <thread>

#include "core/dirt_params.h"
#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"
#include "plugin/PresetStore.h"
#include "plugin/ui/HelpPanel.h"
#include "plugin/ui/Logo.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PanelClip.h"
#include "plugin/ui/PanelDirt.h"
#include "plugin/ui/PanelFilter.h"
#include "plugin/ui/PanelGlide.h"
#include "plugin/ui/PanelLayer.h"
#include "plugin/ui/PanelWave.h"
#include "plugin/ui/PanelWide.h"
#include "plugin/ui/FxLayer.h"
#include "plugin/ui/Glyphs.h"
#include "plugin/ui/PresetPanel.h"
#include "plugin/ui/SampleLoader.h"
#include "plugin/ui/SnapBlock.h"
#include "plugin/ui/StageEditor.h"
#include "plugin/ui/StageView.h"
#include "plugin/ui/TopBar.h"
#include "plugin/ui/WindowChrome.h"
#include "plugin/ui/WaveLayer.h"

namespace bd::plugin::ui
{

namespace
{
    std::atomic<std::uint64_t> gListenerCalls { 0 };
    int gLiveEditors = 0;   // message thread only; the glyph caches are shared by all editors and freed with the last one

    juce::File& presetDirOverride()
    {
        static juce::File dir;
        return dir;
    }

    // Which icon of the row shows a host parameter in its glyph or its look (nullopt: none).
    std::optional<Setting> glyphSettingOf (const char* id)
    {
        const auto is = [id] (const char* s) { return std::strcmp (id, s) == 0; };
        if (is ("playStyle")) return Setting::play;
        if (is ("wave")) return Setting::wave;
        if (is ("glideMode")) return Setting::glide;
        if (std::strncmp (id, "dirt", 4) == 0) return Setting::dirt;
        if (is ("filterAmount") || is ("filterSlope") || is ("filterRes")) return Setting::filter;
        if (is ("wideAmount")) return Setting::wide;
        if (is ("outPush") || is ("outMode") || is ("outKnee")) return Setting::clip;
        // LAYERS shows the MIX lanes it drags (tick, sample, noise)
        if (is ("mixHitDb") || is ("mixHitOn") || is ("mixSampleDb") || is ("mixSampleOn") || is ("mixNoiseDb") || is ("mixNoiseOn"))
            return Setting::layer;
        return std::nullopt;
    }

    // The glyph box IconControl / FlatButton hand over is already the fitted 26:14 rectangle; the Glyphs functions fit
    // into a whole cell (80 % of its width, glyphFit). This cell gives back the same rectangle.
    juce::Rectangle<float> cellFor (juce::Rectangle<float> fitted)
    {
        return fitted.withSizeKeepingCentre (fitted.getWidth() / 0.8f, fitted.getHeight() / 0.8f);
    }

    // The frame of a file drag over the window (the page's #pdrop, S:259-260, 2359): inset 10 px, a 1 px #555 border,
    // black .82, the words in t1 13 px, centred. No mouse.
    class DropFrame final : public juce::Component
    {
    public:
        DropFrame()
        {
            setInterceptsMouseClicks (false, false);
            setOpaque (false);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().reduced (10).toFloat();
            g.setColour (juce::Colours::black.withAlpha (0.82f));
            g.fillRect (r);
            g.setColour (grey::t3);   // #555
            g.drawRect (r, 1.0f);
            g.setColour (grey::t1);
            g.setFont (mono (13.0f));
            g.drawText ("drop a .wav sample or a .json preset", r, juce::Justification::centred, false);
        }
    };

    bool isJson (const juce::File& f)
    {
        return f.existsAsFile() && f.hasFileExtension ("json");
    }

    constexpr double kFrameMs = 1000.0 / 60.0;   // playAt runs the frames of a 60 Hz display

    // The view was played at this release (the time release of the plugin, PLAN C5): no withRelease needed. The parameter
    // is snapped to 0.1 ms where the spec reads it (SpecParams.cpp), so half a step is the same release.
    // The extra points of the release (release.pts) are part of it: a move of a point alone plays the take again.
    bool sameRelease (const bd::WaveView& v, double relMs, double relC, const std::vector<bd::RelPt>& relPts)
    {
        return v.playedOpts.relTime && std::abs (v.playedOpts.relMs - relMs) < 0.05
            && std::abs (v.playedOpts.relC - relC) < 1e-9 && v.playedOpts.relPts == relPts;
    }
}

// =====================================================================================================================
// The view worker (W9-A): withStems of a root view whose stems are pending, withRelease at the release of the parameters
// (a move of R plays the private take again, no render; PLAN C6). One thread, one waiting job: a newer job replaces the
// one not started yet. The stems of the last root are kept, so a drag of R does not build them again. The result is
// handed to the message thread through Editor's AsyncUpdater (deliver). Never the audio thread.
// =====================================================================================================================

class Editor::ViewWorker
{
public:
    struct Job
    {
        std::uint64_t seq = 0;
        std::shared_ptr<const bd::WaveView> src;   // the processor's root view (seenView_)
        bool stems = false;                        // src->stemsPending: build them first
        bool release = false;                      // play it again at relMs / relC
        double relMs = 100.0, relC = -0.3;
        std::vector<bd::RelPt> relPts;             // the extra points of the release (a small copy, message thread)
    };
    struct Done
    {
        std::uint64_t seq = 0;
        std::shared_ptr<const bd::WaveView> src, base, shown;   // base = src with stems; shown = base at the release
    };

    explicit ViewWorker (std::function<void()> deliver) : deliver_ (std::move (deliver))
    {
        thread_ = std::thread ([this] { run(); });
    }

    ~ViewWorker()
    {
        {
            const std::lock_guard<std::mutex> lock (mu_);
            stop_ = true;
        }
        cv_.notify_all();
        thread_.join();
    }

    void post (Job job)
    {
        {
            const std::lock_guard<std::mutex> lock (mu_);
            job_ = std::move (job);
        }
        cv_.notify_all();
    }

    std::optional<Done> take()
    {
        const std::lock_guard<std::mutex> lock (mu_);
        auto d = std::move (done_);
        done_.reset();
        return d;
    }

    bool waitIdle (int timeoutMs)
    {
        std::unique_lock<std::mutex> lock (mu_);
        return idleCv_.wait_for (lock, std::chrono::milliseconds (std::max (0, timeoutMs)),
                                 [this] { return ! job_.has_value() && ! busy_; });
    }

    std::uint64_t built() const noexcept { return built_.load (std::memory_order_relaxed); }

private:
    void run()
    {
        for (;;)
        {
            Job job;
            {
                std::unique_lock<std::mutex> lock (mu_);
                cv_.wait (lock, [this] { return stop_ || job_.has_value(); });
                if (stop_)
                    return;
                job = std::move (*job_);
                job_.reset();
                busy_ = true;
            }
            Done d;
            d.seq = job.seq;
            d.src = job.src;
            d.base = job.src;
            if (job.src != nullptr && job.stems)
            {
                if (job.src == stemSrc_ && stemBase_ != nullptr)
                    d.base = stemBase_;
                else
                {
                    d.base = bd::withStems (*job.src);
                    built_.fetch_add (1, std::memory_order_relaxed);
                    stemSrc_ = job.src;
                    stemBase_ = d.base;
                }
            }
            d.shown = d.base;
            if (d.base != nullptr && job.release)
            {
                d.shown = bd::withRelease (*d.base, job.relMs, job.relC, job.relPts);
                built_.fetch_add (1, std::memory_order_relaxed);
            }
            {
                const std::lock_guard<std::mutex> lock (mu_);
                done_ = std::move (d);
                busy_ = false;
            }
            idleCv_.notify_all();
            deliver_();
        }
    }

    std::function<void()> deliver_;
    std::mutex mu_;
    std::condition_variable cv_, idleCv_;
    std::optional<Job> job_;
    std::optional<Done> done_;
    bool busy_ = false, stop_ = false;
    std::atomic<std::uint64_t> built_ { 0 };
    std::shared_ptr<const bd::WaveView> stemSrc_, stemBase_;   // worker thread only
    std::thread thread_;   // last: starts after every member above exists
};

// =====================================================================================================================
// Frame, look
// =====================================================================================================================

Frame::Frame()
{
    setOpaque (true);
    setInterceptsMouseClicks (false, true);
    setBounds (frame::bounds());
}

void Frame::paint (juce::Graphics& g)
{
    g.fillAll (grey::bg);   // S:9 --bg

    // The outlines of the stage (S:263-264) and the left block (#lbox), 1 px #161616 (part1.html:120); the stage layers
    // (B5-A) are drawn over them. The outline of the slot is over its panel: PanelHost draws it.
    g.setColour (grey::frame);
    g.drawRect (frame::stage(), 1);
    g.drawRect (frame::leftBlock(), 1);

    if (readout_.isNotEmpty())
    {
        g.setColour (grey::t3);   // #dh .dn: 10 px, letter-spacing .04em, --t3
        g.setFont (mono (10.0f).withExtraKerningFactor (0.04f));
        g.drawText (readout_, readoutBounds(), juce::Justification::centredRight, false);
    }
}

// #dh: right 280 px (#app.band), top 8, 26 px high (part1.html:62, 128)
juce::Rectangle<int> Frame::readoutBounds()
{
    return { frame::buttonX0 - 200, 8, 200, 26 };
}

void Frame::setReadout (const juce::String& s)
{
    if (s == readout_)
        return;
    readout_ = s;
    repaint (readoutBounds());
}

ShellLook::ShellLook()
{
    setColour (juce::ResizableWindow::backgroundColourId, grey::bg);
}

void ShellLook::drawCornerResizer (juce::Graphics& g, int w, int h, bool isMouseOver, bool isMouseDragging)
{
    const auto c = (isMouseOver || isMouseDragging) ? grey::t3 : grey::dim;
    g.setColour (c);
    const float size = static_cast<float> (std::min (w, h));
    for (float i = 0.3f; i < 1.0f; i += 0.3f)
        g.drawLine (static_cast<float> (w) - size * i, static_cast<float> (h) - 1.0f,
                    static_cast<float> (w) - 1.0f, static_cast<float> (h) - size * i, 1.0f);
}

// =====================================================================================================================
// Editor
// =====================================================================================================================

namespace
{
    constexpr const char* kRootName = "A1";   // the root key = MIDI 33 (NameWatch says "a1" for the file name)
}

juce::Rectangle<int> Editor::logoBounds (bool standalone)
{
    // #logo 120 x 26 at the bottom of the 38 px line, x = padding 20; #lc = the box + 10 / 4 px (S:33-36, 207-208).
    // Standalone (C13): the box starts at WindowChrome::logoX, after the dots and the gear.
    const int boxX = standalone ? WindowChrome::logoX : frame::padX;
    const int boxY = frame::logoH - Logo::kH;
    return { boxX - Logo::kPadX, boxY - Logo::kPadY, Logo::kW + 2 * Logo::kPadX, Logo::kH + 2 * Logo::kPadY };
}

juce::Rectangle<int> Editor::nameLineBounds (bool standalone)
{
    // #top .l gap 20 px after the logo box (S:208); #pslot 26 px high, bottom-aligned (S:221).
    const int boxX = standalone ? WindowChrome::logoX : frame::padX;
    return { boxX + Logo::kW + 20, frame::logoH - PresetNameLine::kHeight, PresetNameLine::kWidth, PresetNameLine::kHeight };
}

// The preset name and the root note for the file name of the drag .wav (C12): the logo is told whenever the current preset
// changes (load, save, rename, delete), never per frame.
struct Editor::NameWatch final : private PresetModel::Listener
{
    NameWatch (PresetModel& m, Logo& l) : model (m), logo (l)
    {
        model.addListener (this);
        push();
    }
    ~NameWatch() override { model.removeListener (this); }
    void push() { logo.setDragName (juce::String::fromUTF8 (model.currentName().c_str()), "a1"); }   // the root key = MIDI 33
    void presetsChanged() override { push(); }

    PresetModel& model;
    Logo& logo;
};

void Editor::setPresetDirectoryForTest (const juce::File& dir)
{
    presetDirOverride() = dir;
}

std::uint64_t Editor::uiListenerCallsForTest() noexcept
{
    return gListenerCalls.load (std::memory_order_relaxed);
}

Editor::Editor (Processor& p)
    : juce::AudioProcessorEditor (p),
      proc_ (p),
      anim_ (*this),
      history_ (p),
      ctx_ { p, anim_, {}, {} }
{
    ++gLiveEditors;
    standalone_ = p.wrapperType == juce::AudioProcessor::wrapperType_Standalone;
    setLookAndFeel (&look_);
    setOpaque (true);
    setWantsKeyboardFocus (true);
    addAndMakeVisible (frame_);

    // History hooks of every component: one step per gesture (PLAN 3.12).
    ctx_.beginEdit = [this] { history_.begin(); };
    ctx_.endEdit = [this] {
        history_.end();
        afterEdit();
    };
    history_.setOnChange ([this] { refreshUndo(); });

    // Presets (PLAN 3.10): loading = applySnapshot inside one history step (the model calls beginEdit / endEdit around it).
    {
        const auto& dir = presetDirOverride();
        presetStore_ = dir != juce::File() ? std::make_unique<PresetStore> (dir) : std::make_unique<PresetStore>();
        PresetHooks h;
        h.capture = [this] { return proc_.captureSnapshot(); };
        h.onApply = [this] (const state::Snapshot& s) { proc_.applySnapshot (s); };
        h.busy = [this] { return history_.gestureOpen(); };
        h.beginEdit = [this] { history_.begin(); };
        h.endEdit = [this] {
            history_.end();
            afterEdit();
        };
        presetModel_ = std::make_unique<PresetModel> (*presetStore_, std::move (h));
    }

    panelHost_ = std::make_unique<PanelHost>();
    topBar_ = std::make_unique<TopBar> (ctx_);
    logo_ = std::make_unique<Logo>();
    nameLine_ = std::make_unique<PresetNameLine> (*presetModel_);
    filter_ = std::make_unique<PanelFilter> (ctx_);
    wide_ = std::make_unique<PanelWide> (ctx_);
    clip_ = std::make_unique<PanelClip> (ctx_);
    dirt_ = std::make_unique<PanelDirt> (ctx_);
    wave_ = std::make_unique<PanelWave> (ctx_);
    glide_ = std::make_unique<PanelGlide> (ctx_);
    layer_ = std::make_unique<PanelLayer> (ctx_);
    help_ = std::make_unique<HelpPanel>();
    presetPanel_ = std::make_unique<PresetPanel> (*presetModel_);

    logo_->setBounds (logoBounds (standalone_));
    nameLine_->setBounds (nameLineBounds (standalone_));
    topBar_->setBounds (frame::iconGrid());
    topBar_->buttons().setBounds (frame::buttonRow());
    panelHost_->setBounds (frame::bounds());
    panelHost_->setSlot (frame::slot());
    if (standalone_)
    {
        // The Standalone window has no system bar: the dots, the gear and the handle of the window sit in the logo line,
        // BEHIND the logo, the name and the buttons (they take their own clicks, the chrome the empty places).
        chrome_ = std::make_unique<WindowChrome>();
        chrome_->setBounds (WindowChrome::bounds());
        frame_.addAndMakeVisible (*chrome_);
        chrome_->toBack();
    }
    frame_.addAndMakeVisible (*logo_);
    frame_.addAndMakeVisible (*nameLine_);
    nameWatch_ = std::make_unique<NameWatch> (*presetModel_, *logo_);
    frame_.addAndMakeVisible (*topBar_);
    frame_.addAndMakeVisible (topBar_->buttons());
    buildStage();
    buildConsole();
    frame_.addAndMakeVisible (*panelHost_);   // over the stage: the open panel is over everything but a file drag
    dropFrame_ = std::make_unique<DropFrame>();
    dropFrame_->setBounds (frame::bounds());
    frame_.addChildComponent (*dropFrame_);

    // Every host parameter: the glyph inputs (only on a change, never per frame) and the "edited" dot of the preset.
    const auto& defs = paramDefs();
    bindings_.reserve (defs.size());
    for (std::size_t i = 0; i < defs.size(); ++i)
        bindings_.push_back (std::make_unique<ParamBinding> (proc_, defs[i].id, [this, i] { onParam (i); }));
    for (std::size_t i = 0; i < defs.size(); ++i)
        onParam (i);
    buildGlyphs();

    topBar_->onPanel = [this] (Setting s, juce::Rectangle<int> b) {
        if (auto* panel = panelFor (s))
            togglePanel (*panel, b);
    };
    topBar_->onHelp = [this] { togglePanel (*help_, helpBounds()); };
    topBar_->onUndo = [this] { history_.undo(); };
    topBar_->onRedo = [this] { history_.redo(); };
    topBar_->onSnap = [this] { toggleSnap(); };
    topBar_->onPlay = [this] (bool down) { setPlay (down); };
    topBar_->setSnap (proc_.uiState().snap);
    refreshUndo();

    nameLine_->onTap = [this] { panelHost_->togglePopup (*presetPanel_, presetAnchor()); };
    nameLine_->onCloseRequest = [this] {
        if (panelHost_->current() == presetPanel_.get())
            panelHost_->close();
    };
    panelHost_->onOpenChange = [this] (Panel& panel, bool open) { onOpenChange (panel, open); };
    // The slot always shows a panel: WAVE at the start (C9). Like the mockup (part5h-below.html:223, shot-v10-toph-low.png)
    // this first open is a 'before' too: "before wave", the sound as it starts ('…' until the root is rendered).
    panelHost_->open (*wave_, iconBounds (Setting::wave));

    // The processor tells the editor (from its 30 ms timer, message thread) when the view, the curves or the hits changed.
    // A note already sounding when the editor opens is not replayed on the stage.
    play_ = proc_.playInfo();
    anim_.addOnFrame (this);
    proc_.setUiListener ([this] {
        gListenerCalls.fetch_add (1, std::memory_order_relaxed);
        onProcessorChange();
    });
    onProcessorChange();

    setResizable (true, true);
    setResizeLimits (kMinW, kMinH, kMaxW, kMaxH);
    getConstrainer()->setFixedAspectRatio (static_cast<double> (frame::aspect));

    const auto saved = proc_.uiSize();
    const auto start = saved.isSet() ? constrained (saved.w, saved.h) : juce::Rectangle<int> (kDefaultW, kDefaultH);
    setSize (start.getWidth(), start.getHeight());
    ready_ = true;
}

Editor::~Editor()
{
    viewWorker_.reset();   // joins: nothing comes from the worker any more
    nameWatch_.reset();
    cancelPendingUpdate();
    proc_.setUiListener ({});
    anim_.removeOnFrame (this);
    anim_.want (&playWatchTag_, false);
    anim_.want (&mixHeadTag_, false);
    if (playDown_ || spaceDown_)
        proc_.previewNote (false);   // a held play button or space must not leave the note on

    // Nothing may reach the history or the bar while the parts go away.
    ctx_.beginEdit = nullptr;
    ctx_.endEdit = nullptr;
    history_.setOnChange ({});
    stageEditor_->onLive = nullptr;
    stageView_->onViewChanged = nullptr;
    fx_->onShake = nullptr;
    mix_->onOpen = nullptr;
    mix_->onLoadSample = nullptr;
    snaps_->onShowView = nullptr;
    panelHost_->onOpenChange = nullptr;
    panelHost_->closeAll();

    setLookAndFeel (nullptr);

    if (--gLiveEditors == 0)
        clearGlyphCaches();
}

juce::Rectangle<int> Editor::constrained (int w, int h) const
{
    juce::Rectangle<int> r (0, 0, std::max (w, 1), std::max (h, 1));
    const auto big = std::numeric_limits<int>::max() / 4;
    if (auto* c = const_cast<Editor*> (this)->getConstrainer())
        c->checkBounds (r, getBounds().withZeroOrigin(), { 0, 0, big, big }, false, false, true, true);
    return r.withZeroOrigin();
}

void Editor::paint (juce::Graphics& g)
{
    g.fillAll (grey::bg);   // letterbox if a host forces a size off 10:7
}

void Editor::resized()
{
    const float w = static_cast<float> (getWidth()), h = static_cast<float> (getHeight());
    scale_ = std::max (0.01f, std::min (w / static_cast<float> (frame::w), h / static_cast<float> (frame::h)));
    const float dx = (w - static_cast<float> (frame::w) * scale_) * 0.5f;
    const float dy = (h - static_cast<float> (frame::h) * scale_) * 0.5f;
    frame_.setTransform (juce::AffineTransform::scale (scale_).translated (dx, dy));

    if (ready_)
        proc_.setUiSize (getWidth(), getHeight());
}

Panel* Editor::panelFor (Setting s) noexcept
{
    switch (s)
    {
        case Setting::play:   return nullptr;   // PLAY toggles on a click, no panel (backlog 3)
        case Setting::wave:   return wave_.get();
        case Setting::glide:  return glide_.get();
        case Setting::dirt:   return dirt_.get();
        case Setting::filter: return filter_.get();
        case Setting::wide:   return wide_.get();
        case Setting::clip:   return clip_.get();
        case Setting::layer:  return layer_.get();
    }
    return nullptr;
}

juce::Rectangle<int> Editor::iconBounds (Setting s)
{
    return topBar_->icon (s).getBounds() + topBar_->getPosition();
}

juce::Rectangle<int> Editor::presetAnchor()
{
    // The panel is centred under the name part (the page's makeIcon(pslot, prp), S:2348), not the whole line.
    return nameLine_->nameRect() + nameLine_->getPosition();
}

juce::Rectangle<int> Editor::helpBounds()
{
    return topBar_->flat (Flat::help).getBounds() + topBar_->buttons().getPosition();
}

void Editor::buildGlyphs()
{
    for (int i = 0; i < 8; ++i)
    {
        const auto s = static_cast<Setting> (i);
        topBar_->icon (s).setGlyph ([this, s] (juce::Graphics& g, juce::Rectangle<float> r, const IconLook& look) {
            drawSettingGlyph (g, s, cellFor (r), glyphIn_, look);
        });
    }
    // Flat and Button list the same five buttons in the same order (snap, undo, redo, play, help).
    for (int i = 0; i < 5; ++i)
        topBar_->flat (static_cast<Flat> (i)).setGlyph ([] (juce::Graphics& g, Flat f, juce::Rectangle<float> r, const IconLook& look) {
            drawButtonGlyph (g, static_cast<Button> (static_cast<int> (f)), cellFor (r), look);
        });
}

void Editor::onParam (std::size_t index)
{
    if (index >= bindings_.size() || bindings_[index] == nullptr)
        return;
    const char* id = paramDefs()[index].id;
    const double v = bindings_[index]->plain();
    const auto is = [id] (const char* s) { return std::strcmp (id, s) == 0; };
    const auto idx = [v] { return static_cast<int> (std::lround (v)); };

    auto& d = glyphIn_.dirt;
    if (is ("playStyle")) glyphIn_.playStyle = idx();
    else if (is ("wave")) glyphIn_.wave = idx();
    else if (is ("glideMode")) glyphIn_.glideMode = idx();
    else if (is ("dirtAmount")) d.amount = std::clamp (v / 100.0, 0.0, 1.0);
    else if (is ("filterAmount"))
    {
        glyphIn_.filter.amount = v;
        if (v != 0.0)
            glyphIn_.filter.lastAmount = v;   // the grey glyph of an off filter shows where it returns to (S:1503, 1513)
    }
    else if (is ("filterSlope")) glyphIn_.filter.slope = idx() == 1 ? 24 : 12;
    else if (is ("filterRes")) glyphIn_.filter.res = v;
    else if (is ("wideAmount")) glyphIn_.wideAmount = v;
    else if (is ("outPush")) glyphIn_.clip.push = v;
    else if (is ("outMode")) glyphIn_.clip.mode = static_cast<master::MasterSettings::Mode> (std::clamp (idx(), 0, 2));
    else if (is ("outKnee")) glyphIn_.clip.knee = v;
    else if (is ("noiseLevel")) glyphIn_.layer.noiseLevel = std::clamp (v / paramDefs()[index].max, 0.0, 1.0);
    else if (is ("hitSource")) glyphIn_.layer.hitSource = idx();

    // The fine controls as sounded: the character's own when fine is off (SpecParams.cpp:134-145).
    if (std::strncmp (id, "dirt", 4) == 0 && ! is ("dirtAmount"))
    {
        d.character = std::clamp (static_cast<int> (std::lround (plainOf ("dirtChar"))), 0, dirt::kCharacterCount - 1);
        if (plainOf ("dirtFine") >= 0.5)
            d.fine = { plainOf ("dirtTone"), plainOf ("dirtBite"), plainOf ("dirtBias"), plainOf ("dirtBreakup"), plainOf ("dirtSub") };
        else
            d.fine = dirt::characterDef (static_cast<dirt::Character> (d.character)).def;
    }

    if (topBar_ != nullptr)
    {
        if (const auto s = glyphSettingOf (id))
            topBar_->icon (*s).refresh();
        if (is ("playStyle"))
            topBar_->icon (Setting::glide).refresh();   // GLIDE dims in trigger style
    }
    if (presetModel_ != nullptr)
        presetModel_->soundChanged();

    if (stageView_ != nullptr && std::strncmp (id, "env", 3) == 0)
        stageView_->setCurves (proc_.currentSpec());   // the env* rows own the attack, the sustain and R (C2): the picture follows
    if (is ("envReleaseMs") && viewWorker_ != nullptr)
        refreshCurrent (false);   // a move of R: the played picture at the new release, no render (C6)
    if (snaps_ != nullptr && ! snapStale_)
    {
        snapStale_ = true;        // 'same as now' once, after the burst of changes (never per value of a drag)
        triggerAsyncUpdate();
    }

    if (fx_ != nullptr)
    {
        if (is ("length") || is ("playStyle") || is ("dirtAmount") || is ("dirtChar"))
            refreshStageParams();
        // A hand drags a dirt value (the icon or the panel): the dust is lighter until the gesture ends (S:1982).
        if (std::strncmp (id, "dirt", 4) == 0 && history_.gestureOpen() && ! dirtGesture_)
        {
            dirtGesture_ = true;
            fx_->setDragLite (true);
        }
    }
}

double Editor::plainOf (const char* id) const
{
    const auto& defs = paramDefs();
    for (std::size_t i = 0; i < defs.size() && i < bindings_.size(); ++i)
        if (bindings_[i] != nullptr && std::strcmp (defs[i].id, id) == 0)
            return bindings_[i]->plain();
    const auto* def = findParam (id);
    return def != nullptr ? def->def : 0.0;
}

void Editor::onProcessorChange()
{
    bool rootChanged = false, relChanged = false;
    auto view = proc_.waveView();
    if (view != seenView_)
    {
        seenView_ = view;
        filter_->setView (view);   // the spectrum of the take (raw, specDb): the release does not change it
        wide_->setView (view);
        baseView_ = view != nullptr && ! view->stemsPending ? view : nullptr;
        rootChanged = true;
    }
    const auto curves = proc_.curvesVersion();
    if (curves != seenCurves_)
    {
        seenCurves_ = curves;
        presetModel_->soundChanged();
        layer_->refresh();   // the sample or a layer value may have come from a preset, a state, an undo
        topBar_->icon (Setting::layer).refresh();
        mix_->setSampleLoaded (proc_.layerSample() != nullptr);
        mix_->refresh();
        // The curves are read here only, when their version moved (never per frame). The stage gets them as they play
        // (the env* rows over the dots, specFromValues4); the StageEditor lays the rows over them itself.
        const auto spec = proc_.curves();
        stageView_->setCurves (proc_.currentSpec());
        stageEditor_->setCurves (spec);
        logo_->setFinalHz (spec.pitch.empty() ? 0.0 : spec.pitch.back().v);
        relChanged = spec.release.c != seenRelC_ || spec.release.pts != seenRelPts_;
        seenRelC_ = spec.release.c;
        seenRelPts_ = spec.release.pts;
        snaps_->refresh();
    }
    if (rootChanged || relChanged)
        refreshCurrent (rootChanged);
    const bool snap = proc_.uiState().snap;   // an undo or a loaded state may have changed it
    topBar_->setSnap (snap);
    stageEditor_->setSnap (snap);

    const auto info = proc_.playInfo();
    if (info.hits != play_.hits)
        applyPlay (info, juce::Time::getMillisecondCounterHiRes());
}

// =====================================================================================================================
// The stage
// =====================================================================================================================

void Editor::buildStage()
{
    waveLayer_ = std::make_unique<WaveLayer> (ctx_);
    stageView_ = std::make_unique<StageView> (ctx_);
    fx_ = std::make_unique<FxLayer> (ctx_);
    stageEditor_ = std::make_unique<StageEditor> (ctx_);

    stageView_->onViewChanged = [this] (const bd::uimath::StageGeom& g, bool easing) { onViewChanged (g, easing); };
    stageEditor_->setStageView (stageView_.get());
    stageEditor_->onLive = [this] (bool on) {
        waveLayer_->setLive (on);
        stageView_->setLive (on);
    };
    fx_->onShake = [this] (float dx, float dy) { waveLayer_->setShake (dx, dy); };

    // Bottom to top. StageView last in the sizing: its resized() hands the geometry to the others.
    for (juce::Component* c : { static_cast<juce::Component*> (waveLayer_.get()), static_cast<juce::Component*> (fx_.get()),
                                static_cast<juce::Component*> (stageEditor_.get()), static_cast<juce::Component*> (stageView_.get()) })
        c->setBounds (frame::stage());
    frame_.addAndMakeVisible (*waveLayer_);
    frame_.addAndMakeVisible (*stageView_);
    frame_.addAndMakeVisible (*fx_);
    frame_.addAndMakeVisible (*stageEditor_);
}

void Editor::onViewChanged (const bd::uimath::StageGeom& g, bool easing)
{
    waveLayer_->setGeom (g, easing);
    fx_->setGeom (g, easing);
    stageEditor_->setGeom (g, easing);
}

double Editor::soundEndMs() const
{
    // The rules (W2-B): the end of the sound is the played picture's end, not the length of the spec.
    const auto v = stageWaveView();
    return v != nullptr && v->playedEndMs > 0.0 ? v->playedEndMs : plainOf ("length");
}

void Editor::refreshStageParams()
{
    const double len = soundEndMs();
    stageView_->setLength (len);
    waveLayer_->setLength (len);
    fx_->setLength (len);
    fx_->setDirt (glyphIn_.dirt.amount, static_cast<bd::dirt::Character> (glyphIn_.dirt.character));
    stageEditor_->setTrigger (glyphIn_.playStyle == 0);   // kPlay: 0 = trigger (Params.cpp)
}

void Editor::applyPlay (const PlayInfo& info, double hiRes)
{
    play_ = info;
    // PlayInfo carries juce::Time::getMillisecondCounterHiRes times. StageView takes them as they are; FxLayer wants them
    // on the Animator clock (the same clock unless a test or the tool runs it by hand).
    stageView_->setPlay (info, hiRes);

    const double toAnim = anim_.nowMs() - hiRes;
    auto onAnim = info;
    onAnim.hitMs += toAnim;
    onAnim.upMs += toAnim;
    fx_->onHit (onAnim);
    const double th = curView_ != nullptr ? curView_->thMs : 0.0;
    const auto head = StageView::headPosition (info, hiRes, th, soundEndMs());
    fx_->setPlayhead (head ? *head : -1.0);

    // MIX has no clock of its own: frames move its head while it is on the sound (the whole picture, no hold point wait
    // of its own: the head waits where the stage's waits).
    headHiRes_ = hiRes;
    headAnim_ = anim_.nowMs();
    mixHead_ = true;
    updateMixHead (headAnim_);

    // The key up of a held note is not told by the processor (it reports new hits only): while a key holds the note
    // the frames read the play state. Nothing runs otherwise.
    playWatch_ = info.sounding && info.held && ! (info.upMs > info.hitMs);
    anim_.want (&playWatchTag_, playWatch_);
}

void Editor::onFrame (double nowMs)
{
    if (mixHead_)
        updateMixHead (nowMs);
    if (! playWatch_)
        return;
    const auto i = proc_.playInfo();
    if (i.hits != play_.hits || i.held != play_.held || i.upMs != play_.upMs || i.sounding != play_.sounding)
        applyPlay (i, juce::Time::getMillisecondCounterHiRes());
}

void Editor::updateMixHead (double animNow)
{
    const double th = curView_ != nullptr ? curView_->thMs : 0.0;
    const auto head = StageView::headPosition (play_, headHiRes_ + (animNow - headAnim_), th, soundEndMs());
    mix_->setPlayhead (head ? *head : -1.0);
    mixHead_ = head.has_value();
    anim_.want (&mixHeadTag_, mixHead_);   // past the end: no more frames (idle = 0 frames)
}

// =====================================================================================================================
// The console: MIX, the snapshots, the current view
// =====================================================================================================================

void Editor::buildConsole()
{
    mix_ = std::make_unique<MixStrip> (ctx_);
    snaps_ = std::make_unique<SnapBlock> (ctx_);
    mix_->setBounds (frame::mix());
    snaps_->setBounds (frame::snapBlock());
    frame_.addAndMakeVisible (*mix_);
    frame_.addAndMakeVisible (*snaps_);

    mix_->onOpen = [this] (int lane) { openLane (lane); };
    mix_->onLoadSample = [this] {
        openLane (MixStrip::sample);
        layer_->chooseFile();   // the sample tab and its .wav chooser
    };
    mix_->setSampleLoaded (proc_.layerSample() != nullptr);
    // A held snapshot: the stage shows its sound; let go (or a take): the current one again.
    snaps_->onShowView = [this] (std::shared_ptr<const bd::WaveView> v) {
        heldView_ = std::move (v);
        showOnStage (stageWaveView());
    };

    viewWorker_ = std::make_unique<ViewWorker> ([this] { triggerAsyncUpdate(); });
}

void Editor::openLane (int lane)
{
    // C9: body / sub -> WAVE (the sub dot is there), tick / sample / noise -> LAYERS on that tab.
    if (lane == MixStrip::body || lane == MixStrip::sub)
    {
        if (panelHost_->slotPanel() != wave_.get())
            panelHost_->open (*wave_, iconBounds (Setting::wave));
        return;
    }
    if (panelHost_->slotPanel() != layer_.get())
        panelHost_->open (*layer_, iconBounds (Setting::layer));
    layer_->selectTab (lane);
}

void Editor::refreshCurrent (bool newRoot)
{
    if (seenView_ == nullptr)
    {
        ++viewSeq_;   // a job still running is not wanted any more
        setCurrent (nullptr);
        return;
    }
    const double relMs = plainOf ("envReleaseMs"), relC = seenRelC_;
    const auto& relPts = seenRelPts_;
    const auto& src = baseView_ != nullptr ? baseView_ : seenView_;
    const bool relOk = sameRelease (*src, relMs, relC, relPts);
    if (baseView_ != nullptr && relOk)
    {
        ++viewSeq_;
        setCurrent (baseView_);
        return;
    }
    // A new root is shown at once (its stems or its release follow from the worker); a move of R keeps the last picture
    // until the new one is played.
    if (newRoot || curView_ == nullptr)
        setCurrent (seenView_);
    ViewWorker::Job job;
    job.seq = ++viewSeq_;
    job.src = seenView_;
    job.stems = seenView_->stemsPending;   // also while baseView_ is set: the worker takes its stems from the cache
    job.release = ! relOk;
    job.relMs = relMs;
    job.relC = relC;
    job.relPts = relPts;
    viewWorker_->post (std::move (job));
}

void Editor::handleAsyncUpdate()
{
    if (viewWorker_ != nullptr)
        if (auto done = viewWorker_->take())
        {
            if (done->src == seenView_ && done->base != nullptr && ! done->base->stemsPending)
                baseView_ = done->base;   // the stems of this root are kept, also from a job that came too late
            if (done->seq == viewSeq_ && done->src == seenView_)
                setCurrent (done->shown);   // else a newer job is on its way (it replaced the waiting one)
        }
    if (snapStale_)
    {
        snapStale_ = false;
        snaps_->refresh();
    }
}

void Editor::setCurrent (std::shared_ptr<const bd::WaveView> v)
{
    if (v == curView_)
        return;
    curView_ = std::move (v);
    clip_->setView (curView_);    // the loupe reads the levels of played
    logo_->setView (curView_);    // the drag .wav = played (C6)
    frame_.setReadout (curView_ != nullptr && curView_->playedEndMs > 0.0
                           ? juce::String (kRootName) + juce::String::fromUTF8 (" \xc2\xb7 ") + juce::String (juce::roundToInt (curView_->playedEndMs)) + " ms"
                           : juce::String());   // the note of the root and the length as played, what the drag .wav holds
    // MIX and the LAYERS tabs draw the stems. A long dirty sound gets them from the worker a moment later; every step of a
    // drag in MIX renders such a take again, and its lanes would flash flat each time. Until the new stems come they keep
    // the last ones: a lane is drawn to its own peak, so a level change does not change its shape.
    if (curView_ == nullptr || ! curView_->stemsPending || stemsView_ == nullptr || stemsView_->stemsPending)
        stemsView_ = curView_;
    layer_->setView (stemsView_);   // the stems and the spectrum of the tabs
    mix_->setView (stemsView_);
    snaps_->setView (curView_);   // the view on the stage, after withRelease (SnapBlock.h)
    if (curView_ != nullptr)
    {
        stageView_->setThMs (curView_->thMs);   // the hold point of the take that sounds
        stageEditor_->setThMs (curView_->thMs);
    }
    if (heldView_ == nullptr)
        showOnStage (curView_);
}

void Editor::showOnStage (const std::shared_ptr<const bd::WaveView>& v)
{
    waveLayer_->setView (v);
    fx_->setView (v);
    refreshStageParams();   // the end of the sound is the end of this picture
}

bool Editor::settleViewsForTest (int timeoutMs)
{
    const bool idle = viewWorker_ == nullptr || viewWorker_->waitIdle (timeoutMs);
    handleUpdateNowIfNeeded();
    return idle;
}

std::uint64_t Editor::viewJobsForTest() const noexcept
{
    return viewWorker_ != nullptr ? viewWorker_->built() : 0;
}

void Editor::afterEdit()
{
    if (fx_ == nullptr || history_.gestureOpen())
        return;
    if (dirtGesture_)
    {
        dirtGesture_ = false;
        fx_->setDragLite (false);
    }
    fx_->setSettle();   // the picture breathes after a change (S:1979-1984)
}

void Editor::setSpace (bool down)
{
    if (spaceDown_ == down)
        return;
    spaceDown_ = down;
    proc_.previewNote (down);
}

// =====================================================================================================================
// File drops
// =====================================================================================================================

juce::String Editor::refusedDropText()
{
    return "only a .wav sample or a .json preset can be dropped here";
}

bool Editor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return ! files.isEmpty();   // everything: a wrong file gets a message instead of a silent no
}

void Editor::fileDragEnter (const juce::StringArray&, int x, int y)
{
    setDropOverlay (true);
    dragOverMix (x, y);
}

void Editor::fileDragMove (const juce::StringArray&, int x, int y)
{
    setDropOverlay (true);
    dragOverMix (x, y);
}

void Editor::fileDragExit (const juce::StringArray&)
{
    setDropOverlay (false);
}

void Editor::filesDropped (const juce::StringArray& paths, int, int)
{
    setDropOverlay (false);
    juce::File wav;
    std::vector<juce::File> json;
    bool refused = false;
    for (const auto& path : paths)
    {
        const juce::File f (path);
        if (SampleLoader::isWav (f))
            wav = f;   // several: the last one wins (like the loader)
        else if (isJson (f))
            json.push_back (f);
        else
            refused = true;
    }
    if (wav != juce::File())
    {
        // The name of the sample and any error are lines of the LAYER panel: it opens to show them.
        if (panelHost_->slotPanel() != layer_.get())
            panelHost_->open (*layer_, iconBounds (Setting::layer));
        layer_->loadFile (wav);
        mix_->setSampleLoaded (proc_.layerSample() != nullptr);
    }
    if (! json.empty())
        presetModel_->importFiles (json);
    if (refused)
        presetModel_->say (refusedDropText());
}

bool Editor::dropOverlayShown() const noexcept
{
    return dropFrame_ != nullptr && dropFrame_->isVisible();
}

void Editor::setDropOverlay (bool on)
{
    if (dropFrame_->isVisible() != on)
        dropFrame_->setVisible (on);
    layer_->setDropOver (on && panelHost_->slotPanel() == layer_.get());
    if (! on)
        mix_->setDropOver (false);
}

void Editor::dragOverMix (int x, int y)
{
    // The sample lane lights while a file hovers over it (the drop itself loads the sample wherever it lands).
    const auto at = frame_.getLocalPoint (this, juce::Point<int> (x, y)) - mix_->getPosition();
    mix_->setDropOver (MixStrip::laneAt (at) == MixStrip::sample);
}

void Editor::togglePanel (Panel& panel, juce::Rectangle<int> anchor)
{
    panelHost_->toggle (panel, anchor);
}

void Editor::onOpenChange (Panel& panel, bool open)
{
    if (&panel == presetPanel_.get())
    {
        nameLine_->setOpen (open);
        presetModel_->setPanelOpen (open);
        return;
    }
    if (&panel == help_.get())
    {
        topBar_->setHelpOpen (open);
        return;
    }
    std::optional<Setting> which;
    for (int i = 0; i < 8; ++i)
        if (panelFor (static_cast<Setting> (i)) == &panel)
            which = static_cast<Setting> (i);
    if (open)
        topBar_->setOpen (which);
    else
        topBar_->setOpen (std::nullopt);

    // C11 / part5h-below.html:223: another panel opens in the slot: 'before <its name>' takes the sound as it is now.
    if (open && panelHost_->slotPanel() == &panel && &panel != lastSlot_)
    {
        lastSlot_ = &panel;
        if (which.has_value() && snaps_ != nullptr)
            snaps_->onPanelOpened (panel.getName());
    }
}

void Editor::toggleSnap()
{
    auto u = proc_.uiState();
    u.snap = ! u.snap;
    // The Ui row of the state is written only with a size (captureSnapshot): a snap set before any resize keeps the
    // current window size with it, so it survives a save.
    if (! proc_.uiSize().isSet())
    {
        u.w = getWidth();
        u.h = getHeight();
    }
    proc_.setUiState (u);
    topBar_->setSnap (u.snap);
}

void Editor::setPlay (bool down)
{
    playDown_ = down;
    proc_.previewNote (down);
}

void Editor::refreshUndo()
{
    topBar_->setUndoState (history_.canUndo(), history_.canRedo());
}

bool Editor::keyStateChanged (bool)
{
    if (spaceDown_ && ! juce::KeyPress::isKeyCurrentlyDown (juce::KeyPress::spaceKey))
        setSpace (false);
    return false;
}

bool Editor::keyPressed (const juce::KeyPress& k)
{
    const auto mods = k.getModifiers();
    if (k.getKeyCode() == juce::KeyPress::spaceKey && ! mods.isAnyModifierKeyDown())
    {
        setSpace (true);   // a key repeat changes nothing; the key up ends the note (keyStateChanged)
        return true;
    }
    const auto code = juce::CharacterFunctions::toUpperCase (static_cast<juce::juce_wchar> (k.getKeyCode()));
    if (mods.isCommandDown() && code == 'Z')
    {
        if (mods.isShiftDown())
            history_.redo();
        else
            history_.undo();
        return true;
    }
    if (mods.isCommandDown() && ! mods.isShiftDown() && code == 'Y')
    {
        history_.redo();
        return true;
    }
    if (k == juce::KeyPress::escapeKey)
    {
        for (int i = 0; i < 8; ++i)
            if (topBar_->icon (static_cast<Setting> (i)).cancelDrag())
                return true;
        if (nameLine_->cancelGesture())
            return true;
        if (panelHost_->popup() != nullptr)   // the slot panel never closes (C9)
        {
            panelHost_->close();
            return true;
        }
        return false;
    }
    return false;
}

// =====================================================================================================================
// Test hooks
// =====================================================================================================================

bool Editor::TestHooks::openPanel (Setting s)
{
    auto* panel = ed_.panelFor (s);
    if (panel == nullptr)
        return false;
    ed_.panelHost_->open (*panel, ed_.iconBounds (s));
    return true;
}

void Editor::TestHooks::openPresets()
{
    ed_.panelHost_->openPopup (*ed_.presetPanel_, ed_.presetAnchor());
}

void Editor::TestHooks::openHelp()
{
    ed_.panelHost_->open (*ed_.help_, ed_.helpBounds());
}

bool Editor::TestHooks::loadFactory (const juce::String& name)
{
    const auto& list = ed_.presetModel_->entries();
    for (std::size_t i = 0; i < list.size(); ++i)
        if (list[i].factory && juce::String (list[i].preset.name) == name)
            return ed_.presetModel_->load (static_cast<int> (i));
    return false;
}

juce::MouseEvent Editor::TestHooks::event (juce::Component& c, juce::Point<float> pos, bool dragged) const
{
    const auto t = juce::Time::getCurrentTime();
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos,
                             juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             &c, &c, t, downAt_, t, 1, dragged);
}

void Editor::TestHooks::dragIcon (Setting s, float dy)
{
    releaseIcon();
    auto& icon = ed_.topBar_->icon (s);
    held_ = s;
    downAt_ = at_ = icon.getLocalBounds().getCentre().toFloat();
    icon.mouseDown (event (icon, at_, false));
    // Steps of at most 10 px, like a hand (the first one passes the 4 px tap limit).
    const int n = std::max (1, static_cast<int> (std::ceil (std::abs (dy) / 10.0f)));
    for (int i = 1; i <= n; ++i)
    {
        at_ = downAt_ + juce::Point<float> (0.0f, dy * static_cast<float> (i) / static_cast<float> (n));
        icon.mouseDrag (event (icon, at_, true));
    }
}

void Editor::TestHooks::playAt (double ms)
{
    auto& anim = ed_.anim_;
    // The manual clock goes on from the real one, so what started on the real clock (a view ease after a preset load)
    // ends in this first frame as it would have on screen.
    const double real = juce::Time::getMillisecondCounterHiRes();
    anim.setManualClock (true);
    if (anim.nowMs() < real)
        anim.tickForTest (real - anim.nowMs());
    // Then what still moves (an ease, the dust of a settle, an earlier note) runs out, so the shot shows only this hit.
    for (int i = 0; anim.running() && i < 600; ++i)
        anim.tickForTest (kFrameMs);
    ed_.fx_->setSeed (kFxSeed);
    // A trigger note that starts now on the HiRes clock of PlayInfo, its key up at once (the head runs at wall speed).
    PlayInfo info;
    info.hits = ed_.play_.hits + 1;
    info.hitMs = juce::Time::getMillisecondCounterHiRes();
    info.upMs = info.hitMs;
    info.sounding = true;
    ed_.applyPlay (info, info.hitMs);   // the hit is exactly now on the Animator clock: same frames every run
    // StageView moves its head from the HiRes anchor by the Animator time, so the frames below move it by `ms` too.
    for (double t = 0.0; t < ms; t += kFrameMs)
        anim.tickForTest (std::min (kFrameMs, ms - t));
}

bool Editor::TestHooks::hoverDot (CurveEdit::Env env, int index)
{
    const auto spec = ed_.proc_.curves();
    const auto& dots = env == CurveEdit::Env::amp ? spec.amp : spec.pitch;
    if (index < 0 || index >= static_cast<int> (dots.size()))
        return false;
    const auto& g = ed_.stageView_->geom();
    const auto& d = dots[static_cast<std::size_t> (index)];
    const juce::Point<float> at (static_cast<float> (g.xOf (d.t)),
                                 static_cast<float> (env == CurveEdit::Env::amp ? g.yOfG (d.v) : g.yOfF (d.v)));
    auto& se = *ed_.stageEditor_;
    const auto t = juce::Time::getCurrentTime();
    se.mouseMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys(), 0.0f, 0.0f,
                                    0.0f, 0.0f, 0.0f, &se, &se, t, at, t, 0, false));
    return true;
}

void Editor::TestHooks::dropOverlay (bool on)
{
    ed_.setDropOverlay (on);
}

void Editor::TestHooks::releaseIcon()
{
    if (! held_.has_value())
        return;
    auto& icon = ed_.topBar_->icon (*held_);
    held_.reset();
    icon.mouseUp (event (icon, at_, true));
}

} // namespace bd::plugin::ui
