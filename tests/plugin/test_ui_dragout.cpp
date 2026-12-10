// W7-C (PLAN v3.1 C12): the .wav of the drag-out from the logo. The file is the played root of the view, 48 kHz, 24 bit,
// the last sample 0, a name by the template; the drag starts only after 4 px and only when there is a played.
// R1 (review S1, S2): the file goes into a folder the user keeps (~/Music/Badoom/Drag, else ~/Documents/Badoom/Drag),
// nothing is removed, a file is never overwritten, and it is written only when the drag really starts (a click writes
// nothing). The tests point the folder at a temp one (DragOut::setRootOverride), so they never write into ~/Music.
#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <juce_audio_formats/juce_audio_formats.h>

#include "PluginTestSupport.h"
#include "core/wave_view.h"
#include "plugin/ui/DragOut.h"
#include "plugin/ui/Logo.h"

using namespace bd::test::plugin_support;
using bd::plugin::ui::DragOut;
using bd::plugin::ui::Logo;

namespace
{
    // A view with a played root (only what the file needs): a decaying sine, the last sample 0.
    std::shared_ptr<const bd::WaveView> playedView (int samples, bool stereo, std::uint64_t generation = 1)
    {
        auto v = std::make_shared<bd::WaveView>();
        v->generation = generation;
        v->played.resize (static_cast<std::size_t> (samples));
        for (int i = 0; i < samples; ++i)
            v->played[static_cast<std::size_t> (i)] = 0.7f * static_cast<float> (std::sin (0.05 * i) * (1.0 - static_cast<double> (i) / samples));
        v->played.back() = 0.0f;
        if (stereo)
        {
            v->playedR = v->played;
            for (auto& s : v->playedR)
                s *= 0.5f;
        }
        v->playedEndMs = samples / 48.0;
        return v;
    }

