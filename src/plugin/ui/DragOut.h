// The .wav of the drag-out from the logo (PLAN v3.1 C12): what the stage shows (WaveView::played, one press of the root key
// as heard), 48 kHz, 24 bit, stereo when the view has a right channel (WIDE on). It is written into a folder the user keeps,
// ~/Music/Badoom/Drag (or ~/Documents/Badoom/Drag when the Music one can't be made), as
// badoom-<preset>-<note>-<ms>ms-<yyyymmdd-hhmmss>.wav, only when a drag really starts (the mouse moved past the threshold).
// Nothing is ever removed: a DAW that keeps only a reference to the file (no copy into the project) still finds it later.
// An existing file is never overwritten (-2, -3, ... is added). Message thread only (file IO); the audio thread never sees this.
#pragma once

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

#include "core/wave_view.h"

namespace bd::plugin::ui
{

class DragOut
{
public:
    static constexpr int kBits = 24;
    static constexpr double kSampleRate = 48000.0;

    // The function that starts the drag into another application. The default is
    // juce::DragAndDropContainer::performExternalDragDropOfFiles; tests put their own in (and set it back).
    using StartFn = std::function<bool (const juce::StringArray& files, bool canMove, juce::Component* source)>;
    static StartFn& startFn();
    static bool startExternalDrag (const juce::StringArray& files, juce::Component* source);

    // The folder of the drag files, created when missing: the override when set, else ~/Music/Badoom/Drag, else (that one
    // can't be made) ~/Documents/Badoom/Drag. A default File when none of them can be made.
    static juce::File dragRoot();
    // The folder dragRoot() gives instead of the user's one (tests: a temp folder, so they never write into ~/Music).
    // A default File = no override.
    static void setRootOverride (const juce::File& dir);
    static juce::File rootOverride();
    // The user's folders dragRoot() tries, in order (not created here): ~/Music/Badoom/Drag, ~/Documents/Badoom/Drag.
    static juce::Array<juce::File> userRoots();
    // The first of dirs that exists or can be created (it is created), else a default File.
    static juce::File firstMade (const juce::Array<juce::File>& dirs);

    // badoom-<preset>-<note>-<ms>ms-<yyyymmdd-hhmmss>.wav (t = local time): the preset and the note lowercase, anything but
    // a-z 0-9 becomes '-' ('#' becomes 's'), no doubled or edge '-'; an empty part reads "sound" / "root".
    static juce::String fileName (const juce::String& preset, const juce::String& note, double ms, juce::Time t);

    // folder/name when there is no such file yet, else folder/<stem>-2<ext>, -3, ... (the first free one; never an existing
    // file).
    static juce::File freeFile (const juce::File& folder, const juce::String& name);

    // True when the view has a played root to write.
    static bool hasPlayed (const bd::WaveView* view) noexcept;

    // Writes played (and playedR) into freeFile (folder, name) (the folder is created). Returns the file, or a default File
    // when there is nothing to write or the write failed (a half-written file is removed). Never overwrites a file.
    static juce::File write (const bd::WaveView& view, const juce::File& folder, const juce::String& name);
};

} // namespace bd::plugin::ui
