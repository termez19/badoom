// badoom-cli: a command-line renderer for listening and tests. Not part of the plugin. Modes:
//   kick <kick.json> [--midi N] [--os 1|2|4] -o out.wav    bd::render of the normalized kick.js params (48 kHz)
//   sound <spec.json> [--os 4] [--sample hit.wav] -o out.wav   renderSoundParts (the play button of the page)
//   play <spec.json> (--note N [--hold ms] | --seq seq.json) [--sr 48000] [--tail ms] [--bpm 120] [--sample hit.wav] -o out.wav
//                                                          VoiceEngine over SyncTakeSource(buildNoteTake)
// --sample (sound and play): a WAV file becomes the sample of the layer hit (spec.layer.hit.sample); the hit source stays as the
// spec says, so the spec needs "layer":{"hit":{"source":"sample"}} to play it.
//   spec                                                   prints the factory 808 SoundSpec JSON
// The WAV is 24-bit, mono, or 2-channel when the master has a right channel (wide amount > 0 and no mono check).
// Exit codes: 0 ok, 2 bad arguments, 3 bad input file, 1 the output could not be written or a render failed.
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/kick_params.h"
#include "core/kick_render.h"
#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/version.h"
#include "core/voice/glide_sync.h"
#include "core/voice/sync_take_source.h"
#include "voice_run.h"
#include "wav.h"