    // A scratch folder in temp, removed at the end of the test.
    struct Scratch
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("zz_W7C_" + juce::String (juce::Random::getSystemRandom().nextInt64()));
        ~Scratch() { dir.deleteRecursively(); }
    };

    // The drag folder of the test: a scratch one instead of ~/Music/Badoom/Drag, the old override back at the end.
    struct ScratchRoot
    {
        Scratch s;
        juce::File old = DragOut::rootOverride();
        ScratchRoot() { DragOut::setRootOverride (s.dir); }
        ~ScratchRoot() { DragOut::setRootOverride (old); }
        int files() const { return s.dir.getNumberOfChildFiles (juce::File::findFilesAndDirectories); }
    };

    // Replaces the drag starter for the test and puts the old one back.
    struct FakeStarter
    {
        DragOut::StartFn old;
        int calls = 0;
        juce::StringArray lastFiles;
        FakeStarter()
        {
            old = DragOut::startFn();
            DragOut::startFn() = [this] (const juce::StringArray& f, bool, juce::Component*) { ++calls; lastFiles = f; return true; };
        }
        ~FakeStarter() { DragOut::startFn() = old; }
    };

    juce::MouseEvent mouseAt (Logo& l, juce::Point<float> pos, juce::Point<float> down, bool dragged)
    {
        const juce::Time t = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &l, &l, t, down, t, 1, dragged);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dragout_file_is_48k_24bit_with_the_played_length_and_ends_at_zero")
{
    Scratch s;
    const auto view = playedView (7200, false);
    const auto name = DragOut::fileName ("808 Longboat", "C1", view->playedEndMs, juce::Time::getCurrentTime());
    const auto file = DragOut::write (*view, s.dir.getChildFile ("t1"), name);
    REQUIRE (file.existsAsFile());
    CHECK (file.getFileName() == name);

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (file));
    REQUIRE (r != nullptr);
    CHECK (r->sampleRate == 48000.0);
    CHECK (r->bitsPerSample == 24);
    CHECK (r->numChannels == 1u);
    CHECK (r->lengthInSamples == 7200);
    juce::AudioBuffer<float> b (1, 7200);
    r->read (&b, 0, 7200, 0, true, true);
    CHECK (b.getSample (0, 7199) == 0.0f);
    CHECK (std::abs (b.getSample (0, 100) - view->played[100]) < 1.0e-6f);   // 24 bit: the step is 1.2e-7
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dragout_wide_view_writes_two_channels")
{
    Scratch s;
    const auto view = playedView (4800, true);
    const auto file = DragOut::write (*view, s.dir, "w.wav");
    REQUIRE (file.existsAsFile());
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (file));
    REQUIRE (r != nullptr);
    CHECK (r->numChannels == 2u);
    CHECK (r->lengthInSamples == 4800);
    juce::AudioBuffer<float> b (2, 4800);
    r->read (&b, 0, 4800, 0, true, true);
    CHECK (b.getSample (0, 4799) == 0.0f);
    CHECK (b.getSample (1, 4799) == 0.0f);
    CHECK (std::abs (b.getSample (1, 200) - view->playedR[200]) < 1.0e-6f);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dragout_name_follows_the_template")
{
    const juce::Time t (2026, 11, 8, 14, 30, 5, 0, true);   // local 2026-12-08 14:30:05
    CHECK (DragOut::fileName ("808 Longboat", "C1", 1700.4, t) == "badoom-808-longboat-c1-1700ms-20261208-143005.wav");
    CHECK (DragOut::fileName ("  Sub / Kick!! ", "F#2", 340.6, t) == "badoom-sub-kick-fs2-341ms-20261208-143005.wav");
    CHECK (DragOut::fileName ("", "", 90, t) == "badoom-sound-root-90ms-20261208-143005.wav");
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dragout_folder_is_music_badoom_drag_then_documents_and_can_be_overridden")
{
    // the user's folders, in order (only the paths: the test does not create them)
    const auto roots = DragOut::userRoots();
    REQUIRE (roots.size() == 2);
    CHECK (roots[0] == juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Badoom").getChildFile ("Drag"));
    CHECK (roots[1] == juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Badoom").getChildFile ("Drag"));

    // the fallback: the first folder that can be made wins (a folder under a plain file can't be)
    Scratch s;
    REQUIRE (s.dir.createDirectory().wasOk());
    const auto plain = s.dir.getChildFile ("plain");
    REQUIRE (plain.create().wasOk());
    const auto second = s.dir.getChildFile ("docs").getChildFile ("Badoom").getChildFile ("Drag");
    CHECK (DragOut::firstMade ({ plain.getChildFile ("Badoom").getChildFile ("Drag"), second }) == second);
    CHECK (second.isDirectory());
    CHECK (DragOut::firstMade ({ plain.getChildFile ("x") }) == juce::File());

    // the override (tests) is what dragRoot gives, created
    {
        ScratchRoot root;
        CHECK (DragOut::dragRoot() == root.s.dir);
        CHECK (root.s.dir.isDirectory());
    }
    CHECK (DragOut::rootOverride() == juce::File());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dragout_a_file_is_never_overwritten")
{
    Scratch s;
    const auto first = DragOut::write (*playedView (4800, false), s.dir, "k.wav");
    REQUIRE (first.existsAsFile());
    const auto firstSize = first.getSize();
    const auto second = DragOut::write (*playedView (9600, false), s.dir, "k.wav");
    REQUIRE (second.existsAsFile());
    CHECK (second.getFileName() == "k-2.wav");
    CHECK (first.getSize() == firstSize);                       // the first one is untouched
    CHECK (DragOut::write (*playedView (4800, false), s.dir, "k.wav").getFileName() == "k-3.wav");
    CHECK (DragOut::freeFile (s.dir, "new.wav") == s.dir.getChildFile ("new.wav"));
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dragout_nothing_is_written_without_played")
{
    Scratch s;
    bd::WaveView empty;
    CHECK_FALSE (DragOut::hasPlayed (&empty));
    CHECK_FALSE (DragOut::hasPlayed (nullptr));
    CHECK (DragOut::write (empty, s.dir, "x.wav") == juce::File());
    CHECK_FALSE (s.dir.getChildFile ("x.wav").exists());
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dragout_old_files_are_kept")
{
    // R1 (S1): the 24 h clean-up is gone; a DAW may refer to the file for years. Opening the editor (a new logo) and
    // dragging again leave an old file where it was.
    FakeStarter fake;
    ScratchRoot root;
    const auto oldFile = root.s.dir.getChildFile ("badoom-old.wav");
    REQUIRE (oldFile.create().wasOk());
    REQUIRE (oldFile.setLastModificationTime (juce::Time::getCurrentTime() - juce::RelativeTime::days (400)));

    Logo l;
    l.setView (playedView (4800, false));
    const juce::Point<float> down (60.0f, 13.0f);
    l.mouseDown (mouseAt (l, down, down, false));
    l.mouseDrag (mouseAt (l, down + juce::Point<float> (10.0f, 0.0f), down, true));
    l.mouseUp (mouseAt (l, down, down, true));
    CHECK (fake.calls == 1);
    CHECK (oldFile.existsAsFile());
    CHECK (root.files() == 2);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dragout_a_click_without_a_drag_writes_nothing")
{
    FakeStarter fake;
    ScratchRoot root;
    Logo l;
    l.setView (playedView (9600, false));
    const juce::Point<float> down (60.0f, 13.0f);
    for (int i = 0; i < 5; ++i)
    {
        l.mouseDown (mouseAt (l, down, down, false));
        CHECK (l.dragFile() == juce::File());
        l.mouseDrag (mouseAt (l, down + juce::Point<float> (3.0f, 0.0f), down, true));   // within 4 px: still a click
        l.mouseUp (mouseAt (l, down, down, false));
    }
    CHECK (fake.calls == 0);
    CHECK (root.files() == 0);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dragout_logo_drag_starts_after_4_px_with_the_file")
{
    FakeStarter fake;
    ScratchRoot root;
    Logo l;
    l.setView (playedView (9600, false));
    l.setDragName ("Longboat", "C1");
    CHECK (l.getTooltip() == Logo::hintText (true));

    const juce::Point<float> down (60.0f, 13.0f);
    l.mouseDown (mouseAt (l, down, down, false));
    CHECK (l.dragFile() == juce::File());                     // the mouse down alone writes nothing
    l.mouseDrag (mouseAt (l, down + juce::Point<float> (3.0f, 0.0f), down, true));
    CHECK (fake.calls == 0);                                   // 3 px: not yet
    CHECK (root.files() == 0);
    l.mouseDrag (mouseAt (l, down + juce::Point<float> (6.0f, 0.0f), down, true));
    CHECK (fake.calls == 1);
    REQUIRE (l.dragFile().existsAsFile());
    CHECK (l.dragFile().getParentDirectory() == root.s.dir);
    CHECK (l.dragFile().getFileName().startsWith ("badoom-longboat-c1-200ms-"));
    CHECK (l.dragFile().getFileName().endsWith (".wav"));
    REQUIRE (fake.lastFiles.size() == 1);
    CHECK (fake.lastFiles[0] == l.dragFile().getFullPathName());
    l.mouseDrag (mouseAt (l, down + juce::Point<float> (30.0f, 0.0f), down, true));
    CHECK (fake.calls == 1);                                   // one drag per press
    CHECK (root.files() == 1);                                 // and one file
    l.mouseUp (mouseAt (l, down, down, true));
    CHECK_FALSE (l.dragStarted());
    CHECK (l.dragFile().existsAsFile());                       // kept after the drag

    // the next drag of the same sound in the same second gets its own file, the first one stays
    const auto first = l.dragFile();
    l.mouseDown (mouseAt (l, down, down, false));
    l.mouseDrag (mouseAt (l, down + juce::Point<float> (6.0f, 0.0f), down, true));
    CHECK (fake.calls == 2);
    CHECK (first.existsAsFile());
    CHECK (l.dragFile() != first);
    CHECK (root.files() == 2);
}

TEST_CASE_METHOD (PluginTestFixture, "ui_dragout_without_played_the_drag_does_not_start_and_the_hint_says_preparing")
{
    FakeStarter fake;
    ScratchRoot root;
    Logo l;
    CHECK (l.getTooltip() == Logo::hintText (false));
    CHECK (Logo::hintText (false) == juce::String (juce::CharPointer_UTF8 ("preparing\xe2\x80\xa6")));
    CHECK (Logo::hintText (true) == "drag me into your DAW (.wav)");

    auto bare = std::make_shared<bd::WaveView>();   // a view, but no played yet
    bare->generation = 3;
    l.setView (bare);
    CHECK (l.getTooltip() == Logo::hintText (false));

    const juce::Point<float> down (60.0f, 13.0f);
    l.mouseDown (mouseAt (l, down, down, false));
    CHECK (l.dragFile() == juce::File());
    l.mouseDrag (mouseAt (l, down + juce::Point<float> (20.0f, 0.0f), down, true));
    CHECK (fake.calls == 0);

    l.setView (playedView (4800, false, 4));   // the played arrived
    CHECK (l.getTooltip() == Logo::hintText (true));
    l.mouseDrag (mouseAt (l, down + juce::Point<float> (20.0f, 0.0f), down, true));
    CHECK (fake.calls == 1);                    // written at the first move past 4 px
    CHECK (l.dragFile().getParentDirectory() == root.s.dir);
}
