// B3-F: the preset UI (PresetModel, PresetNameLine, PresetPanel). Logic without pixels, PNGs of the panel for human review.
// Every test works in its own temp folder (never the user's preset folder) and removes it. Store jobs run inline here.
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "UiTestSupport.h"
#include "core/json.h"
#include "core/preset.h"
#include "plugin/PluginProcessor.h"
#include "plugin/PresetStore.h"
#include "plugin/StateCodec.h"
#include "plugin/ui/PresetPanel.h"

using namespace bd::test::plugin_support;
using namespace bd::test::ui_support;
using namespace bd::plugin;
using namespace bd::plugin::ui;

namespace
{
    struct TempDir
    {
        juce::File root;
        TempDir()
        {
            root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("zz_ui_presets_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
            REQUIRE (root.createDirectory().wasOk());
        }
        ~TempDir() { root.deleteRecursively(); }
        juce::File presets() const { return root.getChildFile ("presets"); }
    };

    // A real processor behind the hooks, a temp store, counters for the history hooks.
    struct Env
    {
        TempDir tmp;
        std::unique_ptr<Processor> proc = makeProcessor();
        PresetStore store { tmp.presets() };
        int begins = 0, ends = 0, applies = 0;
        bool busy = false;
        PresetModel model { store, hooks(), PresetModel::Jobs::inlineForTests };

        PresetHooks hooks()
        {
            PresetHooks h;
            h.capture = [this] { return proc->captureSnapshot(); };
            h.onApply = [this] (const state::Snapshot& s)
            {
                ++applies;
                proc->applySnapshot (s);
            };
            h.busy = [this] { return busy; };
            h.beginEdit = [this] { ++begins; };
            h.endEdit = [this] { ++ends; };
            return h;
        }

        std::string soundBytes() const { return state::encode (proc->captureSnapshot()); }
        // A change of the sound the way a user makes one, announced the way the editor does.
        void tweak (const char* id, double plain)
        {
            setPlain (*proc, id, plain);
            model.soundChanged();
        }
        bool hasUser (const std::string& name) const
        {
            for (const auto& e : model.entries())
                if (! e.factory && e.preset.name == name)
                    return true;
            return false;
        }
        int indexOf (const std::string& name) const
        {
            for (int i = 0; i < model.size(); ++i)
                if (model.entries()[static_cast<std::size_t> (i)].preset.name == name)
                    return i;
            return -1;
        }
    };

    void writeText (const juce::File& f, const std::string& text)
    {
        REQUIRE (f.getParentDirectory().createDirectory().wasOk());
        std::ofstream o (f.getFullPathName().toStdString(), std::ios::binary);
        o << text;
    }

    // Drag the way the mouse does: press, then moves to absolute points (the gesture takes the difference to the last point).
    void drag (PresetNameLine& nl, std::vector<juce::Point<float>> points, bool shift = false)
    {
        nl.press (points.front());
        for (std::size_t i = 1; i < points.size(); ++i)
            nl.move (points[i], shift);
    }