namespace {

constexpr int kExitOk = 0;
constexpr int kExitOutput = 1;
constexpr int kExitArgs = 2;
constexpr int kExitInput = 3;

constexpr double kDefaultHoldMs = 500;
constexpr double kDefaultTailMs = 1000;

void usage (std::FILE* f)
{
    std::fprintf (f,
        "badoom-cli %s\n"
        "usage:\n"
        "  badoom-cli kick <kick.json> [--midi N] [--os 1|2|4] -o out.wav\n"
        "  badoom-cli sound <spec.json> [--os 1|2|4] [--sample hit.wav] -o out.wav\n"
        "  badoom-cli play <spec.json> (--note N [--hold ms] | --seq seq.json) [--sr 48000] [--tail ms] [--bpm 120] [--sample hit.wav] -o out.wav\n"
        "  badoom-cli spec\n"
        "  badoom-cli --version\n"
        "seq.json: [{\"t\":ms,\"on\":33},{\"t\":ms,\"off\":33},...]\n"
        "exit codes: 0 ok, 1 output error, 2 bad arguments, 3 bad input file\n",
        bd::versionString());
}

int badArgs (const std::string& msg)
{
    std::fprintf (stderr, "badoom-cli: %s\n", msg.c_str());
    usage (stderr);
    return kExitArgs;
}

int badInput (const std::string& msg)
{
    std::fprintf (stderr, "badoom-cli: %s\n", msg.c_str());
    return kExitInput;
}

struct Args {
    std::vector<std::string> positional;
    std::string out;
    std::optional<int> midi, os, note, sr;
    std::optional<double> hold, tail, bpm;
    std::string seq;
    std::string sample;   // --sample: a WAV for the layer hit
};

bool parseInt (const char* s, long lo, long hi, int& v)
{
    char* end = nullptr;
    errno = 0;
    const long x = std::strtol (s, &end, 10);
    if (end == s || *end != '\0' || errno != 0 || x < lo || x > hi)
        return false;
    v = static_cast<int> (x);
    return true;
}

bool parseMs (const char* s, double& v)
{
    char* end = nullptr;
    errno = 0;
    const double x = std::strtod (s, &end);
    if (end == s || *end != '\0' || errno != 0 || !std::isfinite (x) || x < 0 || x > 600000)
        return false;
    v = x;
    return true;
}

// Returns an empty string on success, else the error text.
std::string parseArgs (int argc, char** argv, int first, Args& a)
{
    for (int i = first; i < argc; ++i)
    {
        const std::string s = argv[i];
        if (s.size() > 1 && s[0] == '-')
        {
            if (i + 1 >= argc)
                return "option " + s + " needs a value";
            const char* v = argv[++i];
            int n = 0;
            double d = 0;
            if (s == "-o")
                a.out = v;
            else if (s == "--midi")
            {
                if (!parseInt (v, 0, 127, n))
                    return "--midi must be an integer 0..127";
                a.midi = n;
            }
            else if (s == "--os")
            {
                if (!parseInt (v, 1, 4, n) || n == 3)
                    return "--os must be 1, 2 or 4";
                a.os = n;
            }
            else if (s == "--note")
            {
                if (!parseInt (v, 0, 127, n))
                    return "--note must be an integer 0..127";
                a.note = n;
            }
            else if (s == "--sr")
            {
                if (!parseInt (v, 8000, 384000, n))
                    return "--sr must be an integer 8000..384000";
                a.sr = n;
            }
            else if (s == "--hold")
            {
                if (!parseMs (v, d))
                    return "--hold must be milliseconds 0..600000";
                a.hold = d;
            }
            else if (s == "--tail")
            {
                if (!parseMs (v, d))
                    return "--tail must be milliseconds 0..600000";
                a.tail = d;
            }
            else if (s == "--bpm")
            {
                char* end = nullptr;
                errno = 0;
                d = std::strtod (v, &end);
                if (end == v || *end != '\0' || errno != 0 || !std::isfinite (d) || d < 10 || d > 1000)
                    return "--bpm must be a number 10..1000";
                a.bpm = d;
            }
            else if (s == "--seq")
                a.seq = v;
            else if (s == "--sample")
                a.sample = v;
            else
                return "unknown option " + s;
        }
        else
            a.positional.push_back (s);
    }
    return {};
}

bool readFile (const std::string& path, std::string& text)
{
    std::ifstream in (path, std::ios::binary);
    if (!in)
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    text = ss.str();
    return !in.bad();
}

// Reads and parses a JSON file; on failure prints the error and returns false.
bool loadJson (const std::string& path, bd::json::Value& v)
{
    std::string text;
    if (!readFile (path, text))
    {
        std::fprintf (stderr, "badoom-cli: cannot read %s\n", path.c_str());
        return false;
    }
    std::string err;
    v = bd::json::parse (text, err);
    if (!err.empty())
    {
        std::fprintf (stderr, "badoom-cli: bad JSON in %s: %s\n", path.c_str(), err.c_str());
        return false;
    }
    return true;
}

// right == nullptr writes a mono file, else a 2-channel one.
int writeOut (const std::string& path, const std::vector<float>& samples, int sr, const std::vector<float>* right = nullptr)
{
    const bd::cli::WavResult r = bd::cli::writeWav24 (path, samples, sr, right);
    if (!r.ok)
    {
        std::fprintf (stderr, "badoom-cli: %s\n", r.error.c_str());
        return kExitOutput;
    }
    std::printf ("wrote %s: %zu samples, %d Hz, 24-bit %s, peak %.4f, clipped %ld\n", path.c_str(), samples.size(), sr,
                 right != nullptr ? "stereo" : "mono", r.peak, r.clipped);
    return kExitOk;
}

int cmdKick (const Args& a)
{
    if (a.positional.size() != 1 || a.out.empty())
        return badArgs ("kick needs <kick.json> and -o out.wav");
    bd::json::Value raw;
    if (!loadJson (a.positional[0], raw))
        return kExitInput;
    if (!raw.isObject())
        return badInput (a.positional[0] + ": the kick params must be a JSON object");
    const bd::KickParams p = bd::normalize (raw);
    bd::RenderOpts o;
    o.midi = a.midi;
    o.oversample = a.os.value_or (4);
    const bd::KickRender r = bd::render (p, o);
    return writeOut (a.out, r.samples, 48000);
}

bool loadSpec (const std::string& path, bd::SoundSpec& spec)
{
    bd::json::Value raw;
    if (!loadJson (path, raw))
        return false;
    if (!raw.isObject())
    {
        std::fprintf (stderr, "badoom-cli: %s: the spec must be a JSON object\n", path.c_str());
        return false;
    }
    spec = bd::fromJson (raw);
    return true;
}

// --sample: reads a WAV file into the layer hit sample (the source of the hit stays as the spec has it). Exit 3 on a bad file.
bool applySample (const Args& a, bd::SoundSpec& spec)
{
    if (a.sample.empty())
        return true;
    std::string bytes;
    if (!readFile (a.sample, bytes))
    {
        std::fprintf (stderr, "badoom-cli: cannot read %s\n", a.sample.c_str());
        return false;
    }
    std::string err;
    const auto sample = bd::importWav (reinterpret_cast<const std::uint8_t*> (bytes.data()), bytes.size(),
                                       std::filesystem::path (a.sample).filename().string(), bd::kMaxSampleFrames, &err);
    if (sample == nullptr)
    {
        std::fprintf (stderr, "badoom-cli: bad WAV in %s: %s\n", a.sample.c_str(), err.c_str());
        return false;
    }
    spec.layer.hit.sample = sample;
    if (spec.layer.hit.source != bd::SoundSpec::Layer::Hit::Source::sample)
        std::fprintf (stderr, "badoom-cli: note: the hit source of the spec is \"%s\", not \"sample\": %s is loaded but not played\n",
                      bd::toString (spec.layer.hit.source), a.sample.c_str());
    return true;
}

int cmdSound (const Args& a)
{
    if (a.positional.size() != 1 || a.out.empty())
        return badArgs ("sound needs <spec.json> and -o out.wav");
    bd::SoundSpec spec;
    if (!loadSpec (a.positional[0], spec) || !applySample (a, spec))
        return kExitInput;
    // The master gives a right channel only with wide > 0 and no mono check (SoundParts::samplesR empty = mono).
    const bd::SoundParts parts = bd::renderSoundParts (spec, a.os.value_or (4));
    return writeOut (a.out, parts.samples, 48000, parts.samplesR.empty() ? nullptr : &parts.samplesR);
}

bool loadSeq (const std::string& path, std::vector<bd::cli::KeyEvent>& events)
{
    bd::json::Value raw;
    if (!loadJson (path, raw))
        return false;
    if (!raw.isArray())
    {
        std::fprintf (stderr, "badoom-cli: %s: the sequence must be a JSON array\n", path.c_str());
        return false;
    }
    int index = 0;
    for (const bd::json::Value& e : raw.items())
    {
        const bd::json::Value* t = e.find ("t");
        const bd::json::Value* on = e.find ("on");
        const bd::json::Value* off = e.find ("off");
        const bool good = e.isObject() && t != nullptr && t->isNumber() && std::isfinite (t->asNum()) && t->asNum() >= 0
                          && (on != nullptr) != (off != nullptr);
        const bd::json::Value* n = on != nullptr ? on : off;
        if (!good || !n->isNumber() || n->asNum() < 0 || n->asNum() > 127 || n->asNum() != std::floor (n->asNum()))
        {
            std::fprintf (stderr, "badoom-cli: %s: bad event #%d (want {\"t\":ms,\"on\":0..127} or {\"t\":ms,\"off\":0..127})\n",
                          path.c_str(), index);
            return false;
        }
        events.push_back ({ t->asNum(), static_cast<int> (n->asNum()), on != nullptr });
        ++index;
    }
    std::stable_sort (events.begin(), events.end(),
                      [] (const bd::cli::KeyEvent& x, const bd::cli::KeyEvent& y) { return x.tMs < y.tMs; });
    return true;
}

int cmdPlay (const Args& a)
{
    if (a.positional.size() != 1 || a.out.empty())
        return badArgs ("play needs <spec.json> and -o out.wav");
    if (a.note.has_value() == !a.seq.empty())
        return badArgs ("play needs exactly one of --note N and --seq seq.json");
    if (!a.seq.empty() && a.hold.has_value())
        return badArgs ("--hold goes with --note, not with --seq");

    bd::SoundSpec spec;
    if (!loadSpec (a.positional[0], spec) || !applySample (a, spec))
        return kExitInput;

    std::vector<bd::cli::KeyEvent> events;
    const double tail = a.tail.value_or (kDefaultTailMs);
    double endMs = 0;
    if (a.note)
    {
        const double hold = a.hold.value_or (kDefaultHoldMs);
        events.push_back ({ 0, *a.note, true });
        events.push_back ({ hold, *a.note, false });
        endMs = hold;
    }
    else
    {
        if (!loadSeq (a.seq, events))
            return kExitInput;
        for (const bd::cli::KeyEvent& e : events)
            endMs = std::max (endMs, e.tMs);
    }

    bd::cli::VoiceRunConfig cfg;
    cfg.sampleRate = a.sr.value_or (48000);
    cfg.glide = spec.glide.mode == bd::GlideMode::off      ? bd::cli::RunGlide::Off
                : spec.glide.mode == bd::GlideMode::always ? bd::cli::RunGlide::Always
                                                           : bd::cli::RunGlide::Legato;
    cfg.glideMs = bd::effectiveGlideMs (spec.glide.sync, spec.glide.note, spec.glide.ms, a.bpm.value_or (120.0));
    cfg.style = spec.playStyle == bd::PlayStyle::trigger ? bd::cli::RunStyle::Trigger : bd::cli::RunStyle::Note;
    cfg.relTimeMode = spec.release.mode == bd::SoundSpec::Release::Mode::time;   // a trigger voice ignores it (the engine)
    cfg.relMs = spec.release.ms;
    cfg.relC = spec.release.c;
    cfg.relPts = spec.release.pts;
    cfg.totalMs = endMs + tail;
    cfg.ceiling = std::pow (10.0, std::clamp (spec.master.out.ceiling, -12.0, 0.0) / 20.0);   // as the master clamps and converts it

    bd::SyncTakeSource source (bd::buildNoteTake);
    source.setSpec (spec);
    const bd::cli::VoiceRunOutput out = bd::cli::runVoice (source, cfg, events);
    // Same rule as the master (sound.cpp masterParts: hasR = wide.amount > 0, mono check gives R == L): stereo file or mono.
    const bool stereo = spec.master.wide.amount > 0 && !spec.master.wide.monoCheck;
    return writeOut (a.out, out.left, a.sr.value_or (48000), stereo ? &out.right : nullptr);
}

int cmdSpec (const Args& a)
{
    if (!a.positional.empty() || !a.out.empty())
        return badArgs ("spec takes no arguments");
    std::printf ("%s\n", bd::json::write (bd::toJson (bd::factory808())).c_str());
    return kExitOk;
}

}  // namespace

