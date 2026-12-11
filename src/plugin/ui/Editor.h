// The native editor (PLAN 3.5): one logical 1280x896 Frame (the mockup v10 'toph' coordinates, Theme.h frame::) scaled
// to the window by a transform, aspect 10:7 locked, size kept in the processor. Step 4 (PLAN C9): the stage on top, the
// console under it (the icon grid with the snapshots under it, the settings slot with one panel always, WAVE at the start,
// MIX on the right), the five buttons in the logo line. B4-A wires the top half into the frame: the logo line (Logo,
// preset name), the icon row (TopBar with live glyphs), one panel at a time under its icon (the seven setting panels, help,
// presets), undo / redo through History, the snap switch and the play button. B5-A wires the stage: WaveLayer, StageView,
// FxLayer and StageEditor stacked in the stage rect (PLAN 3.7), the playhead, dust and shake from the processor's play
// state, file drops (.wav = the hit sample, .json = preset import) and the space key. Idle = 0 frames (PLAN 6).
// W9-A (PLAN v3.1 C6, C9, C11): MixStrip in frame::mix() (a tap on a lane opens its panel: body / sub = WAVE, tick / sample /
// noise = LAYERS on that tab), SnapBlock in frame::snapBlock() (a held snapshot shows its own WaveView on the stage, the
// 'before' takes the sound when another panel opens). The current view: the processor's root view with its stems
// (bd::withStems, when pending) and the release of the parameters (bd::withRelease: a move of R plays the take again,
// no render), both on a small worker of the editor; it goes to the stage, MIX, the snapshots, CLIP, LAYERS and the logo.
// The end of the sound on the stage is that view's playedEndMs.
// Message thread only (but the view worker).
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "core/wave_view.h"
#include "plugin/PlayInfo.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/CurveEdit.h"
#include "plugin/ui/Glyphs.h"
#include "plugin/ui/History.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin
{
class Processor;
class PresetStore;
}

namespace bd::plugin::ui
{
class TopBar;
class Logo;
class WindowChrome;
class Panel;
class PanelHost;
class PanelFilter;
class PanelWide;
class PanelClip;
class PanelWave;
class PanelDirt;
class PanelGlide;
class PanelLayer;
class HelpPanel;
class PresetModel;
class PresetNameLine;
class PresetPanel;
class WaveLayer;
class StageView;
class FxLayer;
class StageEditor;
class MixStrip;
class SnapBlock;

// Every UI component lives inside the Frame and works in logical page pixels (0..1280 x 0..896).
class Frame final : public juce::Component
{
public:
    Frame();
    void paint (juce::Graphics&) override;
    // The readout in the logo line, left of the buttons (mockup v10 #dh): the root note and the length as played, "A1 · 1214 ms".
    // Empty = nothing drawn. Repaints only its own rectangle, and only when the text changes.
    void setReadout (const juce::String&);
    const juce::String& readout() const noexcept { return readout_; }
    static juce::Rectangle<int> readoutBounds();

private:
    juce::String readout_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Frame)
};

// Dark look for the shell parts JUCE draws itself (the corner resizer).
class ShellLook final : public juce::LookAndFeel_V4
{
public:
    ShellLook();
    void drawCornerResizer (juce::Graphics&, int w, int h, bool isMouseOver, bool isMouseDragging) override;
};

