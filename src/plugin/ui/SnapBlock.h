// The snapshots under the icons (PLAN v3.1 C11; mockup part5h-below.html:138-212 drawSnap and its gestures, 418x204):
// four cells of saved sounds and the automatic 'before' (the sound when the open panel was opened) next to 'now'.
//   click an empty cell = save the current sound there; hold a cell = hear it (a second voice, Processor::previewSnapshot)
//   and see it (onShowView; the release and the play style are the snapshot's own values), let go = back; double click =
//   take it (Processor::applySnapshot as one history step); the x of a cell = clear it.
// A snapshot = the processor's Snapshot (captureSnapshot) + the WaveView of its root note, which holds a private copy of the
// root take (WaveView::take): hearing it needs no render. While the root of the saved sound is still rendering the cell shows
// '…' and gets its view from the next setView of the same generation. Kept for the life of the component (not in the state).
// The component does not know the editor: the root view and the opened panel come in by calls, the stage goes out by
// onShowView; the history step goes through UiContext::begin / end. No timer while idle (only the 'saved' flash runs one).
// Message thread only.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/wave_view.h"
#include "plugin/StateCodec.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class SnapBlock final : public juce::Component, private juce::Timer
{
public:
    static constexpr int kW = 418, kH = 204;     // frame::snapW x frame::snapH
    static constexpr int kSlots = 4;
    static constexpr int kX0 = 18, kPW = 382;    // the content column (the same left edge as the panels)
    static constexpr int kFlashMs = 900;         // the 'saved' mark

    // What a point hits (hitAt). Slots are 0..3; the x of slot i is kClear + i.
    enum Target { none = -1, before = kSlots, now = kSlots + 1, kClear = 10 };

    explicit SnapBlock (UiContext&);
    ~SnapBlock() override;

    // ---- The owner ----
    // The root view the stage shows (Processor::waveView, or its bd::withRelease copy after a move of R: the release is not
    // in the take, so the processor's view keeps the release it was rendered with), on every change; null = none yet.
    // Shows it in 'now', gives the waiting cells the view of their generation and checks 'same as now' again.
    void setView (std::shared_ptr<const bd::WaveView>);
    // The parameters changed outside (automation, preset, undo): 'same as now' again.
    void refresh();
    // A panel was opened (name lowercase, e.g. "wave"): 'before' takes the current sound, named "before <name>".
    void onPanelOpened (const juce::String& name);
    // Hold: the view of the snapshot heard; let go (or a take): nullptr = the stage shows the current sound again.
    std::function<void (std::shared_ptr<const bd::WaveView>)> onShowView;

    // ---- The model (the gestures call these; tests too). Index: slot 0..3 or `before` ----
    bool save (int slot);          // false: not a slot, or the slot is used
    bool clear (int slot);         // false: empty
    bool hold (int index);         // starts hearing; false: empty, waiting ('…') or the processor queue refused
    void letGo();                  // stops hearing (nothing held: nothing happens)
    bool take (int index);         // applies the snapshot in one history step; false: empty

    bool has (int index) const noexcept;        // a snapshot is there (ready or waiting)
    bool waiting (int index) const noexcept;    // saved, its root not rendered yet ('…')
    int held() const noexcept { return held_; } // none when nothing is held
    bool sameAsNow() const noexcept { return same_; }
    bool flashing (int slot) const noexcept { return flash_ == slot; }
    juce::String beforeName() const;            // "before wave"; empty without a before
    const state::Snapshot* snapshotOf (int index) const noexcept;
    std::shared_ptr<const bd::WaveView> viewOf (int index) const noexcept;
    // The bytes the snapshots keep alive (each view and take counted once; the layer sample is the processor's and is not
    // counted; the lazy stem source of a pending-stems view is not counted). For the memory budget (C15).
    std::size_t memoryBytes() const;

    // ---- Geometry, in the component's coordinates ----
    static juce::Rectangle<int> cellRect (int index) noexcept;   // slots, before, now
    static juce::Rectangle<int> clearRect (int slot) noexcept;   // the x of a used slot
    int hitAt (juce::Point<int>) const noexcept;                 // a Target or a slot

    // ---- The gestures; the mouse overrides call these (tests call them directly) ----
    void press (juce::Point<int>);
    void release();
    void doubleClick (juce::Point<int>);
    int hover() const noexcept { return hover_; }

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    struct Peaks
    {
        std::vector<float> hi, lo;
    };
    struct Cell
    {
        bool used = false;
        state::Snapshot snap;
        std::shared_ptr<const bd::WaveView> view;   // null while waiting
        std::uint64_t gen = 0;                      // the store generation when saved
        juce::String name;                          // before: the panel name
        Peaks peaks;                                // of view, cellRect width - 4 columns
    };

    Cell* cellAt (int index) noexcept;
    const Cell* cellAt (int index) const noexcept;
    bool ready() const;                             // view_ is the root of the current generation
    void capture (Cell&, int index);
    void attach (Cell&, std::shared_ptr<const bd::WaveView>, int index);
    void updateSame();
    void setHover (int);
    void timerCallback() override;

    static Peaks peaksOf (const bd::WaveView&, int columns);
    static void paintWave (juce::Graphics&, const Peaks&, juce::Rectangle<float> area, juce::Colour, float alpha);
    void paintSlot (juce::Graphics&, int slot) const;
    void paintBefore (juce::Graphics&) const;
    void paintNow (juce::Graphics&) const;

    UiContext& ctx_;
    std::array<Cell, kSlots + 1> cells_ {};         // slots, then before
    std::shared_ptr<const bd::WaveView> view_;      // the current root
    Peaks nowPeaks_;
    int held_ = none, hover_ = none, flash_ = none;
    struct Key
    {
        double relMs = 100.0, relC = -0.3;
        std::vector<bd::RelPt> pts;
        bd::PlayStyle style = bd::PlayStyle::note;
    } heldKey_;                                     // the release of the held cell (its key up needs the same)
    bool same_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SnapBlock)
};

} // namespace bd::plugin::ui
