// The helpers that the UI tests and the review tool (tools/ui/main.cpp, badoom_ui_tool) both need. No Catch and no
// BADOOM_* macros here: the tool sees only src/ and has neither. The tool includes this file by a relative path; the
// tests get it through UiTestSupport.h and PluginTestSupport.h (those add the REQUIRE versions).
#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/PluginProcessor.h"
#include "plugin/ui/Animator.h"
#include "plugin/ui/Editor.h"
#include "plugin/ui/MotionPrefs.h"
#include "plugin/ui/UiContext.h"
#include "../support/timing.h"

namespace bd::test::ui_harness
{

// Milliseconds since t0 on the steady clock: the one in tests/support/timing.h.
using ::bd::test::msSince;

// Deletes an editor the way a host wrapper does: the processor is told first (editorBeingDeleted), so
// getActiveEditor() is null afterwards and the next createEditorAndMakeActive() makes a new one.
struct CloseEditor
{
    void operator() (juce::AudioProcessorEditor* e) const
    {
        if (e == nullptr)
            return;
        if (auto* p = e->getAudioProcessor())
            p->editorBeingDeleted (e);
        delete e;
    }
};

inline std::unique_ptr<bd::plugin::Processor> makeProcessor (double sr = 48000.0, int block = 512, int outChannels = 2)
{
    auto p = std::make_unique<bd::plugin::Processor>();
    p->setPlayConfigDetails (0, outChannels, sr, block);
    p->prepareToPlay (sr, block);
    return p;
}

// A mouse event on `c` as the main mouse source makes it: `down` is the press position, `dragged` the drag flag.
// By default the left button is held, one click, time = now (a test that needs a fixed time passes it).
inline juce::MouseEvent mouseEvent (juce::Component& c, juce::Point<float> pos, juce::Point<float> down, bool dragged,
                                    juce::ModifierKeys mods = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                    int clicks = 1, juce::Time time = juce::Time::getCurrentTime())
{
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c,
                             time, down, time, clicks, dragged);
}

// Writes the image as a PNG (an older file of that name goes first). False, and no file, if writing failed.
inline bool writePng (const juce::Image& img, const juce::File& file)
{
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat png;
    if (! out.openedOk() || ! png.writeImageToStream (img, out))
    {
        file.deleteFile();
        return false;
    }
    return true;
}

// An ARGB image of w x h logical px at the physical scale `scale` (the pixel size is rounded), on the on-screen renderer
// (NativeImageType = CoreGraphics on mac), cleared to transparent.
inline juce::Image nativeImage (int w, int h, float scale = 1.0f)
{
    return juce::Image (juce::Image::ARGB, juce::roundToInt (static_cast<float> (w) * scale),
                        juce::roundToInt (static_cast<float> (h) * scale), true, juce::NativeImageType());
}

// The same, opaque black.
inline juce::Image blackImage (int w, int h)
{
    auto img = nativeImage (w, h);
    juce::Graphics g (img);
    g.fillAll (juce::Colours::black);
    return img;
}

// Motion forced reduced / full for the life of the guard, back to the system setting after it.
struct MotionGuard
{
    explicit MotionGuard (bool reduced) { bd::plugin::ui::setMotionReducedForTest (reduced); }
    ~MotionGuard() { bd::plugin::ui::setMotionReducedForTest (std::nullopt); }
};

// A processor, a host component, an Animator and a UiContext whose beginEdit / endEdit count the gestures. Derive from
// it for what a test adds. Not copyable: the context holds `this`.
struct UiEnv
{
    std::unique_ptr<bd::plugin::Processor> proc = makeProcessor();
    juce::Component host;
    bd::plugin::ui::Animator anim { host };
    int begins = 0, ends = 0;
    bd::plugin::ui::UiContext ctx { *proc, anim, [this] { ++begins; }, [this] { ++ends; } };

    UiEnv() = default;
    UiEnv (const UiEnv&) = delete;
    UiEnv& operator= (const UiEnv&) = delete;

