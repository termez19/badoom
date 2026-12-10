#include "voice_run.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "core/voice/voice_engine.h"

namespace bd::cli {

VoiceRunOutput runVoice (TakeSource& source, const VoiceRunConfig& cfg, const std::vector<KeyEvent>& events)
{
    constexpr int kBlock = 512;
    const int64_t total = std::max<int64_t> (1, std::llround (cfg.totalMs * cfg.sampleRate / 1000.0));

    VoiceEngine engine;
    engine.prepare (cfg.sampleRate, kBlock);
    engine.setSource (&source);
    engine.setGlide (cfg.glide == RunGlide::Off      ? GlideMode::off
                     : cfg.glide == RunGlide::Always ? GlideMode::always
                                                     : GlideMode::legato,
                     cfg.glideMs);
    engine.setPlayStyle (cfg.style == RunStyle::Trigger ? PlayStyle::trigger : PlayStyle::note);
    engine.setRelease (cfg.relTimeMode, cfg.relMs, cfg.relC, cfg.relPts.data(), static_cast<int> (cfg.relPts.size()));
    engine.setCeiling (cfg.ceiling);

    VoiceRunOutput out;
    out.left.assign (static_cast<size_t> (total), 0.0f);
    out.right.assign (static_cast<size_t> (total), 0.0f);
    size_t next = 0;
    for (int64_t pos = 0; pos < total; pos += kBlock)
    {
        const int n = static_cast<int> (std::min<int64_t> (kBlock, total - pos));
        while (next < events.size())
        {
            const KeyEvent& e = events[next];
            const int64_t at = std::llround (e.tMs * cfg.sampleRate / 1000.0);
            if (at >= pos + n)
                break;
            const int offset = static_cast<int> (std::max<int64_t> (0, at - pos));
            if (e.on)
                engine.noteOn (e.note, offset);
            else
                engine.noteOff (e.note, offset);
            ++next;
        }
        engine.process (out.left.data() + pos, out.right.data() + pos, n);
    }
    engine.reset();
    return out;
}

}  // namespace bd::cli