int main (int argc, char** argv)
{
    if (argc < 2)
        return badArgs ("no command");
    const std::string cmd = argv[1];
    if (cmd == "--version")
    {
        std::printf ("badoom-cli %s\n", bd::versionString());
        return kExitOk;
    }
    if (cmd == "--help" || cmd == "-h")
    {
        usage (stdout);
        return kExitOk;
    }
    if (cmd != "kick" && cmd != "sound" && cmd != "play" && cmd != "spec")
        return badArgs ("unknown command " + cmd);

    Args a;
    const std::string err = parseArgs (argc, argv, 2, a);
    if (!err.empty())
        return badArgs (err);

    // Options that do not belong to the mode are a mistake, not a no-op.
    const bool playOnly = a.note || a.sr || a.hold || a.tail || a.bpm || !a.seq.empty();
    if ((cmd == "kick" || cmd == "spec") && !a.sample.empty())
        return badArgs ("--sample is for sound and play only");
    if (cmd != "play" && playOnly)
        return badArgs ("--note, --hold, --seq, --sr, --tail and --bpm are for play only");
    if (cmd != "kick" && a.midi)
        return badArgs ("--midi is for kick only");
    if (cmd == "play" && a.os)
        return badArgs ("--os is for kick and sound only");

    try
    {
        if (cmd == "kick")
            return cmdKick (a);
        if (cmd == "sound")
            return cmdSound (a);
        if (cmd == "play")
            return cmdPlay (a);
        return cmdSpec (a);
    }
    catch (const std::exception& e)
    {
        std::fprintf (stderr, "badoom-cli: render failed: %s\n", e.what());
        return kExitOutput;
    }
}
