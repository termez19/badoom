#include "plugin/ui/DragOut.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include <juce_audio_formats/juce_audio_formats.h>

namespace bd::plugin::ui
{

DragOut::StartFn& DragOut::startFn()
{
    static StartFn fn = [] (const juce::StringArray& files, bool canMove, juce::Component* source)
    {
        juce::DragAndDropContainer::performExternalDragDropOfFiles (files, canMove, source, nullptr);
        return true;
    };
    return fn;
}

bool DragOut::startExternalDrag (const juce::StringArray& files, juce::Component* source)
{
    const auto& fn = startFn();
    return fn ? fn (files, false, source) : false;
}

namespace
{
    juce::File& overrideDir()
    {
        static juce::File dir;   // message thread only
        return dir;
    }

    juce::File madeOrNone (const juce::File& dir)
    {
        if (dir == juce::File() || ! dir.createDirectory().wasOk() || ! dir.isDirectory())
            return {};
        return dir;
    }

    juce::String slug (const juce::String& s, const juce::String& fallback)
    {
        juce::String out;
        bool dash = false;
        for (auto c : s.toLowerCase())
        {
            if (c == '#')
                c = 's';
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            {
                if (dash && out.isNotEmpty())
                    out << '-';
                dash = false;
                out << juce::String::charToString (c);
            }
            else
                dash = true;
        }
        return out.isEmpty() ? fallback : out;
    }
}

void DragOut::setRootOverride (const juce::File& dir)
{
    overrideDir() = dir;
}

juce::File DragOut::rootOverride()
{
    return overrideDir();
}

juce::Array<juce::File> DragOut::userRoots()
{
    return { juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Badoom").getChildFile ("Drag"),
             juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Badoom").getChildFile ("Drag") };
}

juce::File DragOut::firstMade (const juce::Array<juce::File>& dirs)
{
    for (const auto& d : dirs)
        if (const auto made = madeOrNone (d); made != juce::File())
            return made;
    return {};
}

juce::File DragOut::dragRoot()
{
    if (overrideDir() != juce::File())
        return madeOrNone (overrideDir());
    return firstMade (userRoots());
}

juce::String DragOut::fileName (const juce::String& preset, const juce::String& note, double ms, juce::Time t)
{
    return "badoom-" + slug (preset, "sound") + "-" + slug (note, "root") + "-" + juce::String (juce::roundToInt (ms)) + "ms-"
         + t.formatted ("%Y%m%d-%H%M%S") + ".wav";
}

juce::File DragOut::freeFile (const juce::File& folder, const juce::String& name)
{
    auto file = folder.getChildFile (name);
    const auto stem = file.getFileNameWithoutExtension();
    const auto ext = file.getFileExtension();
    for (int i = 2; file.exists(); ++i)
        file = folder.getChildFile (stem + "-" + juce::String (i) + ext);
    return file;
}

bool DragOut::hasPlayed (const bd::WaveView* view) noexcept
{
    return view != nullptr && ! view->played.empty();
}

juce::File DragOut::write (const bd::WaveView& view, const juce::File& folder, const juce::String& name)
{
    if (view.played.empty() || name.isEmpty() || folder == juce::File() || ! folder.createDirectory().wasOk())
        return {};
    const auto file = freeFile (folder, name);
    const bool stereo = view.playedR.size() == view.played.size();
    const int channels = stereo ? 2 : 1;
    const int n = static_cast<int> (view.played.size());

    auto stream = std::make_unique<juce::FileOutputStream> (file);
    if (stream->failedToOpen())
        return {};
    stream->setPosition (0);
    stream->truncate();

    bool ok = false;
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (stream.get(), kSampleRate, static_cast<unsigned int> (channels), kBits, {}, 0));
        if (writer != nullptr)
        {
            stream.release();   // the writer owns it now
            const float* ch[2] = { view.played.data(), stereo ? view.playedR.data() : nullptr };
            ok = writer->writeFromFloatArrays (ch, channels, n);
        }
    }
    if (! ok)
    {
        file.deleteFile();
        return {};
    }
    return file;
}

} // namespace bd::plugin::ui