    bool contains (const juce::String& s, const char* part)
    {
        return s.contains (part);
    }
} // namespace

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_list_is_factory_then_yours_and_starts_on_start_808")
{
    Env e;
    REQUIRE (e.model.size() == 7);
    CHECK (e.model.factoryCount() == 7);
    CHECK (e.model.entries()[0].preset.name == "Start 808");
    CHECK (e.model.entries()[6].preset.name == "One Shot");
    CHECK (e.model.currentName() == "Start 808");
    CHECK (e.model.currentIsFactory());
    CHECK (e.model.index() == 0);
    CHECK_FALSE (e.model.edited());
    CHECK_FALSE (e.tmp.presets().exists());   // nothing is written until the first save
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_drag_steps_every_26_px_and_wraps")
{
    Env e;
    PresetNameLine nl (e.model);
    // up 26 px = the next preset (S:2349): the page's dy is (dy - dx), up or right = more
    nl.press ({ 100, 100 });
    nl.move ({ 100, 74 }, false);
    CHECK (e.model.currentName() == "Knock");
    nl.move ({ 100, 48 }, false);
    CHECK (e.model.currentName() == "Longboat");
    nl.move ({ 126, 48 }, false);   // right = more as well
    CHECK (e.model.currentName() == "Blown Cone");
    nl.move ({ 126, 126 }, false);  // 78 px down = three back
    CHECK (e.model.currentName() == "Start 808");
    nl.move ({ 126, 152 }, false);  // one more back: the list goes round
    CHECK (e.model.currentName() == "One Shot");
    nl.move ({ 126, 126 }, false);
    CHECK (e.model.currentName() == "Start 808");   // and forward round again
    // one whole drag = one history step
    CHECK (e.begins == 1);
    CHECK (e.ends == 0);
    nl.release();
    CHECK (e.ends == 1);
    CHECK_FALSE (nl.dragging());
    CHECK (e.applies > 0);
    CHECK (e.model.currentName() == "Start 808");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_less_than_26_px_does_not_step_and_shift_is_fine")
{
    Env e;
    PresetNameLine nl (e.model);
    drag (nl, { { 0, 0 }, { 0, -12 } });   // 12 px: dead zone passed, 0.46 of a preset: rounds to 0
    CHECK (e.model.currentName() == "Start 808");
    nl.move ({ 0, -14 }, false);           // 14 px up: v = 0.54 = round to 1
    CHECK (e.model.currentName() == "Knock");
    nl.release();

    // Shift = 0.25: 26 px moves a quarter of a preset
    Env f;
    PresetNameLine n2 (f.model);
    drag (n2, { { 0, 0 }, { 0, -26 } }, true);
    CHECK (f.model.currentName() == "Start 808");
    n2.move ({ 0, -26 - 78 }, true);   // 104 px in total = 1.0
    CHECK (f.model.currentName() == "Knock");
    n2.release();
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_tap_opens_and_a_press_that_moved_under_4_px_is_a_tap")
{
    Env e;
    PresetNameLine nl (e.model);
    int taps = 0;
    nl.onTap = [&] { ++taps; };
    nl.press ({ 10, 10 });
    nl.move ({ 12, 12 }, false);   // (dy - dx) = 0 here
    nl.move ({ 13, 10 }, false);
    nl.release();
    CHECK (taps == 1);
    CHECK (e.model.currentName() == "Start 808");
    CHECK (e.begins == 0);

    nl.press ({ 10, 10 });
    nl.move ({ 10, 4 }, false);    // 6 px: a drag now
    nl.release();
    CHECK (taps == 1);
    CHECK (e.begins == 1);
    // the second click of a double-click is not a tap
    nl.press ({ 0, 0 });
    nl.release (false);
    CHECK (taps == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_double_click_loads_start_808_and_asks_the_panel_to_close")
{
    Env e;
    REQUIRE (e.model.load (4));   // Concrete
    REQUIRE (e.model.currentName() == "Concrete");
    PresetNameLine nl (e.model);
    int closes = 0;
    nl.onCloseRequest = [&] { ++closes; };
    nl.doubleClick();
    CHECK (closes == 1);
    CHECK (e.model.currentName() == "Start 808");
    CHECK_FALSE (e.model.edited());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_esc_during_a_drag_puts_the_sound_and_the_name_back")
{
    Env e;
    REQUIRE (e.model.load (1));   // Knock
    const auto before = e.soundBytes();
    e.begins = e.ends = 0;
    PresetNameLine nl (e.model);
    drag (nl, { { 0, 0 }, { 0, -26 * 3 } });
    REQUIRE (e.model.currentName() == "Concrete");
    REQUIRE (e.soundBytes() != before);
    CHECK (nl.cancelGesture());
    CHECK (e.model.currentName() == "Knock");
    CHECK (e.soundBytes() == before);
    CHECK_FALSE (e.model.edited());
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);   // begin and end both: the history sees no change
    CHECK_FALSE (nl.dragging());
    // Esc without a drag is not ours
    CHECK_FALSE (nl.cancelGesture());
    CHECK_FALSE (nl.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    // release after cancel changes nothing
    nl.release();
    CHECK (e.model.currentName() == "Knock");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_arrows_step_and_load_one_history_step_each")
{
    Env e;
    PresetNameLine nl (e.model);
    CHECK (nl.keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
    CHECK (e.model.currentName() == "Knock");
    CHECK (nl.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    CHECK (e.model.currentName() == "Longboat");
    CHECK (nl.keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
    CHECK (nl.keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
    CHECK (e.model.currentName() == "Start 808");
    CHECK (nl.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    CHECK (e.model.currentName() == "One Shot");   // wraps
    CHECK (e.begins == 5);
    CHECK (e.ends == 5);
    CHECK_FALSE (nl.keyPressed (juce::KeyPress ('x')));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_edited_dot_appears_on_a_change_and_goes_with_a_load")
{
    Env e;
    PresetNameLine nl (e.model);
    CHECK_FALSE (e.model.edited());
    const int plainW = nl.nameRect().getWidth();
    const double wave = getPlain (*e.proc, "wave");

    e.tweak ("wave", wave == 2 ? 1 : 2);
    CHECK (e.model.edited());
    CHECK (nl.nameRect().getWidth() == plainW + 12);   // the 5 px dot and its 7 px gap
    CHECK (contains (nl.describe(), ", edited"));

    e.tweak ("wave", wave);   // the sound is the loaded one again
    CHECK_FALSE (e.model.edited());
    CHECK (nl.nameRect().getWidth() == plainW);

    e.tweak ("wave", wave == 2 ? 1 : 2);
    REQUIRE (e.model.edited());
    REQUIRE (e.model.load (2));
    CHECK_FALSE (e.model.edited());

    // a curve edit counts as well
    auto c = e.proc->curves();
    REQUIRE (c.pitch.size() >= 2);
    c.pitch[1].v *= 0.5;
    e.proc->setCurves (c.pitch, c.amp, c.ampHold, c.release.c);
    e.model.soundChanged();
    CHECK (e.model.edited());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_loading_is_refused_while_a_drag_is_in_progress")
{
    Env e;
    e.busy = true;
    CHECK_FALSE (e.model.load (1));
    CHECK (e.model.currentName() == "Start 808");
    CHECK (e.applies == 0);
    PresetNameLine nl (e.model);
    drag (nl, { { 0, 0 }, { 0, -60 } });
    CHECK (e.model.currentName() == "Start 808");
    CHECK_FALSE (e.model.stepping());
    nl.release();
    CHECK (e.ends == 0);   // no step was begun, so none is ended
    nl.keyPressed (juce::KeyPress (juce::KeyPress::upKey));
    CHECK (e.model.currentName() == "Start 808");
    e.busy = false;
    CHECK (e.model.load (1));
    CHECK (e.model.currentName() == "Knock");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_message_shows_next_to_the_name_for_3_6_s_unless_the_panel_is_open")
{
    Env e;
    PresetNameLine nl (e.model);
    CHECK_FALSE (nl.messageShown());
    e.model.say ("loaded \"Knock\"");
    CHECK (nl.messageShown());
    CHECK (nl.messageText() == "loaded \"Knock\"");
    CHECK (PresetNameLine::kMessageMs == 3600);
    nl.expireMessage();
    CHECK_FALSE (nl.messageShown());

    e.model.setPanelOpen (true);
    e.model.say ("saved \"X\"");
    CHECK_FALSE (nl.messageShown());   // the panel's word line has it (page pSay)
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_save_refuses_factory_names_and_replaces_on_the_second_press")
{
    Env e;
    PresetPanel panel (e.model);
    panel.opened();

    panel.setNameText ("");
    panel.pressSave();
    CHECK (panel.wordLine() == "type a name first");

    panel.setNameText ("knock");   // a factory name, any letter case
    panel.pressSave();
    CHECK (contains (panel.wordLine(), "is a factory preset"));
    CHECK_FALSE (e.hasUser ("knock"));
    CHECK_FALSE (e.tmp.presets().exists());
    CHECK_FALSE (panel.askingReplace());

    panel.setNameText ("My Boom");
    panel.pressSave();
    CHECK (panel.wordLine() == "saved \"My Boom\"");
    CHECK (e.hasUser ("My Boom"));
    CHECK (e.model.currentName() == "My Boom");
    CHECK_FALSE (e.model.currentIsFactory());
    CHECK_FALSE (e.model.edited());
    const auto first = e.model.entries()[static_cast<std::size_t> (e.indexOf ("My Boom"))].preset;

    // another sound, same name: first press asks, second replaces
    e.tweak ("wave", getPlain (*e.proc, "wave") == 2 ? 1 : 2);
    REQUIRE (e.model.edited());
    panel.setNameText ("my boom");
    CHECK (panel.saveLabel() == "save");
    panel.pressSave();
    CHECK (panel.askingReplace());
    CHECK (panel.saveLabel() == "replace");
    CHECK (contains (panel.wordLine(), "press again to replace it"));
    CHECK (bd::sameSound (e.model.entries()[static_cast<std::size_t> (e.indexOf ("My Boom"))].preset, first));   // nothing written yet

    panel.pressSave();
    CHECK (contains (panel.wordLine(), "replaced"));
    CHECK (panel.saveLabel() == "save");
    CHECK_FALSE (panel.askingReplace());
    CHECK_FALSE (bd::sameSound (e.model.entries()[static_cast<std::size_t> (e.indexOf ("My Boom"))].preset, first));
    CHECK_FALSE (e.model.edited());

    // typing something else cancels the question
    e.tweak ("wave", getPlain (*e.proc, "wave") == 2 ? 1 : 2);
    panel.pressSave();
    CHECK (panel.askingReplace());
    panel.setNameText ("My Boom 2");
    CHECK_FALSE (panel.askingReplace());
    CHECK (panel.saveLabel() == "save");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_rename_keeps_the_field_when_refused")
{
    Env e;
    PresetPanel panel (e.model);
    panel.opened();
    panel.setNameText ("Alpha");
    panel.pressSave();
    panel.setNameText ("Gamma");
    panel.pressSave();
    REQUIRE (e.hasUser ("Alpha"));
    REQUIRE (e.hasUser ("Gamma"));
    REQUIRE (e.model.currentName() == "Gamma");

    panel.clickRename (e.indexOf ("Alpha"));
    CHECK (panel.renaming());
    panel.finishRename (true, "Gamma");   // taken by another one of yours
    CHECK (contains (panel.wordLine(), "is taken"));
    CHECK (panel.renaming());
    panel.finishRename (true, "start 808");   // a factory name
    CHECK (contains (panel.wordLine(), "is taken"));
    CHECK (panel.renaming());
    panel.finishRename (false, {});
    CHECK_FALSE (panel.renaming());
    CHECK (e.hasUser ("Alpha"));

    panel.clickRename (e.indexOf ("Alpha"));
    panel.finishRename (true, "Beta");
    CHECK_FALSE (panel.renaming());
    CHECK (panel.wordLine() == "\"Alpha\" is now \"Beta\"");
    CHECK (e.hasUser ("Beta"));
    CHECK_FALSE (e.hasUser ("Alpha"));

    // the current one: its name follows
    panel.clickRename (e.indexOf ("Gamma"));
    panel.finishRename (true, "Delta");
    CHECK (e.model.currentName() == "Delta");
    CHECK_FALSE (e.model.edited());

    // factory rows cannot be renamed
    panel.clickRename (1);
    CHECK_FALSE (panel.renaming());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_delete_then_put_back")
{
    Env e;
    PresetPanel panel (e.model);
    panel.opened();
    panel.setNameText ("Gone");
    panel.pressSave();
    REQUIRE (e.hasUser ("Gone"));
    const int rowsBefore = e.model.size();

    panel.clickDelete (0);   // a factory preset: nothing happens
    CHECK (e.model.size() == rowsBefore);

    panel.clickDelete (e.indexOf ("Gone"));
    CHECK_FALSE (e.hasUser ("Gone"));
    CHECK (e.model.size() == rowsBefore - 1);
    CHECK (panel.wordLine() == "deleted \"Gone\"");
    CHECK (panel.putBackShown());
    CHECK (e.model.edited());              // the sound stays but is stored nowhere (page S:2243)
    CHECK (e.model.index() == -1);

    panel.clickPutBack();
    CHECK (e.hasUser ("Gone"));
    CHECK (panel.wordLine() == "\"Gone\" is back");
    CHECK_FALSE (panel.putBackShown());
    CHECK (e.model.index() == e.indexOf ("Gone"));
    CHECK_FALSE (e.model.edited());   // it is the same sound again

    // opening the panel again drops the link (page onOpen)
    panel.clickDelete (e.indexOf ("Gone"));
    REQUIRE (e.model.canPutBack());
    panel.opened();
    CHECK_FALSE (e.model.canPutBack());
    CHECK_FALSE (panel.putBackShown());
    panel.clickPutBack();
    CHECK (panel.wordLine() == "nothing to put back");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_import_of_a_page_preset_file_adds_and_loads_it")
{
    Env e;
    PresetPanel panel (e.model);
    panel.opened();

    // a preset in the page's own format (the Knock preset under another name)
    bd::Preset p = e.model.entries()[1].preset;
    p.name = "Imported Boom";
    const auto file = e.tmp.root.getChildFile ("page-boom.json");
    writeText (file, bd::presetToJson (p));

    juce::File suggested;
    panel.pickFile = [&] (PresetPanel::PickKind kind, const juce::File& s, std::function<void (std::vector<juce::File>)> done)
    {
        CHECK (kind == PresetPanel::PickKind::openFiles);
        suggested = s;
        done ({ file });
    };
    panel.clickImport();
    CHECK (e.hasUser ("Imported Boom"));
    CHECK (e.model.currentName() == "Imported Boom");   // one preset in the file: it is also loaded
    CHECK_FALSE (e.model.edited());
    CHECK (contains (panel.wordLine(), "imported \"Imported Boom\""));
    CHECK (e.begins == 1);

    // a bank only fills the list
    bd::Preset a = e.model.entries()[2].preset, b = e.model.entries()[3].preset;
    a.name = "Bank One";
    b.name = "Bank Two";
    const auto bank = e.tmp.root.getChildFile ("bank.json");
    writeText (bank, bd::bankToJson ({ a, b }));
    panel.pickFile = [&] (PresetPanel::PickKind, const juce::File&, std::function<void (std::vector<juce::File>)> done) { done ({ bank }); };
    panel.clickImport();
    CHECK (e.hasUser ("Bank One"));
    CHECK (e.hasUser ("Bank Two"));
    CHECK (e.model.currentName() == "Imported Boom");
    CHECK (panel.wordLine() == "bank.json: imported 2");

    // a bad file changes nothing
    const auto bad = e.tmp.root.getChildFile ("bad.json");
    writeText (bad, "{ not json");
    const int n = e.model.size();
    panel.pickFile = [&] (PresetPanel::PickKind, const juce::File&, std::function<void (std::vector<juce::File>)> done) { done ({ bad }); };
    panel.clickImport();
    CHECK (e.model.size() == n);
    CHECK (contains (panel.wordLine(), "nothing changed"));

    // a cancelled dialog does nothing
    panel.pickFile = [&] (PresetPanel::PickKind, const juce::File&, std::function<void (std::vector<juce::File>)> done) { done ({}); };
    panel.clickImport();
    CHECK (e.model.size() == n);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_unreadable_files_are_a_warning_on_the_word_line")
{
    Env e;
    writeText (e.tmp.presets().getChildFile ("badoom-broken.json"), "[1, 2");
    e.model.refresh();
    REQUIRE (e.model.warnings().size() == 1);
    PresetPanel panel (e.model);
    panel.opened();
    CHECK (contains (panel.wordLine(), "badoom-broken.json"));
    CHECK_FALSE (panel.wordLineHot());
    CHECK (e.model.size() == 7);
    // no warning = the hint
    TempDir other;
    PresetStore clean (other.presets());
    PresetModel m2 (clean, e.hooks(), PresetModel::Jobs::inlineForTests);
    CHECK (m2.idleText() == PresetModel::hintText());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_export_file_names_and_show_folder")
{
    Env e;
    PresetPanel panel (e.model);
    panel.opened();

    juce::File suggested;
    juce::File target;
    panel.pickFile = [&] (PresetPanel::PickKind kind, const juce::File& s, std::function<void (std::vector<juce::File>)> done)
    {
        CHECK (kind == PresetPanel::PickKind::saveFile);
        suggested = s;
        done ({ target });
    };

    // one preset (a factory one too): badoom-<slug>.json
    target = e.tmp.root.getChildFile ("out-knock.json");
    panel.clickExport (1);
    CHECK (suggested.getFileName() == "badoom-knock.json");
    CHECK (target.existsAsFile());
    CHECK (contains (panel.wordLine(), "exported \"Knock\""));
    const auto parsed = bd::parsePresets (target.loadFileAsString().toStdString(), true, "out-knock.json");
    REQUIRE (parsed.err.empty());
    REQUIRE (parsed.presets.size() == 1);
    CHECK (parsed.presets[0].name == "Knock");

    panel.clickExport (3);
    CHECK (suggested.getFileName() == "badoom-blown-cone.json");

    // export all with nothing of yours
    target = e.tmp.root.getChildFile ("bank-out.json");
    panel.clickExportAll();
    CHECK (suggested.getFileName() == "badoom-presets.json");
    CHECK (contains (panel.wordLine(), "nothing of yours to export"));
    CHECK_FALSE (target.existsAsFile());

    panel.setNameText ("Mine");
    panel.pressSave();
    panel.clickExportAll();
    CHECK (target.existsAsFile());
    const auto bank = bd::parsePresets (target.loadFileAsString().toStdString(), true, "bank-out.json");
    REQUIRE (bank.err.empty());
    CHECK (bank.bank);
    REQUIRE (bank.presets.size() == 1);
    CHECK (bank.presets[0].name == "Mine");
    CHECK (contains (panel.wordLine(), "exported your 1 preset"));

    // the file name of an odd name
    CHECK (PresetStore::exportFileName ("Wide Rust!!") == "badoom-wide-rust.json");

    // show folder: reveals the store folder
    juce::File shown;
    panel.reveal = [&] (const juce::File& f) { shown = f; };
    panel.clickShowFolder();
    CHECK (shown == e.tmp.presets());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_clicking_a_row_loads_it_with_one_history_step_and_says_so")
{
    Env e;
    PresetPanel panel (e.model);
    panel.opened();
    panel.clickRow (5);
    CHECK (e.model.currentName() == "Wide Rust");
    CHECK (panel.wordLine() == "loaded \"Wide Rust\"");
    CHECK (panel.wordLineHot());
    CHECK (e.begins == 1);
    CHECK (e.ends == 1);
    CHECK (panel.readout().contains ("Wide Rust"));
    CHECK (stripEmph (panel.readout()).endsWith ("factory"));
    e.tweak ("wave", getPlain (*e.proc, "wave") == 2 ? 1 : 2);
    CHECK (stripEmph (panel.readout()).endsWith ("edited"));
    // busy: nothing loads and nothing is said
    e.busy = true;
    panel.clickRow (1);
    CHECK (e.model.currentName() == "Wide Rust");
    CHECK (panel.wordLine() == "loaded \"Wide Rust\"");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_opening_fills_the_name_field_with_a_free_name_or_the_current_one")
{
    Env e;
    PresetPanel panel (e.model);
    panel.opened();
    CHECK (panel.nameText() == "Start 808 2");   // the current one is factory: a free name based on it
    panel.setNameText ("Mine");
    panel.pressSave();
    panel.opened();
    CHECK (panel.nameText() == "Mine");           // a preset of yours: its own name (replace by one press more)
    CHECK (e.model.freeName ("Mine") == "Mine 2");
    CHECK (e.model.freeName ("") == "preset");
    CHECK (e.model.freeName ("Knock") == "Knock 2");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_a_long_list_scrolls_inside_336_px")
{
    Env e;
    PresetPanel panel (e.model);
    panel.opened();
    const int shortH = panel.getHeight();
    for (int i = 0; i < 12; ++i)
    {
        panel.setNameText ("Preset " + juce::String (i));
        panel.pressSave();
    }
    CHECK (e.model.size() == 19);
    CHECK (panel.listHeight() == PresetPanel::kListMaxH);
    CHECK (panel.getHeight() > shortH);
    CHECK (panel.getWidth() == 348);
    // a row far down is below the viewport until opened scrolls to it
    const int last = e.model.size() - 1;
    CHECK (panel.rowBounds (last).getBottom() > panel.getHeight() - 100);
    REQUIRE (e.model.load (last));
    panel.opened();
    CHECK (panel.rowBounds (last).getBottom() <= panel.getHeight());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_background_jobs_run_the_store_on_the_worker")
{
    // The runner has no message loop, so the way back (callAsync) is not pumped here; the store work itself must have run, in order.
    TempDir dir;
    PresetStore store (dir.presets());
    auto proc = makeProcessor();
    PresetHooks h;
    h.capture = [&] { return proc->captureSnapshot(); };
    h.onApply = [&] (const state::Snapshot& s) { proc->applySnapshot (s); };
    {
        PresetModel model (store, h, PresetModel::Jobs::background);
        model.save ("Later", false);
        model.save ("Later", false);   // a taken name: refused, after the first one
        model.waitForJobs();
        CHECK (model.currentName() == "Start 808");   // the message thread has not seen the results yet
    }
    const auto listing = store.list();
    int n = 0;
    for (const auto& en : listing.entries)
        n += (! en.factory && en.preset.name == "Later") ? 1 : 0;
    CHECK (n == 1);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_presets_png_of_the_panel_with_factory_and_two_of_yours")
{
    Env e;
    PresetPanel panel (e.model);
    e.model.load (1);   // Knock
    panel.opened();
    panel.setNameText ("Knock 2");
    panel.pressSave();
    e.model.load (2);
    panel.setNameText ("Longboat 2");
    panel.pressSave();
    e.model.load (e.indexOf ("Knock 2"));
    e.tweak ("wave", getPlain (*e.proc, "wave") == 2 ? 1 : 2);   // the dot
    panel.opened();
    panel.setHoverForTest (e.indexOf ("Longboat 2"));
    REQUIRE (e.model.size() == 9);

    for (float scale : { 1.0f, 2.0f })
    {
        const auto name = std::string ("ui_presets_panel@") + (scale == 1.0f ? "1" : "2");
        const auto f = renderToPng (panel, panel.getWidth(), panel.getHeight(), scale, name);
        INFO (f.getFullPathName().toStdString());
        CHECK (f.existsAsFile());
        CHECK (f.getSize() > 4000);
    }

    // the name line with a message, and with the panel open
    PresetNameLine nl (e.model);
    nl.setOpen (true);
    e.model.setPanelOpen (false);
    e.model.say ("loaded \"Knock 2\"");
    for (float scale : { 1.0f, 2.0f })
    {
        const auto f = renderToPng (nl, PresetNameLine::kWidth, PresetNameLine::kHeight, scale, std::string ("ui_presets_nameline@") + (scale == 1.0f ? "1" : "2"));
        CHECK (f.existsAsFile());
    }

    // an empty yours list
    Env empty;
    PresetPanel p2 (empty.model);
    p2.opened();
    const auto f = renderToPng (p2, p2.getWidth(), p2.getHeight(), 1.0f, "ui_presets_panel_empty@1");
    CHECK (f.existsAsFile());
}
