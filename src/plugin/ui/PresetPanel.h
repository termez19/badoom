// The presets in the plugin window (PLAN 3.10, 3.7; page ref-page/synth-fine.html S:2290-2360, "S:NNN" = its line):
//   PresetModel     what the name line and the panel share: the list (factory, then yours), the current preset, the "edited"
//                   mark, the messages. All store work (save, rename, delete, import, export, listing) runs as jobs on ONE
//                   worker thread (the store keeps no locks); results come back on the message thread.
//   PresetNameLine  the name next to the logo: tap = panel, drag = step through the list (26 px per preset, the list goes
//                   round), double-click = Start 808, Esc during a drag = back to where it was, a small white dot = edited.
//   PresetPanel     the list panel (348 px wide): rows, rename / export / delete, the save field, import / export all,
//                   show folder, the word line.
// Loading never touches the processor here: the model calls hooks.onApply(Snapshot) (the editor wires it to
// Processor::applySnapshot + history). Message thread only (the model's worker only runs store code).
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/PresetStore.h"
#include "plugin/ui/Panel.h"

namespace bd::plugin::ui
{

struct PresetHooks
{
    std::function<state::Snapshot()> capture;            // what the plugin holds now (required)
    std::function<void (const state::Snapshot&)> onApply; // sets it (required): no sound, no history step of its own
    std::function<bool()> busy;                           // a drag is in progress: loading is refused (page pBusy S:2222)
    std::function<void()> beginEdit, endEdit;             // history: around ONE load, and around one whole drag over the name
};

class PresetModel
{
public:
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void presetsChanged() {}                   // the list, the current preset, a listing result
        virtual void editedMayHaveChanged() {}             // the sound changed (soundChanged)
        virtual void presetMessage (const juce::String& /*text*/, bool /*withPutBack*/) {}
    };

    enum class Jobs { background, inlineForTests };

    // The store outlives the model. `jobs` = inlineForTests runs every job at once on the calling thread (tests).
    PresetModel (PresetStore& store, PresetHooks hooks, Jobs jobs = Jobs::background);
    ~PresetModel();

    void addListener (Listener* l) { listeners_.add (l); }
    void removeListener (Listener* l) { listeners_.remove (l); }

    // ---- the list
    const std::vector<PresetEntry>& entries() const noexcept { return entries_; }
    const std::vector<std::string>& warnings() const noexcept { return warnings_; }
    int size() const noexcept { return static_cast<int> (entries_.size()); }
    int factoryCount() const noexcept;
    const juce::File& directory() const noexcept { return store_.directory(); }
    // Reads the folder again (a job).
    void refresh();

    // ---- the current preset
    const std::string& currentName() const noexcept { return cur_.name; }
    bool currentIsFactory() const noexcept { return cur_.factory; }
    int index() const;                 // in entries(), -1 when none (a deleted preset)
    bool edited() const;               // the sound differs from the loaded one (cached until soundChanged)
    // The editor calls it whenever the sound changed (any parameter, a curve edit). Cheap: the compare runs on the next edited().
    void soundChanged();

    // ---- loading (no store work: the listing is in memory). False: refused (busy, bad index).
    bool load (int index);             // one history step (beginEdit, onApply, endEdit)
    bool loadStart808();               // double-click
    // A drag over the name: stepBegin, stepTo(any integer; wraps) many times, stepEnd (one history step) or stepCancel (back).
    bool stepBegin();
    bool stepTo (int rawIndex);
    void stepEnd();
    void stepCancel();
    bool stepping() const noexcept { return step_.active; }
    int stepIndex() const noexcept { return step_.index; }

    // ---- the store (jobs; `done` runs on the message thread after the listing is updated)
    void save (const std::string& name, bool replace, std::function<void (const StoreResult&)> done = {});
    void rename (const std::string& from, const std::string& to, std::function<void (const StoreResult&)> done = {});
    void remove (const std::string& name);
    void putBack();
    bool canPutBack() const noexcept { return putBackAvailable_; }
    void forgetRemoved() { putBackAvailable_ = false; }   // the panel opened: the link is gone (page onOpen)
    void importFiles (const std::vector<juce::File>& files);
    void exportOne (int index, const juce::File& target);
    void exportAll (const juce::File& target);