    // The parameter's plain value (ms, dB, index ...), read from the 0..1 value.
    double plain (const char* id) const
    {
        auto* p = proc->apvts.getParameter (id);
        return static_cast<double> (p->convertFrom0to1 (p->getValue()));
    }
    // A plain value through the host path, like a DAW sets it. An unknown id throws (a typo must not pass silently).
    void set (const char* id, double v)
    {
        auto* p = proc->apvts.getParameter (id);
        if (p == nullptr)
            throw std::logic_error (std::string ("UiEnv::set: unknown parameter id ") + id);
        p->setValueNotifyingHost (p->convertTo0to1 (static_cast<float> (v)));
    }
};

// Counts the gestures the host (a parameter listener) sees.
struct GestureCount final : juce::AudioProcessorParameter::Listener
{
    int begins = 0, ends = 0;
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starting) override { ++(starting ? begins : ends); }
};

// The same and the number of value changes.
struct GestureLog final : juce::AudioProcessorParameter::Listener
{
    int begins = 0, ends = 0, values = 0;
    void parameterValueChanged (int, float) override { ++values; }
    void parameterGestureChanged (int, bool starting) override { (starting ? begins : ends)++; }
};

// A listener of one parameter (by id) for the life of the object. `count` is a GestureCount or a GestureLog.
template <typename Log = GestureCount>
struct Watch
{
    Watch (bd::plugin::Processor& proc, const char* id) : param (proc.apvts.getParameter (id))
    {
        if (param == nullptr)
            throw std::logic_error (std::string ("Watch: unknown parameter id ") + id);   // a typo must not count zeros
        param->addListener (&count);
    }
    Watch (UiEnv& e, const char* id) : Watch (*e.proc, id) {}
    ~Watch() { param->removeListener (&count); }
    Watch (const Watch&) = delete;
    Watch& operator= (const Watch&) = delete;

    juce::RangedAudioParameter* param;
    Log count;
};

// A folder in temp (`prefix` + a random name), removed with the object.
struct Scratch
{
    explicit Scratch (const juce::String& prefix)
        : dir (juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile (prefix + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64())))
    {
    }
    ~Scratch() { dir.deleteRecursively(); }
    Scratch (const Scratch&) = delete;
    Scratch& operator= (const Scratch&) = delete;

    juce::File dir;
};

// A file `name` with `bytes` in a folder of its own in temp (the folder is `prefix` + a random name), removed with the object.
struct TempFile
{
    TempFile (const juce::String& prefix, const juce::String& name, const std::string& bytes) : scratch (prefix)
    {
        dir = scratch.dir;
        dir.createDirectory();
        file = dir.getChildFile (name);
        file.replaceWithData (bytes.data(), bytes.size());
    }
    TempFile (const TempFile&) = delete;
    TempFile& operator= (const TempFile&) = delete;

    Scratch scratch;
    juce::File dir, file;
};

// A fresh preset folder (`prefix` + a random name in temp): the editor reads and writes only there (nothing of the
// user's folder), the override is cleared and the folder removed with the object.
struct PresetDir
{
    explicit PresetDir (const juce::String& prefix) : scratch (prefix), root (scratch.dir)
    {
        bd::plugin::ui::Editor::setPresetDirectoryForTest (root.getChildFile ("presets"));
    }
    ~PresetDir() { bd::plugin::ui::Editor::setPresetDirectoryForTest ({}); }
    PresetDir (const PresetDir&) = delete;
    PresetDir& operator= (const PresetDir&) = delete;

    Scratch scratch;
    juce::File root;
};

// The results of background work wait here until the test runs them (a stand-in for the message loop).
struct Queue
{
    std::mutex m;
    std::vector<std::function<void()>> items;
    void push (std::function<void()> f)
    {
        std::lock_guard<std::mutex> l (m);
        items.push_back (std::move (f));
    }
    int runAll()
    {
        std::vector<std::function<void()>> now;
        {
            std::lock_guard<std::mutex> l (m);
            now.swap (items);
        }
        for (auto& f : now)
            f();
        return static_cast<int> (now.size());
    }
};

} // namespace bd::test::ui_harness