class Editor final : public juce::AudioProcessorEditor,
                     public juce::FileDragAndDropTarget,
                     private Animator::Subscriber,
                     private juce::AsyncUpdater
{
public:
    static constexpr int kMinW = 960, kMinH = 672, kMaxW = 2560, kMaxH = 1792;   // 10:7 (VISUAL.md:1269)
    static constexpr int kDefaultW = 1120, kDefaultH = 784;

    // The logo line (S:33-36, 206-221): #top .l is a row with a 20 px gap at the bottom of the 38 px line; the logo canvas
    // is 10 / 4 px larger than its 120 x 26 box on every side.
    // standalone = the Standalone app (PLAN v3.1 C13): the WindowChrome has the dots and the gear at the left of the line, so the
    // logo and the preset name start logoX (100) px from the left instead of padX (20).
    static juce::Rectangle<int> logoBounds (bool standalone = false);
    static juce::Rectangle<int> nameLineBounds (bool standalone = false);
    // True when this editor is the Standalone's (processor wrapperType_Standalone): then windowChrome() is not null.
    bool isStandalone() const noexcept { return standalone_; }
    WindowChrome* windowChrome() noexcept { return chrome_.get(); }

    explicit Editor (Processor&);
    ~Editor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    // Cmd+Z, Shift+Cmd+Z, Cmd+Y; Esc cancels a drag or closes the preset list (the slot panel stays); space plays the note while it is held (if the
    // host passes the key). Delete, the arrows and S reach the StageEditor first when it has the focus.
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;

    // ---- file drops (PLAN 3.10, 3.11): .wav = the sample of the hit layer, .json = preset import (one preset also
    // loads); anything else is refused with a message next to the preset name. A frame over the window while dragging.
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override;
    void fileDragMove (const juce::StringArray&, int, int) override;
    void fileDragExit (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
    bool dropOverlayShown() const noexcept;
    static juce::String refusedDropText();

    Frame& frame() noexcept { return frame_; }
    // Logical page px -> window px (the Frame's transform scale).
    float scale() const noexcept { return scale_; }

    // A requested window size after the limits and the 10:7 lock (what a drag of the corner would give).
    juce::Rectangle<int> constrained (int w, int h) const;

    // ---- the parts (tests and the B6-A tool)
    TopBar& topBar() noexcept { return *topBar_; }
    PanelHost& panelHost() noexcept { return *panelHost_; }
    History& history() noexcept { return history_; }
    PresetModel& presets() noexcept { return *presetModel_; }
    PresetNameLine& nameLine() noexcept { return *nameLine_; }
    PresetPanel& presetPanel() noexcept { return *presetPanel_; }
    HelpPanel& helpPanel() noexcept { return *help_; }
    PanelLayer& layerPanel() noexcept { return *layer_; }
    Logo& logo() noexcept { return *logo_; }
    WaveLayer& waveLayer() noexcept { return *waveLayer_; }
    StageView& stageView() noexcept { return *stageView_; }
    FxLayer& fxLayer() noexcept { return *fx_; }
    StageEditor& stageEditor() noexcept { return *stageEditor_; }
    MixStrip& mixStrip() noexcept { return *mix_; }
    SnapBlock& snapBlock() noexcept { return *snaps_; }
    // The current sound as the UI shows it (the root view with its stems and the release of the parameters; null = none
    // yet), and what the stage shows now (a held snapshot's view, else the current one).
    std::shared_ptr<const bd::WaveView> currentView() const noexcept { return curView_; }
    std::shared_ptr<const bd::WaveView> stemsViewForTest() const noexcept { return stemsView_; }
    std::shared_ptr<const bd::WaveView> stageWaveView() const noexcept { return heldView_ != nullptr ? heldView_ : curView_; }
    UiContext& context() noexcept { return ctx_; }
    Animator& animator() noexcept { return anim_; }
    Panel* panelFor (Setting) noexcept;   // PLAY has none: nullptr
    const GlyphInput& glyphInput() const noexcept { return glyphIn_; }

    // Bounds in frame coordinates: the icon of a setting, the help button, the anchor of the preset list.
    juce::Rectangle<int> iconBounds (Setting);
    juce::Rectangle<int> helpBounds();
    juce::Rectangle<int> presetAnchor();

    // The hooks the snapshot tool (B6-A) and the tests drive the editor with (PLAN 3.7). B5-A adds playAt, hoverDot,
    // dropOverlay. dragIcon leaves the drag held, so the readout plate can be shot; releaseIcon ends it (one history step).
    // playAt switches the Animator to its manual clock (the tool and the tests only; it first catches up with the real
    // clock in one frame and lets what still moves run out, at most 10 s), plays a note through the same path
    // as a real hit with the fixed seed kFxSeed and runs 60 Hz frames up to `ms` after the hit: the dust and the shake of
    // that moment are on the stage.
    class TestHooks
    {
    public:
        explicit TestHooks (Editor& e) : ed_ (e) {}
        bool openPanel (Setting);                      // false for PLAY (no panel)
        void openPresets();
        void openHelp();
        bool loadFactory (const juce::String& name);   // through the preset model: one history step; false if unknown
        void dragIcon (Setting, float dy);             // press at the icon centre, drag by dy logical px (up = negative)
        void releaseIcon();                            // ends the drag of dragIcon
        void playAt (double ms);                       // ms since the hit (a trigger note, key up at once)
        bool hoverDot (CurveEdit::Env, int index);     // the pointer over a dot of the curves; false if no such dot
        void dropOverlay (bool on);                    // the frame of a file drag over the window

    private:
        juce::MouseEvent event (juce::Component&, juce::Point<float> pos, bool dragged) const;

        Editor& ed_;
        std::optional<Setting> held_;
        juce::Point<float> downAt_, at_;
    };
    TestHooks& testHooks() noexcept { return hooks_; }

    // Tests: the preset folder of the next editors (a non-existing file = the user folder of PresetStore), and how many
    // times any editor's processor listener ran (proves that a closed editor is no longer called).
    static void setPresetDirectoryForTest (const juce::File& dir);
    static std::uint64_t uiListenerCallsForTest() noexcept;
    // Tests and the tool: waits (at most timeoutMs) until the view worker has nothing left to do and hands its last view
    // over now (as the message loop would). false = timed out.
    bool settleViewsForTest (int timeoutMs = 10000);
    // How many views the worker built (withStems / withRelease), tests.
    std::uint64_t viewJobsForTest() const noexcept;

    static constexpr std::uint32_t kFxSeed = 0x0b5eedu;   // the seed of playAt (same frames every run)

private:
    void buildGlyphs();
    void onParam (std::size_t index);
    void onProcessorChange();
    void onOpenChange (Panel&, bool open);
    void togglePanel (Panel&, juce::Rectangle<int> anchor);
    void toggleSnap();
    void setPlay (bool down);
    void refreshUndo();

    // ---- the stage
    void buildStage();
    void onViewChanged (const bd::uimath::StageGeom&, bool easing);
    void applyPlay (const PlayInfo&, double hiResNow);   // hiResNow: juce::Time::getMillisecondCounterHiRes() now
    void refreshStageParams();
    double plainOf (const char* id) const;
    void afterEdit();
    void setSpace (bool down);
    void setDropOverlay (bool on);
    void dragOverMix (int x, int y);   // editor px
    void onFrame (double nowMs) override;
    double soundEndMs() const;   // the end of the sound on the stage (the stage view's playedEndMs; no view: length)

    // ---- the console: MIX, snapshots; the current view (W9-A)
    class ViewWorker;
    void buildConsole();
    void refreshCurrent (bool newRoot);                       // the release or the root changed: the current view again
    void setCurrent (std::shared_ptr<const bd::WaveView>);    // the current view to everyone who shows it
    void showOnStage (const std::shared_ptr<const bd::WaveView>&);
    void openLane (int lane);                                 // a tap on a MIX lane
    void updateMixHead (double animNowMs);
    void handleAsyncUpdate() override;                        // the worker's view, the snapshots' 'same as now'

    Processor& proc_;
    ShellLook look_;
    Frame frame_;
    float scale_ = 1.0f;
    bool ready_ = false;   // the size of the constructor is not reported to the processor as a user choice

    Animator anim_;
    History history_;
    UiContext ctx_;

    GlyphInput glyphIn_;
    std::vector<std::unique_ptr<ParamBinding>> bindings_;   // every host parameter: glyphs, "edited" of the preset

    std::unique_ptr<PresetStore> presetStore_;
    std::unique_ptr<PresetModel> presetModel_;
    struct NameWatch;                      // tells the logo the preset name for the drag .wav (C12)
    std::unique_ptr<NameWatch> nameWatch_;
    bool standalone_ = false;

    std::unique_ptr<PanelHost> panelHost_;
    std::unique_ptr<TopBar> topBar_;
    std::unique_ptr<Logo> logo_;
    std::unique_ptr<WindowChrome> chrome_;   // Standalone only, behind the logo line
    std::unique_ptr<PresetNameLine> nameLine_;
    std::unique_ptr<PanelFilter> filter_;
    std::unique_ptr<PanelWide> wide_;
    std::unique_ptr<PanelClip> clip_;
    std::unique_ptr<PanelDirt> dirt_;
    std::unique_ptr<PanelWave> wave_;
    std::unique_ptr<PanelGlide> glide_;
    std::unique_ptr<PanelLayer> layer_;
    std::unique_ptr<HelpPanel> help_;
    std::unique_ptr<PresetPanel> presetPanel_;

    // The stage, bottom to top (PLAN 3.7)
    std::unique_ptr<WaveLayer> waveLayer_;
    std::unique_ptr<StageView> stageView_;
    std::unique_ptr<FxLayer> fx_;
    std::unique_ptr<StageEditor> stageEditor_;
    std::unique_ptr<MixStrip> mix_;
    std::unique_ptr<SnapBlock> snaps_;
    std::unique_ptr<juce::Component> dropFrame_;   // the overlay of a file drag, over everything

    PlayInfo play_;                 // the last play state given to the stage
    bool playWatch_ = false;        // frames poll the play state while a key holds the note (key up is not notified)
    const char playWatchTag_ = 0;
    bool spaceDown_ = false;
    bool dirtGesture_ = false;      // a hand is dragging a dirt value: FxLayer::setDragLite

    std::shared_ptr<const bd::WaveView> seenView_;   // the processor's root view
    std::shared_ptr<const bd::WaveView> baseView_;   // seenView_ with its stems (null while they are built)
    std::shared_ptr<const bd::WaveView> curView_;    // baseView_ (or seenView_) at the release of the parameters
    std::shared_ptr<const bd::WaveView> heldView_;   // the view of a held snapshot (null: none held)
    std::shared_ptr<const bd::WaveView> stemsView_;  // the last curView_ with its stems: MIX and the LAYERS tabs keep it
                                                     // while the stems of a newer one are built (no flat flash)
    double seenRelC_ = -0.3;                         // the release shape of the curves (relC)
    std::vector<bd::RelPt> seenRelPts_;              // the extra points of the release of the curves (release.pts)
    std::uint64_t viewSeq_ = 0;                      // the last job given to the worker
    std::unique_ptr<ViewWorker> viewWorker_;
    Panel* lastSlot_ = nullptr;                      // the panel the slot showed last ('before' of the snapshots)
    bool snapStale_ = false;                         // the parameters moved: 'same as now' again (async)
    bool mixHead_ = false;                           // frames move the MIX playhead
    const char mixHeadTag_ = 0;
    double headHiRes_ = 0.0, headAnim_ = 0.0;        // the clocks at the last play state (HiRes, Animator)
    std::uint64_t seenCurves_ = ~std::uint64_t {};
    bool playDown_ = false;
    TestHooks hooks_ { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Editor)
};

} // namespace bd::plugin::ui