    // ---- messages (3.6 s next to the name, and the word line of the panel)
    void say (const juce::String& text, bool withPutBack = false);
    const juce::String& message() const noexcept { return message_; }
    bool messageHasPutBack() const noexcept { return messageWithPutBack_; }
    unsigned messageSerial() const noexcept { return messageSerial_; }   // grows with every say()
    // The panel is open: the name line shows no message then (page pSay).
    void setPanelOpen (bool open) { panelOpen_ = open; }
    bool panelOpen() const noexcept { return panelOpen_; }
    // The hint or the store warning for the idle word line.
    juce::String idleText() const;
    static juce::String hintText();

    // A name nobody has among the presets: base, base 2, base 3 ... (page pFree; the base is cut so the tag fits 32 characters).
    std::string freeName (const std::string& base) const;
    // Waits for the jobs (tests with Jobs::background; the destructor does it too).
    void waitForJobs();

private:
    struct Outcome
    {
        PresetListing listing;
        StoreResult sr;
        std::vector<ImportResult> imports;
        std::vector<std::string> importFiles;   // file names, same order
    };
    using Work = std::function<void (PresetStore&, Outcome&)>;
    using Done = std::function<void (Outcome&)>;

    struct Cur
    {
        std::string name;
        bool factory = true;
    };

    void run (Work work, Done done);
    void applyListing (PresetListing&& l);
    bool applyEntry (int idx);              // onApply + current + key (no history)
    void setKeyFromSound();
    void notifyChanged();
    int indexOfName (const std::string& name, bool factory) const;

    PresetStore& store_;
    PresetHooks hooks_;
    Jobs jobs_;
    std::vector<PresetEntry> entries_;
    std::vector<std::string> warnings_;
    Cur cur_;
    Preset key_;                 // the sound that counts as "loaded" (compared by sameSound)
    bool hasKey_ = false;        // false: nothing is loaded (a deleted preset): always edited
    mutable bool editedValid_ = false, edited_ = false;
    bool putBackAvailable_ = false;
    bool panelOpen_ = false;
    juce::String message_;
    bool messageWithPutBack_ = false;
    unsigned messageSerial_ = 0;

    struct Step
    {
        bool active = false;
        int index = 0;
        state::Snapshot start;
        Cur cur;
        Preset key;
        bool hasKey = false;
        bool begun = false;   // beginEdit was called
    } step_;

    juce::ListenerList<Listener> listeners_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool> (true);
    std::unique_ptr<juce::ThreadPool> pool_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetModel)
};

// ---------------------------------------------------------------------------------------------------------------------

class PresetNameLine final : public juce::Component, private PresetModel::Listener, private juce::Timer
{
public:
    static constexpr int kHeight = 26;          // S:221
    static constexpr int kMaxNameW = 300;       // the name part, max-width (S:221)
    static constexpr int kPad = 3;              // S:221 padding 0 3px
    static constexpr int kStepPx = 26;          // one preset per 26 px of drag (S:2349)
    static constexpr float kTapPx = 4.0f;       // less than this = a tap (S:1417)
    static constexpr float kFineK = 0.25f;      // Shift (S:2349 fine)
    static constexpr int kMessageMs = 3600;     // S:2296
    static constexpr int kMsgGap = 10, kMsgW = 380;
    static constexpr int kWidth = kMaxNameW + kMsgGap + kMsgW;

    explicit PresetNameLine (PresetModel&);
    ~PresetNameLine() override;

    std::function<void()> onTap;            // toggle the panel
    std::function<void()> onCloseRequest;   // a double-click: the panel (opened by its first tap) closes
    // The panel is open: the underline shows.
    void setOpen (bool);
    bool isOpen() const noexcept { return open_; }

    // The part that takes the mouse and that the panel is centred under, in local coordinates.
    juce::Rectangle<int> nameRect() const;
    // The title for screen readers (the page's aria text) and the hover text.
    juce::String describe() const;

    // The gestures; the mouse overrides call these. Tests call them directly (points in local coordinates).
    void press (juce::Point<float> p);
    void move (juce::Point<float> p, bool shift);
    void release (bool tapAllowed = true);
    bool cancelGesture();                    // Esc: false when no drag is in progress
    void doubleClick();
    bool arrow (int lr, int ud);             // up / right = next, down / left = previous; false: not an arrow
    bool dragging() const noexcept { return held_ && moved_; }

