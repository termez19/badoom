// Helpers of the UI tests: PNG snapshots for human review (never compared by pixels, PLAN C9) and a fake clock.
// Snapshots go to build/ui-snapshots (the parent of BADOOM_GOLDEN_DIR + /ui-snapshots).
#pragma once

#include <functional>
#include <memory>
#include <string>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace bd::test::ui_support
{

inline juce::File snapshotDir()
{
    auto dir = juce::File (BADOOM_GOLDEN_DIR).getParentDirectory().getChildFile ("ui-snapshots");
    dir.createDirectory();
    return dir;
}

// Paints the component (sized to w x h logical px) at the physical scale `scale` with the on-screen renderer
// (NativeImageType = CoreGraphics on mac) and returns the image.
inline juce::Image renderImage (juce::Component& c, int w, int h, float scale)
{
    c.setSize (w, h);
    const int pw = juce::roundToInt (static_cast<float> (w) * scale);
    const int ph = juce::roundToInt (static_cast<float> (h) * scale);
    juce::Image img (juce::Image::ARGB, pw, ph, true, juce::NativeImageType());
    {
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (scale));
        c.paintEntireComponent (g, true);
    }
    return img;
}

// renderImage + write <snapshotDir>/<name>.png. Returns the file (does not exist if writing failed).
inline juce::File renderToPng (juce::Component& c, int w, int h, float scale, const std::string& name)
{
    const auto img = renderImage (c, w, h, scale);
    auto file = snapshotDir().getChildFile (juce::String (name) + ".png");
    file.deleteFile();
    juce::FileOutputStream out (file);
    juce::PNGImageFormat png;
    if (! out.openedOk() || ! png.writeImageToStream (img, out))
        file.deleteFile();
    return file;
}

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

// Opens the processor's editor as type E (REQUIRE-free: null if the editor is not an E).
template <typename E>
std::unique_ptr<E, CloseEditor> openEditorAs (juce::AudioProcessor& p)
{
    auto* raw = p.createEditorAndMakeActive();
    auto* e = dynamic_cast<E*> (raw);
    if (e == nullptr && raw != nullptr)
        CloseEditor {} (raw);
    return std::unique_ptr<E, CloseEditor> (e);
}

// A manual clock in ms for animation tests: hand fn() to a component's clock hook and move time with advance().
struct FakeClock
{
    double ms = 0.0;
    void advance (double dt) noexcept { ms += dt; }
    std::function<double()> fn() { return [this] { return ms; }; }
};

} // namespace bd::test::ui_support