    // The word next to the name (3.6 s).
    bool messageShown() const noexcept { return msgOn_; }
    const juce::String& messageText() const noexcept { return msg_; }
    void expireMessage();                    // what the timer does

    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void presetsChanged() override;
    void editedMayHaveChanged() override;
    void presetMessage (const juce::String&, bool) override;
    void timerCallback() override;
    float nameTextW() const;

    PresetModel& model_;
    bool open_ = false, hover_ = false, held_ = false, moved_ = false, stepOn_ = false;
    juce::Point<float> last_;
    float acc_ = 0.0f, v_ = 0.0f;
    bool msgOn_ = false;
    juce::String msg_;
    mutable juce::String widthFor_;
    mutable float width_ = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetNameLine)
};

// ---------------------------------------------------------------------------------------------------------------------

class PresetPanel final : public Panel, private PresetModel::Listener
{
public:
    static constexpr int kOuterW = 348;                       // S:232
    static constexpr int kContentW = kOuterW - 2 * (Panel::kBorder + Panel::kPadSide);
    static constexpr int kRowH = 24, kHeadRowH = 22;          // S:234, S:236
    static constexpr int kListMaxH = 336;                     // S:233
    static constexpr int kNameMax = 32;

    enum class PickKind { saveFile, openFiles };

    explicit PresetPanel (PresetModel&);
    ~PresetPanel() override;

    // The file dialogs. The default is a juce::FileChooser (launchAsync). Tests set their own: it calls `done` with the files
    // (none = the dialog was cancelled).
    std::function<void (PickKind, const juce::File& suggested, std::function<void (std::vector<juce::File>)> done)> pickFile;
    // "show folder": the default is File::revealToUser.
    std::function<void (const juce::File&)> reveal;

    juce::String readout() const override;

    // The panel opened (also called from visibilityChanged): idle word line, list scrolled to the current row, the name field
    // filled with the current name of yours or a free name.
    void opened();

    // ---- what the buttons do (the mouse calls these; tests too)
    void clickRow (int index);                    // load
    void clickRename (int index);                 // the name becomes a field
    bool renaming() const noexcept;
    void finishRename (bool accept, const juce::String& text);   // Enter / Esc
    void clickDelete (int index);
    void clickExport (int index);                 // file dialog, then export
    void clickExportAll();
    void clickImport();
    void clickShowFolder();
    void clickPutBack();
    void pressSave();
    void setNameText (const juce::String&);       // what the user typed
    juce::String nameText() const;
    juce::String saveLabel() const;               // "save", or "replace" when the name asked for is taken
    bool askingReplace() const noexcept { return ask_.isNotEmpty(); }

    // ---- what is shown (tests)
    juce::String wordLine() const noexcept { return word_; }
    bool wordLineHot() const noexcept { return wordHot_; }
    bool putBackShown() const noexcept { return putBackShown_; }
    juce::Rectangle<int> rowBounds (int index) const;   // in the panel's coordinates, scrolled
    void setHoverForTest (int index);             // draws the row as hovered (PNG)
    int listHeight() const;                       // the viewport height now

    void paint (juce::Graphics&) override;
    void visibilityChanged() override;

protected:
    void paintContent (juce::Graphics&, juce::Rectangle<int>) override;
    void layoutContent (juce::Rectangle<int>) override;

private:
    class Body;
    class Field;
    class Flat;

    void presetsChanged() override;
    void presetMessage (const juce::String&, bool) override;
    void askOff();
    void setWord (const juce::String& text, bool hot);
    void rebuildLists();
    void relayoutAll();
    void pick (PickKind, const juce::File& suggested, std::function<void (std::vector<juce::File>)> done);
    int contentHeight() const;

    PresetModel& model_;
    juce::String word_;
    bool wordHot_ = false, putBackShown_ = false;
    juce::String ask_;                             // lower case name that a second press replaces
    std::unique_ptr<Body> body_;
    std::unique_ptr<juce::Viewport> view_;
    std::unique_ptr<Field> field_;
    std::unique_ptr<Flat> saveBtn_, exportAllBtn_, importBtn_, putBackBtn_;
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::Rectangle<int> wordRect_, ruleRect_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetPanel)
};

} // namespace bd::plugin::ui
