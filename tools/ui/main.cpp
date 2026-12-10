// badoom_ui_tool (PLAN 3.13, 5, 6): the review tool of the native editor. Not a test runner.
//
//   badoom_ui_tool snap  --out DIR         one PNG per UI state and size: DIR/<state>-<w>x<h>@<s>.png
//   badoom_ui_tool bench --out FILE.json   frame costs, cache memory, open and close times (Release numbers are the ones
//                                          that count), a table on stdout and the JSON in FILE
//
// The editor is the real one (Processor + Editor, NativeImageType = the on-screen CoreGraphics renderer), driven only
// through Editor::TestHooks and the public parts. The Animator runs on its manual clock, so the shots and the numbers
// do not depend on the display. Message thread only.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#if JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#endif

#include "core/json.h"
#include "core/sample.h"
#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/wave_view.h"
#include "plugin/PluginProcessor.h"
#include "plugin/ui/Editor.h"
#include "plugin/ui/FxLayer.h"
#include "plugin/ui/Glow.h"
#include "plugin/ui/MixStrip.h"
#include "plugin/ui/MotionPrefs.h"
#include "plugin/ui/PanelLayer.h"
#include "plugin/ui/SnapBlock.h"
#include "plugin/ui/StageEditor.h"
#include "plugin/ui/StageView.h"
#include "plugin/ui/Theme.h"
#include "plugin/ui/WaveLayer.h"

namespace
{
using bd::plugin::Processor;
using bd::plugin::ui::CurveEdit;
using bd::plugin::ui::Editor;
using bd::plugin::ui::MixStrip;
using bd::plugin::ui::Setting;
namespace frame = bd::plugin::ui::frame;

constexpr double kFrameMs = 1000.0 / 60.0;

// ---- small helpers ----------------------------------------------------------------------------------------------------

using Clock = std::chrono::steady_clock;

double msSince (Clock::time_point t0)
{
    return std::chrono::duration<double, std::milli> (Clock::now() - t0).count();
}

// The message loop of a console app: on macOS the CoreFoundation run loop (timers, async updates, the VBlank-free parts
// of JUCE); elsewhere the tool only sleeps (the editor is a macOS UI).
void pump (int ms)
{
#if JUCE_MAC
    CFRunLoopRunInMode (kCFRunLoopDefaultMode, static_cast<double> (ms) / 1000.0, false);
#else
    juce::Thread::sleep (ms);
#endif
}

bool waitFor (const std::function<bool()>& ok, int timeoutMs)
{
    const auto t0 = Clock::now();
    while (! ok())
    {
        if (msSince (t0) > timeoutMs)
            return false;
        pump (10);
    }
    return true;
}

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
using EditorPtr = std::unique_ptr<Editor, CloseEditor>;

std::unique_ptr<Processor> makeProcessor()
{
    auto p = std::make_unique<Processor>();
    p->setPlayConfigDetails (0, 2, 48000.0, 512);
    p->prepareToPlay (48000.0, 512);
    return p;
}

// The first view of the root render comes from the worker; the message loop delivers it.
bool waitFirstView (Processor& p)
{
    return waitFor ([&] { p.pollParams(); return p.waveView() != nullptr; }, 10000);
}

// An older render may still be on its way: the view counts as settled when it did not change for 300 ms.
void settleView (Processor& p)
{
    const auto old = p.waveView();
    p.pollParams();
    // 2 s: a change that the take cache already knows publishes no new view (nothing to wait for), do not sit 5 s on it.
    waitFor ([&] { p.pollParams(); return p.waveView() != nullptr && p.waveView() != old; }, 2000);
    auto last = p.waveView();
    auto since = Clock::now();
    waitFor ([&] {
        p.pollParams();
        if (p.waveView() != last)
        {
            last = p.waveView();
            since = Clock::now();
        }
        return msSince (since) > 300.0;
    }, 5000);
    pump (40);
    p.pollUiForTest();
}

void setPlain (Processor& p, const char* id, double plain)
{
    if (auto* param = p.apvts.getParameter (id))
        param->setValueNotifyingHost (param->convertTo0to1 (static_cast<float> (plain)));
}

// Lets what moves (an ease after a preset load) run out on the manual clock, so a shot shows a settled picture.
void runOut (Editor& ed)
{
    auto& anim = ed.animator();
    for (int i = 0; anim.running() && i < 1200; ++i)
        anim.tickForTest (kFrameMs);
}

struct Session
{
    std::unique_ptr<Processor> proc;
    EditorPtr ed;
};

// A new instance with an editor on the manual clock. Returns false (and says why) if the root view never came.
// standalone: the processor says it is the Standalone's, so the editor builds the window chrome (dots, gear) in the logo line.
bool openSession (Session& s, int w = 1280, int h = 896, bool standalone = false)
{
    // The wrapper type is read by the constructor of the processor (the Standalone wrapper sets it the same way).
    if (standalone)
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
    s.proc = makeProcessor();
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
    if (! waitFirstView (*s.proc))
    {
        std::fprintf (stderr, "error: the root WaveView did not arrive in 10 s\n");
        return false;
    }
    auto* raw = s.proc->createEditorAndMakeActive();
    s.ed.reset (dynamic_cast<Editor*> (raw));
    if (s.ed == nullptr)
    {
        if (raw != nullptr)
            CloseEditor {} (raw);
        std::fprintf (stderr, "error: the editor is not a bd::plugin::ui::Editor\n");
        return false;
    }
    s.ed->setSize (w, h);
    s.ed->animator().setManualClock (true);
    s.proc->pollUiForTest();
    pump (30);
    runOut (*s.ed);
    return true;
}

juce::File presetScratchDir()
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("zz_B6A_ui_tool_presets");
}

// A synthetic sample for the LAYER panel: a decaying click-and-tone, 0.35 s.
std::shared_ptr<const bd::LayerSample> syntheticSample()
{
    std::vector<float> pcm (16800);
    for (std::size_t i = 0; i < pcm.size(); ++i)
    {
        const double t = static_cast<double> (i) / 48000.0;
        pcm[i] = static_cast<float> (std::sin (2.0 * 3.14159265358979 * (900.0 - 1400.0 * t) * t) * std::exp (-t * 14.0) * 0.9);
    }
    return bd::makeSample (48000, bd::f32ToB64 (pcm), "synthetic-click", bd::kMaxSampleFrames);
}

std::string slug (const juce::String& name)
{
    juce::String out;
    bool dash = false;
    for (auto c : name.toLowerCase())
    {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
        {
            if (dash && out.isNotEmpty())
                out << '-';
            out << juce::String::charToString (c);
            dash = false;
        }
        else
            dash = true;
    }
    return out.toStdString();
}

// ====================================================================================================================
// snap
// ====================================================================================================================

struct Size
{
    int w, h;
    float s;
};

// The window sizes of the 1280x896 frame (Editor::kMinW.. kMaxW: 960x672, default 1120x784, 2560x1792).
const std::vector<Size> kAllSizes = { { 960, 672, 1.0f }, { 1120, 784, 1.0f }, { 1280, 896, 1.0f }, { 1280, 896, 2.0f },
                                      { 2560, 1792, 1.0f } };
const std::vector<Size> kStdSizes = { { 1280, 896, 1.0f }, { 1280, 896, 2.0f } };
const std::vector<Size> kOneSize = { { 1280, 896, 1.0f } };

struct State
{
    std::string name;
    const std::vector<Size>* sizes;
    std::function<bool (Session&)> setup;
    bool reduced = false;
    bool standalone = false;                     // the editor of the Standalone app (window chrome in the logo line)
    std::function<void (Session&)> after;        // let go of what the setup left held (a snapshot, a dragged dot)
};

juce::MouseEvent mouseEvent (juce::Component& c, juce::Point<float> pos, juce::Point<float> down, bool dragged);

// The parameters changed, the root render and the views (stems, release) of the editor are done, what eases has run out.
void settleAll (Session& s)
{
    settleView (*s.proc);
    s.ed->settleViewsForTest (10000);
    pump (30);
    s.proc->pollUiForTest();
    runOut (*s.ed);
}

bool loadAndSettle (Session& s, const char* factory)
{
    if (! s.ed->testHooks().loadFactory (factory))
    {
        std::fprintf (stderr, "error: no factory preset %s\n", factory);
        return false;
    }
    settleAll (s);
    return true;
}

// A hit sample in the SAMPLE lane of MIX: the sample on the processor and the lane on (the legacy hitSource is not used).
void withSample (Session& s)
{
    s.proc->setLayerSample (syntheticSample());
    setPlain (*s.proc, "mixSampleOn", 1.0);
    settleAll (s);
}

void lanesOn (Session& s, bool tick, bool sample, bool noise)
{
    setPlain (*s.proc, "mixHitOn", tick ? 1.0 : 0.0);
    setPlain (*s.proc, "mixSampleOn", sample ? 1.0 : 0.0);
    setPlain (*s.proc, "mixNoiseOn", noise ? 1.0 : 0.0);
    settleAll (s);
}

// One extra dot on the amp envelope between the attack and the hold (the hold stays the last dot); index 2 in the stage.
// The cap is the model's: kEnvMid dots on the fall and kEnvMaxExtra extra points in all (the fall plus the release slope).
bool addExtraDot (Session& s)
{
    const auto spec = s.proc->curves();
    const int onFall = static_cast<int> (spec.amp.size()) - 3;
    if (spec.amp.size() < 3 || onFall >= bd::kEnvMid || onFall + static_cast<int> (spec.release.pts.size()) >= bd::kEnvMaxExtra)
        return false;
    auto amp = spec.amp;
    const auto sus = amp.size() - 1;
    bd::Dot d;
    d.t = amp[1].t + (amp[sus].t - amp[1].t) * 0.4;
    d.v = std::min (1.0, 0.5 * (amp[1].v + amp[sus].v) + 0.12);
    d.c = -0.2;
    amp.insert (amp.begin() + static_cast<std::ptrdiff_t> (sus), d);
    s.proc->setCurves (spec.pitch, amp, spec.ampHold >= 0 ? static_cast<int> (amp.size()) - 1 : -1, spec.release.c,
                       spec.release.pts);
    settleAll (s);
    return true;
}

// One extra point on the release slope (35 % of the release time, 55 % of the hold level: a little above the line).
bool addReleasePoint (Session& s)
{
    const auto spec = s.proc->curves();
    const int onFall = static_cast<int> (spec.amp.size()) - 3;
    auto pts = spec.release.pts;
    if (spec.amp.size() < 3 || onFall + static_cast<int> (pts.size()) >= bd::kEnvMaxExtra)
        return false;
    pts.push_back ({ 0.35, 0.55, -0.2 });
    s.proc->setCurves (spec.pitch, spec.amp, spec.ampHold, spec.release.c, pts);
    settleAll (s);
    return true;
}

// The hold time (ms), its level and the release time (ms) through the env* parameters, then the picture settles.
void setEnv (Session& s, double holdMs, double holdLevel, double relMs)
{
    setPlain (*s.proc, "envSustainMs", holdMs);
    setPlain (*s.proc, "envSustainLevel", holdLevel);
    setPlain (*s.proc, "envReleaseMs", relMs);
    settleAll (s);
    // The stage view follows the last env* parameter one step late here (onParam reads the value before the processor has
    // it), so it is fed once more the way onParam does it.
    s.ed->stageView().setCurves (s.proc->currentSpec());
    runOut (*s.ed);
}

using bd::plugin::ui::StageView;

// The handle of the stage as drawn now (the hit point of the editor); false if there is none.
bool findHandle (Session& s, StageView::Kind kind, int index, juce::Point<float>& at)
{
    for (const auto& h : s.ed->stageView().handles())
        if (h.kind == kind && (index < 0 || h.index == index))
        {
            at = h.pos;
            return true;
        }
    return false;
}

// The pointer over a handle of the stage (no press).
bool hoverHandle (Session& s, StageView::Kind kind, int index)
{
    juce::Point<float> at;
    if (! findHandle (s, kind, index, at))
        return false;
    auto& se = s.ed->stageEditor();
    se.mouseMove (mouseEvent (se, at, at, false));
    return true;
}

// Press on the release point and drag it a little (the gesture stays held); the same as the bench does.
bool dragReleasePoint (Session& s)
{
    juce::Point<float> at;
    if (! findHandle (s, StageView::Kind::relPoint, 0, at))
        return false;
    auto& se = s.ed->stageEditor();
    se.mouseDown (mouseEvent (se, at, at, false));
    for (int i = 1; i <= 4; ++i)
        se.mouseDrag (mouseEvent (se, at + juce::Point<float> (6.0f * static_cast<float> (i), -5.0f * static_cast<float> (i)), at, true));
    return true;
}

// Press on the release node and push it left past the hold: the release stops at its 0.5 ms and the drag is held.
bool dragReleaseToMin (Session& s)
{
    juce::Point<float> at, hold;
    if (! findHandle (s, StageView::Kind::release, -1, at) || ! findHandle (s, StageView::Kind::hold, -1, hold))
        return false;
    auto& se = s.ed->stageEditor();
    se.mouseDown (mouseEvent (se, at, at, false));
    const int steps = 8;
    for (int i = 1; i <= steps; ++i)
    {
        const float x = at.x + (hold.x - 24.0f - at.x) * static_cast<float> (i) / static_cast<float> (steps);
        se.mouseDrag (mouseEvent (se, { x, at.y }, at, true));
    }
    settleAll (s);   // the parameters reach the processor and the view eases to the new picture end: the shot shows it settled
    // The picture stayed one step behind the last env* change of the drag (the release at 47 ms while the parameter is
    // 0.5 ms), so the stage view is fed once more here the way onParam does it.
    s.ed->stageView().setCurves (s.proc->currentSpec());
    runOut (*s.ed);
    return true;
}

// A double-click on the hold node: it always stays, the hint line says so.
bool doubleClickHold (Session& s)
{
    juce::Point<float> at;
    if (! findHandle (s, StageView::Kind::hold, -1, at))
        return false;
    auto& se = s.ed->stageEditor();
    se.mouseMove (mouseEvent (se, at, at, false));
    se.mouseDoubleClick (mouseEvent (se, at, at, false));
    return true;
}

// Press on the extra dot and drag it a little; the gesture stays held (the readout shows), after() lets go.
bool dragExtraDot (Session& s)
{
    auto& se = s.ed->stageEditor();
    const auto spec = s.proc->curves();
    if (spec.amp.size() < 4)
        return false;
    const auto& g = s.ed->stageView().geom();
    const auto& d = spec.amp[2];
    const juce::Point<float> at (static_cast<float> (g.xOf (d.t)), static_cast<float> (g.yOfG (d.v)));
    se.mouseDown (mouseEvent (se, at, at, false));
    for (int i = 1; i <= 4; ++i)
        se.mouseDrag (mouseEvent (se, at + juce::Point<float> (6.0f * static_cast<float> (i), -5.0f * static_cast<float> (i)), at, true));
    return true;
}

// Three saved sounds (the default, Concrete, Blown Cone) and, with hold, the second one held (the stage shows it).
bool saveSnapshots (Session& s, bool hold)
{
    auto& sb = s.ed->snapBlock();
    if (! sb.save (0))
        return false;
    if (! loadAndSettle (s, "Concrete") || ! sb.save (1))
        return false;
    if (! loadAndSettle (s, "Blown Cone") || ! sb.save (2))
        return false;
    settleAll (s);
    if (hold)
    {
        if (! sb.hold (1))
            return false;
        settleAll (s);
    }
    return true;
}

std::vector<State> allStates()
{
    auto& all = kAllSizes;
    auto& std2 = kStdSizes;
    std::vector<State> v;
    auto add = [&v] (State st) { v.push_back (std::move (st)); };
    add ({ "default", &all, [] (Session&) { return true; } });

    // Each panel in the slot (one panel is always open; WAVE at the start).
    const struct { const char* name; Setting s; const std::vector<Size>* sizes; } panels[] = {
        { "panel-wave", Setting::wave, &std2 },   { "panel-glide", Setting::glide, &std2 }, { "panel-dirt", Setting::dirt, &std2 },
        { "panel-filter", Setting::filter, &all }, { "panel-wide", Setting::wide, &std2 },  { "panel-clip", Setting::clip, &std2 } };
    for (const auto& p : panels)
    {
        const auto setting = p.s;
        add ({ p.name, p.sizes, [setting] (Session& s) { return s.ed->testHooks().openPanel (setting); } });
    }
    add ({ "panel-dirt-sparks", &std2, [] (Session& s) {
        if (! loadAndSettle (s, "Blown Cone") || ! s.ed->testHooks().openPanel (Setting::dirt))
            return false;
        runOut (*s.ed);
        s.ed->testHooks().playAt (150.0);
        return true;
    } });

    // LAYERS on its three tabs (a tap on a lane of MIX opens the tab of that lane).
    add ({ "panel-layers-tick", &std2, [] (Session& s) {
        lanesOn (s, true, false, false);
        return s.ed->testHooks().openPanel (Setting::layer) && s.ed->layerPanel().selectTab (MixStrip::tick);
    } });
    add ({ "panel-layers-sample", &std2, [] (Session& s) {
        withSample (s);
        return s.ed->testHooks().openPanel (Setting::layer) && s.ed->layerPanel().selectTab (MixStrip::sample);
    } });
    add ({ "panel-layers-sample-empty", &std2, [] (Session& s) {
        return s.ed->testHooks().openPanel (Setting::layer) && s.ed->layerPanel().selectTab (MixStrip::sample);
    } });
    add ({ "panel-layers-noise", &std2, [] (Session& s) {
        lanesOn (s, false, false, true);
        return s.ed->testHooks().openPanel (Setting::layer) && s.ed->layerPanel().selectTab (MixStrip::noise);
    } });

    add ({ "panel-preset", &std2, [] (Session& s) { s.ed->testHooks().openPresets(); return true; } });
    add ({ "help", &std2, [] (Session& s) { s.ed->testHooks().openHelp(); return true; } });

    // MIX with a sample (all lanes on) and without (the sample lane is the drop frame).
    add ({ "mix-sample", &std2, [] (Session& s) {
        s.proc->setLayerSample (syntheticSample());
        lanesOn (s, true, true, true);
        return true;
    } });
    add ({ "mix-no-sample", &std2, [] (Session& s) { lanesOn (s, true, false, true); return true; } });

    // The snapshots: empty is the default shot; saved (three cells), one held.
    add ({ "snaps-saved", &std2, [] (Session& s) { return saveSnapshots (s, false); } });
    add ({ "snaps-held", &std2, [] (Session& s) { return saveSnapshots (s, true); },
           false, false, [] (Session& s) { s.ed->snapBlock().letGo(); } });

    // The stage in the two play styles (a note holds its sustain, a trigger releases at once).
    add ({ "scene-note", &std2, [] (Session& s) {
        if (! loadAndSettle (s, "Longboat"))
            return false;
        setPlain (*s.proc, "playStyle", 1.0);   // note
        settleAll (s);
        return true;
    } });
    add ({ "scene-trigger", &std2, [] (Session& s) {
        if (! loadAndSettle (s, "Longboat"))
            return false;
        setPlain (*s.proc, "playStyle", 0.0);   // trigger
        settleAll (s);
        return true;
    } });

    // Extra dots of the amp envelope: at rest, hovered, dragged.
    add ({ "env-extra", &std2, [] (Session& s) { return loadAndSettle (s, "Knock") && addExtraDot (s); } });
    add ({ "env-extra-hover", &std2, [] (Session& s) {
        return loadAndSettle (s, "Knock") && addExtraDot (s) && s.ed->testHooks().hoverDot (CurveEdit::Env::amp, 2);
    } });
    add ({ "env-extra-drag", &std2, [] (Session& s) { return loadAndSettle (s, "Knock") && addExtraDot (s) && dragExtraDot (s); },
           false, false, [] (Session& s) {
               auto& se = s.ed->stageEditor();
               const juce::Point<float> p;
               se.mouseUp (mouseEvent (se, p, p, true));
           } });

    // The volume envelope of step 5 (three nodes, names on them, the release points): the fresh Start 808, a hold at 100 %,
    // a point on the release slope (rest, hovered), the release at its minimum (the green min and the hint line), the hint of
    // a refused delete, the release node under the hold (drawn 18 px to the right).
    auto letGoDrag = [] (Session& s)
    {
        auto& se = s.ed->stageEditor();
        const juce::Point<float> p;
        se.mouseUp (mouseEvent (se, p, p, true));
    };
    add ({ "env-default", &std2, [] (Session& s) { return loadAndSettle (s, "Start 808"); } });
    add ({ "env-hold-100", &std2, [] (Session& s) {
        if (! loadAndSettle (s, "Start 808"))
            return false;
        setEnv (s, 1200.0, 1.0, 500.0);
        return true;
    } });
    add ({ "env-long-sound", &std2, [] (Session& s) {   // L6: a long sound near the 4 s limit (hold 2500 + release 1400)
        if (! loadAndSettle (s, "Start 808"))
            return false;
        setEnv (s, 2500.0, 0.5, 1400.0);
        return true;
    } });
    add ({ "env-rel-point", &std2, [] (Session& s) { return loadAndSettle (s, "Start 808") && addReleasePoint (s); } });
    add ({ "env-rel-point-hover", &std2, [] (Session& s) {
        return loadAndSettle (s, "Start 808") && addReleasePoint (s) && hoverHandle (s, StageView::Kind::relPoint, 0);
    } });
    add ({ "env-limit-release-min", &std2, [] (Session& s) { return loadAndSettle (s, "Start 808") && dragReleaseToMin (s); },
           false, false, letGoDrag });
    add ({ "env-help", &std2, [] (Session& s) {   // "how the envelope works", with a point on the release slope
        if (! (loadAndSettle (s, "Start 808") && addReleasePoint (s)))
            return false;
        s.ed->stageEditor().setHelp (true);
        return true;
    } });
    add ({ "env-delete-hint", &std2, [] (Session& s) { return loadAndSettle (s, "Start 808") && doubleClickHold (s); } });
    add ({ "env-release-near-hold", &std2, [] (Session& s) {
        if (! loadAndSettle (s, "Start 808"))
            return false;
        setEnv (s, 400.0, 0.02, 4.0);   // the hold near 0 and a very short release: the release node is drawn 18 px right of the hold
        return true;
    } });

    // Dirt: the dust (sparks), the shake.
    add ({ "dust", &all, [] (Session& s) {
        if (! loadAndSettle (s, "Blown Cone"))
            return false;
        s.ed->testHooks().playAt (150.0);
        return true;
    } });
    add ({ "shake", &std2, [] (Session& s) {
        if (! loadAndSettle (s, "Concrete"))
            return false;
        s.ed->testHooks().playAt (20.0);
        return true;
    } });
    add ({ "icon-drag", &std2, [] (Session& s) { s.ed->testHooks().dragIcon (Setting::dirt, -40.0f); return true; } });
    add ({ "dot-hover", &std2, [] (Session& s) { return s.ed->testHooks().hoverDot (CurveEdit::Env::amp, 2); } });
    add ({ "drop-overlay", &std2, [] (Session& s) { s.ed->testHooks().dropOverlay (true); return true; } });
    const char* names[] = { "Start 808", "Knock", "Longboat", "Blown Cone", "Concrete", "Wide Rust", "One Shot" };
    for (int i = 0; i < 7; ++i)
    {
        const std::string n = names[i];
        add ({ "preset-" + std::to_string (i + 1) + "-" + slug (n), &std2,
               [n] (Session& s) { return loadAndSettle (s, n.c_str()); } });
    }
    // One frame with the reduced-motion switch on: the same moment as `dust`, but no dust and no shake.
    add ({ "dust-reduced", &kOneSize, [] (Session& s) {
        bd::plugin::ui::setMotionReducedForTest (true);
        if (! loadAndSettle (s, "Blown Cone"))
            return false;
        s.ed->testHooks().playAt (150.0);
        return true;
    }, true });
    // The Standalone window: the chrome (dots, gear) sits in the logo line, the logo and the name are moved to the right.
    add ({ "standalone", &std2, [] (Session&) { return true; }, false, true });
    return v;
}

bool writePng (const juce::Image& img, const juce::File& file)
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

int runSnap (const juce::File& outDir)
{
    outDir.createDirectory();
    for (const auto& f : outDir.findChildFiles (juce::File::findFiles, false, "*.png"))
        f.deleteFile();   // our own previous run

    Editor::setPresetDirectoryForTest (presetScratchDir().getChildFile ("presets"));
    int written = 0, failed = 0;
    const auto t0 = Clock::now();
    for (const auto& st : allStates())
    {
        bd::plugin::ui::setMotionReducedForTest (false);   // motion is forced on, except for the one reduced frame
        Session s;
        if (! openSession (s, 1280, 896, st.standalone))
            return 2;
        if (! st.setup (s))
        {
            std::fprintf (stderr, "state %s: setup failed\n", st.name.c_str());
            ++failed;
            continue;
        }
        for (const auto& sz : *st.sizes)
        {
            s.ed->setSize (sz.w, sz.h);
            const auto img = s.ed->createComponentSnapshot (s.ed->getLocalBounds(), true, sz.s);
            const auto name = st.name + "-" + std::to_string (sz.w) + "x" + std::to_string (sz.h) + "@"
                              + std::to_string (static_cast<int> (sz.s));
            if (writePng (img, outDir.getChildFile (juce::String (name) + ".png")))
                ++written;
            else
            {
                std::fprintf (stderr, "cannot write %s.png\n", name.c_str());
                ++failed;
            }
        }
        if (st.name == "dust" || st.name == "dust-reduced")
            std::printf ("%-14s dust particles at the shot: %d\n", st.name.c_str(), s.ed->fxLayer().dustCount());
        if (st.after)
            st.after (s);
        s.ed->testHooks().releaseIcon();
    }
    bd::plugin::ui::setMotionReducedForTest (std::nullopt);
    Editor::setPresetDirectoryForTest ({});
    presetScratchDir().deleteRecursively();
    std::printf ("snap: %d PNG written, %d failed, %.1f s, %s\n", written, failed, msSince (t0) / 1000.0,
                outDir.getFullPathName().toRawUTF8());
    return failed == 0 ? 0 : 1;
}

// ====================================================================================================================
// bench
// ====================================================================================================================

struct Stat
{
    double best = 0, median = 0, max = 0;
    int n = 0;
};

Stat statOf (std::vector<double> v)
{
    Stat s;
    if (v.empty())
        return s;
    std::sort (v.begin(), v.end());
    s.n = static_cast<int> (v.size());
    s.best = v.front();
    s.median = v[v.size() / 2];
    s.max = v.back();
    return s;
}

juce::var statVar (const Stat& s)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("best_ms", s.best);
    o->setProperty ("median_ms", s.median);
    o->setProperty ("max_ms", s.max);
    o->setProperty ("n", s.n);
    return juce::var (o);
}

// One repaint of `clip` (editor coordinates, logical px) into the image, the way the peer paints a dirty rectangle.
double paintClip (Editor& ed, juce::Image& img, float scale, std::optional<juce::Rectangle<int>> clip)
{
    const auto t0 = Clock::now();
    {
        juce::Graphics g (img);
        g.addTransform (juce::AffineTransform::scale (scale));
        if (clip.has_value())
            g.reduceClipRegion (*clip);
        ed.paintEntireComponent (g, true);
    }
    return msSince (t0);
}

juce::Image makeImage (int w, int h, float scale)
{
    return juce::Image (juce::Image::ARGB, juce::roundToInt (static_cast<float> (w) * scale),
                        juce::roundToInt (static_cast<float> (h) * scale), true, juce::NativeImageType());
}

juce::Rectangle<int> inEditor (Editor& ed, juce::Component& c, juce::Rectangle<int> local)
{
    return ed.getLocalArea (&c, local).getIntersection (ed.getLocalBounds());
}

juce::MouseEvent mouseEvent (juce::Component& c, juce::Point<float> pos, juce::Point<float> down, bool dragged)
{
    const auto t = juce::Time::getCurrentTime();
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), pos,
                             juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c,
                             &c, t, down, t, 1, dragged);
}

struct Partial
{
    std::string name;
    Stat cost;            // tick (or event) + paint of the dirty rectangle
    int rectW = 0, rectH = 0;
    int extra = -1;       // dust particles for the dust frame
    double target = 0;
    std::string note;
};

struct ConfigResult
{
    std::string label;
    int w = 0, h = 0;
    float s = 1;
    double openMs = 0, coldMs = 0, closeMs = 0;
    Stat warm;
    std::size_t cacheBytes = 0, cacheAfterClose = 0;
    std::vector<Partial> partials;
};

// The dirty-rectangle frames at 1280x896 (the targets are for @2). Each one: Animator frame by hand + the paint of what the
// frame invalidates, 12 frames.
void measurePartials (Session& s, juce::Image& img, float scale, std::vector<Partial>& out)
{
    auto& ed = *s.ed;
    auto& anim = ed.animator();
    constexpr int kFrames = 12;

    std::vector<double> w;   // the new waves of MIX
    {
        auto& mx = ed.mixStrip();
        for (int i = 0; i < 6; ++i)
        {
            pump (400);   // the worker is idle again (the warm range of the last change)
            s.proc->pollParams();
            const auto old = s.proc->waveView();
            const auto oldGen = old != nullptr ? old->generation : 0;
            const auto a = Clock::now();
            mx.nudge (MixStrip::body, 1.7);   // a level the cache has not seen: a real render
            bool changed = false;
            while (msSince (a) < 3000.0)
            {
                s.proc->pollParams();
                const auto v = s.proc->waveView();
                if (v != old || (v != nullptr && v->generation != oldGen))
                {
                    changed = true;
                    break;
                }
                pump (1);
            }
            if (changed)
            {
                ed.settleViewsForTest (5000);
                w.push_back (msSince (a));
            }
        }

    }
    // One icon: the rectangle of the DIRT icon plus the glow margin.
    {
        const auto r = ed.iconBounds (Setting::dirt).expanded (24);
        std::vector<double> t;
        for (int i = 0; i < kFrames + 3; ++i)
            t.push_back (paintClip (ed, img, scale, r));
        t.erase (t.begin(), t.begin() + 3);   // the first paints bake the icon glow
        out.push_back ({ "icon hover rect", statOf (t), r.getWidth(), r.getHeight(), -1, 1.0,
                         "paint of the icon rectangle with its glow (hover state itself not driven)" });
    }

    // Playhead: Blown Cone, a held note in progress.
    {
        loadAndSettle (s, "Blown Cone");
        ed.testHooks().playAt (100.0);
        std::vector<double> t;
        juce::Rectangle<int> last;
        for (int i = 0; i < kFrames; ++i)
        {
            const auto a = Clock::now();
            anim.tickForTest (kFrameMs);
            const double tick = msSince (a);
            juce::Rectangle<int> u;
            for (const auto& r : ed.stageView().playRepaintsForTest())
                u = u.isEmpty() ? r : u.getUnion (r);
            if (u.isEmpty())
                u = { 0, 0, 40, ed.stageView().getHeight() };
            last = inEditor (ed, ed.stageView(), u);
            t.push_back (tick + paintClip (ed, img, scale, last));
        }
        out.push_back ({ "playhead frame", statOf (t), last.getWidth(), last.getHeight(), -1, 2.0, "" });
    }

    // Dust: the most particles over a few moments of a dirty kick with the dirt at 100 %.
    {
        setPlain (*s.proc, "dirtAmount", 100.0);
        settleView (*s.proc);
        runOut (ed);
        double bestMs = 100.0;
        int bestCount = -1;
        for (double ms : { 60.0, 100.0, 140.0, 180.0, 230.0 })
        {
            ed.testHooks().playAt (ms);
            if (ed.fxLayer().dustCount() > bestCount)
            {
                bestCount = ed.fxLayer().dustCount();
                bestMs = ms;
            }
        }
        ed.testHooks().playAt (bestMs);
        const int startCount = ed.fxLayer().dustCount();
        std::vector<double> t;
        juce::Rectangle<int> last;
        for (int i = 0; i < kFrames; ++i)
        {
            const auto a = Clock::now();
            anim.tickForTest (kFrameMs);
            const double tick = msSince (a);
            auto b = ed.fxLayer().dustBoundsForTest();
            if (b.isEmpty())
                continue;
            last = inEditor (ed, ed.fxLayer(), b);
            t.push_back (tick + paintClip (ed, img, scale, last));
        }
        out.push_back ({ "dust frame", statOf (t), last.getWidth(), last.getHeight(), startCount, 4.0,
                         "dirt 100 %, Blown Cone, " + std::to_string (static_cast<int> (bestMs)) + " ms after the hit" });
    }

    // Shake: Concrete, right after the hit. The shake moves the wave blit, so the stage rectangle is repainted.
    {
        loadAndSettle (s, "Concrete");
        ed.testHooks().playAt (15.0);
        const auto r = inEditor (ed, ed.stageView(), ed.stageView().getLocalBounds()).expanded (8);
        std::vector<double> t;
        for (int i = 0; i < kFrames; ++i)
        {
            const auto a = Clock::now();
            anim.tickForTest (kFrameMs);
            const double tick = msSince (a);
            t.push_back (tick + paintClip (ed, img, scale, r));
        }
        out.push_back ({ "shake frame", statOf (t), r.getWidth(), r.getHeight(), -1, 4.0,
                         "whole stage rectangle (the wave blit moves)" });
    }

    // Shake + sparks together: Blown Cone with the dirt at 100 %, soon after the hit; the whole stage rectangle (1240x394)
    // is repainted (the shake moves the wave blit, the sparks fly over it). The W13-A frame of PLAN C15 (<= 4 ms @2).
    {
        loadAndSettle (s, "Blown Cone");
        setPlain (*s.proc, "dirtAmount", 100.0);
        settleAll (s);
        int sparks = -1;
        double at = 30.0;
        for (double ms : { 30.0, 60.0, 100.0 })   // the moment with the most sparks while the shake still runs
        {
            ed.testHooks().playAt (ms);
            if (ed.fxLayer().dustCount() > sparks)
            {
                sparks = ed.fxLayer().dustCount();
                at = ms;
            }
        }
        ed.testHooks().playAt (at);
        const auto r = inEditor (ed, ed.stageView(), ed.stageView().getLocalBounds());
        std::vector<double> t;
        for (int i = 0; i < kFrames; ++i)
        {
            const auto a = Clock::now();
            anim.tickForTest (kFrameMs);
            const double tick = msSince (a);
            t.push_back (tick + paintClip (ed, img, scale, r));
        }
        out.push_back ({ "shake+sparks frame", statOf (t), r.getWidth(), r.getHeight(), sparks, 4.0,
                         "Blown Cone, dirt 100 %, " + std::to_string (static_cast<int> (at)) + " ms after the hit, the stage rectangle (the wave blit moves, sparks over it)" });
    }

    // Dot drag: a real press and drag on an extra amp dot (index 2); curves are plain strokes (live), the readout plate shows.
    {
        loadAndSettle (s, "Knock");
        runOut (ed);
        addExtraDot (s);
        auto& se = ed.stageEditor();
        const auto spec = s.proc->curves();
        if (spec.amp.size() >= 4)
        {
            const auto& g = ed.stageView().geom();
            const auto& d = spec.amp[2];
            const juce::Point<float> at (static_cast<float> (g.xOf (d.t)), static_cast<float> (g.yOfG (d.v)));
            const auto r = inEditor (ed, se, se.getLocalBounds());
            se.mouseDown (mouseEvent (se, at, at, false));
            std::vector<double> t;
            for (int i = 0; i < kFrames + 2; ++i)
            {
                const juce::Point<float> to = at + juce::Point<float> (static_cast<float> ((i % 2 == 0 ? 1 : -1) * (3 + i)),
                                                                        static_cast<float> (i % 3));
                const auto a = Clock::now();
                se.mouseDrag (mouseEvent (se, to, at, true));
                anim.tickForTest (kFrameMs);
                const double ev = msSince (a);
                t.push_back (ev + paintClip (ed, img, scale, r));
            }
            t.erase (t.begin(), t.begin() + 2);
            se.mouseUp (mouseEvent (se, at, at, true));
            out.push_back ({ "dot drag frame", statOf (t), r.getWidth(), r.getHeight(), -1, 4.0,
                             "extra amp dot: mouse event + animator frame + paint of the whole stage (upper bound of the dirty rects)" });
        }
    }

    // Release point drag: the same method on an extra point of the release slope (the plate with its readout shows).
    {
        loadAndSettle (s, "Knock");
        runOut (ed);
        addReleasePoint (s);
        auto& se = ed.stageEditor();
        juce::Point<float> at;
        if (findHandle (s, StageView::Kind::relPoint, 0, at))
        {
            const auto r = inEditor (ed, se, se.getLocalBounds());
            se.mouseDown (mouseEvent (se, at, at, false));
            std::vector<double> t;
            for (int i = 0; i < kFrames + 2; ++i)
            {
                const juce::Point<float> to = at + juce::Point<float> (static_cast<float> ((i % 2 == 0 ? 1 : -1) * (3 + i)),
                                                                        static_cast<float> (i % 3));
                const auto a = Clock::now();
                se.mouseDrag (mouseEvent (se, to, at, true));
                anim.tickForTest (kFrameMs);
                const double ev = msSince (a);
                t.push_back (ev + paintClip (ed, img, scale, r));
            }
            t.erase (t.begin(), t.begin() + 2);
            se.mouseUp (mouseEvent (se, at, at, true));
            out.push_back ({ "release point drag frame", statOf (t), r.getWidth(), r.getHeight(), -1, 4.0,
                             "extra release point: mouse event + animator frame + paint of the whole stage (upper bound of the dirty rects)" });
        }
    }

    // MIX lane drag: press on the body lane, move up and down; one frame = mouse event + animator frame + paint of the lane.
    {
        loadAndSettle (s, "Start 808");
        auto& mx = ed.mixStrip();
        const auto wr = MixStrip::waveRect (MixStrip::body);
        const juce::Point<float> at = wr.getCentre().toFloat();
        const auto lane = inEditor (ed, mx, MixStrip::laneRect (MixStrip::body));
        mx.press (at);
        std::vector<double> t;
        for (int i = 0; i < kFrames + 2; ++i)
        {
            const juce::Point<float> to = at + juce::Point<float> (0.0f, static_cast<float> ((i % 2 == 0 ? -1 : 1) * (4 + 2 * i)));
            const auto a = Clock::now();
            mx.drag (to, false);
            anim.tickForTest (kFrameMs);
            const double ev = msSince (a);
            t.push_back (ev + paintClip (ed, img, scale, lane));
        }
        t.erase (t.begin(), t.begin() + 2);
        mx.release (at);
        out.push_back ({ "mix lane drag frame", statOf (t), lane.getWidth(), lane.getHeight(), -1, 1.0,
                         "body lane: drag + animator frame + paint of the lane rectangle" });

        out.push_back ({ "mix new wave", statOf (w), 0, 0, -1, 120.0,
                         "level step (1.7 dB, a take the cache has not seen) to the new root view + stems; measured at the start on the default sound" });
    }

    // Move of R: the release of the view again on the worker (bd::withRelease, no render).
    {
        loadAndSettle (s, "Start 808");
        const auto view = s.proc->waveView();
        if (view != nullptr)
        {
            std::vector<double> t;
            for (int i = 0; i < 9; ++i)
            {
                const auto a = Clock::now();
                const auto nv = bd::withRelease (*view, 60.0 + 40.0 * i, -0.3 + 0.05 * i);
                const double ms = msSince (a);
                if (nv != nullptr)
                    t.push_back (ms);
            }
            out.push_back ({ "R release rebuild", statOf (t), 0, 0, -1, 5.0, "bd::withRelease on the root view (the played again)" });
        }
    }
}

double wavViewBuildMs (std::string& note)
{
    // The same take the core test uses: 3000 ms, dirt, stereo (wide on), root note only.
    const std::string text =
        "{\"version\":2,\"pitch\":[{\"t\":0,\"f\":98,\"c\":-0.5},{\"t\":70,\"f\":49,\"c\":-0.3},{\"t\":2900,\"f\":43.65,\"c\":0.25}],"
        "\"amp\":[{\"t\":0,\"g\":1,\"c\":0},{\"t\":300,\"g\":0.92,\"c\":-0.15},{\"t\":1700,\"g\":0.5,\"c\":-0.25},{\"t\":3000,\"g\":0,\"c\":0}],"
        "\"length\":3000,\"sub\":{\"on\":true,\"db\":-3,\"octave\":0},\"dirt\":{\"amount\":0.6,\"character\":\"torn\"},"
        "\"master\":{\"wide\":{\"amount\":1,\"xover\":300}}}";
    std::string err;
    auto v = bd::json::parse (text, err);
    if (! err.empty())
    {
        note = "json parse failed: " + err;
        return -1.0;
    }
    const bd::SoundSpec spec = bd::fromJson (v);
    auto pm = bd::buildPreMaster (spec, 0);
    auto take = bd::finishTake (pm, spec.master);
    if (take == nullptr)
    {
        note = "render failed";
        return -1.0;
    }
    double best = 1e9;
    for (int k = 0; k < 5; ++k)
    {
        const auto a = Clock::now();
        const auto wv = bd::makeWaveView (*take, pm, spec);
        best = std::min (best, msSince (a));
        if (wv == nullptr)
            return -1.0;
    }
    note = "call of makeWaveView on a 3000 ms dirty stereo take (the worker adds the render itself, not counted), best of 5";
    return best;
}

std::string fmt (double v, int dec = 2)
{
    char b[64];
    std::snprintf (b, sizeof b, "%.*f", dec, v);
    return b;
}

std::string mb (std::size_t bytes)
{
    return fmt (static_cast<double> (bytes) / (1024.0 * 1024.0), 1);
}

int runBench (const juce::File& outFile)
{
    Editor::setPresetDirectoryForTest (presetScratchDir().getChildFile ("presets"));
    bd::plugin::ui::setMotionReducedForTest (false);
    std::vector<std::string> misses;
    auto miss = [&] (const std::string& what, double got, double target, const std::string& unit, const std::string& cause) {
        misses.push_back (what + ": " + fmt (got) + " " + unit + " > target " + fmt (target) + " " + unit + (cause.empty() ? "" : " (" + cause + ")"));
    };

    auto proc = makeProcessor();
    if (! waitFirstView (*proc))
    {
        std::fprintf (stderr, "error: the root WaveView did not arrive in 10 s\n");
        return 2;
    }

    // The first editor of the process (fonts, typefaces and glow tables not yet built), reported on its own. Then it is
    // thrown away: the configs below measure the open of an editor in a process that has already shown one.
    double firstOpenMs = 0;
    {
        const auto a = Clock::now();
        auto* raw = proc->createEditorAndMakeActive();
        EditorPtr ed (dynamic_cast<Editor*> (raw));
        if (ed == nullptr)
        {
            std::fprintf (stderr, "error: no editor\n");
            return 2;
        }
        ed->setSize (1120, 784);
        auto img = makeImage (1120, 784, 1.0f);
        paintClip (*ed, img, 1.0f, std::nullopt);
        firstOpenMs = msSince (a);
    }
    pump (50);

    // Idle: 3 s of simulated frames of an open editor with nothing moving.
    int idleFrames = -1;
    bool idleRunning = true;
    {
        Session s;
        s.proc = makeProcessor();
        if (! waitFirstView (*s.proc))
            return 2;
        s.ed.reset (dynamic_cast<Editor*> (s.proc->createEditorAndMakeActive()));
        s.ed->setSize (1280, 896);
        s.ed->animator().setManualClock (true);
        s.proc->pollUiForTest();
        pump (50);
        runOut (*s.ed);
        auto img = makeImage (1280, 896, 1.0f);
        paintClip (*s.ed, img, 1.0f, std::nullopt);
        runOut (*s.ed);
        auto& anim = s.ed->animator();
        const int before = anim.framesForTest();
        for (int i = 0; i < 180; ++i)   // 3 s at 60 Hz
        {
            anim.tickForTest (kFrameMs);
            pump (1);
        }
        idleFrames = anim.framesForTest() - before;
        idleRunning = anim.running();
    }

    struct Cfg { int w, h; float s; };
    const Cfg cfgs[] = { { 1280, 896, 1.0f }, { 1280, 896, 2.0f }, { 2560, 1792, 1.0f }, { 2560, 1792, 2.0f } };
    std::vector<ConfigResult> results;

    for (const auto& c : cfgs)
    {
        ConfigResult r;
        r.w = c.w;
        r.h = c.h;
        r.s = c.s;
        r.label = std::to_string (c.w) + "x" + std::to_string (c.h) + "@" + std::to_string (static_cast<int> (c.s));
        std::printf ("bench %s ...\n", r.label.c_str());
        std::fflush (stdout);

        auto img = makeImage (c.w, c.h, c.s);   // allocated outside the timings
        EditorPtr ed;
        {
            const auto a = Clock::now();
            ed.reset (dynamic_cast<Editor*> (proc->createEditorAndMakeActive()));
            if (ed == nullptr)
                return 2;
            ed->setSize (c.w, c.h);
            ed->animator().setManualClock (true);
            r.coldMs = paintClip (*ed, img, c.s, std::nullopt);
            r.openMs = msSince (a);
        }
        proc->pollUiForTest();
        pump (30);
        runOut (*ed);

        std::vector<double> warm;
        for (int i = 0; i < 6; ++i)
        {
            const double t = paintClip (*ed, img, c.s, std::nullopt);
            if (i > 0)   // paint 0 after the settle can still fill a cache
                warm.push_back (t);
        }
        r.warm = statOf (warm);
        r.cacheBytes = bd::plugin::ui::cacheBytes();

        if (c.w == 1280)
        {
            Session s;
            s.proc = std::move (proc);
            s.ed = std::move (ed);
            measurePartials (s, img, c.s, r.partials);
            proc = std::move (s.proc);
            ed = std::move (s.ed);
            // measurePartials changed the sound: back to a plain default instance for the next config
        }

        {
            const auto a = Clock::now();
            ed.reset();
            r.closeMs = msSince (a);
        }
        pump (30);
        r.cacheAfterClose = bd::plugin::ui::cacheBytes();
        results.push_back (r);

        // the processor goes back to the default sound for the next config
        proc = makeProcessor();
        if (! waitFirstView (*proc))
            return 2;
    }

    std::string wvNote;
    const double wvMs = wavViewBuildMs (wvNote);

    // ---- targets (PLAN 6)
    if (idleFrames != 0 || idleRunning)
        misses.push_back ("idle: " + std::to_string (idleFrames) + " frames in 3 s simulated, running " + (idleRunning ? "yes" : "no") + " > target 0");
    for (const auto& r : results)
    {
        if (r.label == "1280x896@2")
        {
            if (r.warm.best > 8.0)
                miss ("full repaint warm " + r.label, r.warm.best, 8.0, "ms (best)", "");
            for (const auto& p : r.partials)
                if (p.target > 0 && p.cost.best > p.target)
                    miss (p.name + " " + r.label, p.cost.best, p.target, "ms (best)", p.note);
        }
        if ((r.label == "1280x896@2" || r.label == "2560x1792@1") && static_cast<double> (r.cacheBytes) > 40.0 * 1024 * 1024)
            miss ("cache memory " + r.label, static_cast<double> (r.cacheBytes) / (1024.0 * 1024.0), 40.0, "MB", "");
        if (r.cacheAfterClose != 0)
            misses.push_back ("cache after close " + r.label + ": " + std::to_string (r.cacheAfterClose) + " bytes > target 0");
        if (r.openMs > 150.0)
            miss ("editor open " + r.label, r.openMs, 150.0, "ms", "");
        if (r.closeMs > 20.0)
            miss ("editor close " + r.label, r.closeMs, 20.0, "ms", "");
    }
    if (wvMs > 5.0)
        miss ("makeWaveView 3000 ms", wvMs, 5.0, "ms", "");

    // ---- table
    std::printf ("\n== badoom_ui_tool bench (%s build) ==\n",
#ifdef NDEBUG
                 "Release"
#else
                 "NOT Release"
#endif
    );
    std::printf ("first editor of the process (construct + resize + first paint at 1120x784@1): %s ms\n", fmt (firstOpenMs, 1).c_str());
    std::printf ("idle: %d frames in 3 s simulated (target 0)\n\n", idleFrames);
    std::printf ("%-12s | %9s %9s %9s | %9s | %8s | %9s %9s | %12s\n", "size", "warm best", "warm med", "warm max", "cold ms",
                 "cacheMB", "open ms", "close ms", "after close");
    for (const auto& r : results)
        std::printf ("%-12s | %9s %9s %9s | %9s | %8s | %9s %9s | %12zu\n", r.label.c_str(), fmt (r.warm.best).c_str(),
                     fmt (r.warm.median).c_str(), fmt (r.warm.max).c_str(), fmt (r.coldMs).c_str(), mb (r.cacheBytes).c_str(),
                     fmt (r.openMs, 1).c_str(), fmt (r.closeMs, 1).c_str(), r.cacheAfterClose);
    std::printf ("\n%-12s %-17s | %9s %9s %9s | %9s | %-11s | %s\n", "size", "partial", "best", "median", "max", "target", "rect", "note");
    for (const auto& r : results)
        for (const auto& p : r.partials)
            std::printf ("%-12s %-17s | %9s %9s %9s | %9s | %-11s | %s%s\n", r.label.c_str(), p.name.c_str(),
                         fmt (p.cost.best).c_str(), fmt (p.cost.median).c_str(), fmt (p.cost.max).c_str(),
                         p.target > 0 ? ("<= " + fmt (p.target, 0)).c_str() : "-",
                         (std::to_string (p.rectW) + "x" + std::to_string (p.rectH)).c_str(),
                         p.extra >= 0 ? ("particles " + std::to_string (p.extra) + "; ").c_str() : "", p.note.c_str());
    std::printf ("\nmakeWaveView 3000 ms: %s ms (target <= 5)  [%s]\n", fmt (wvMs).c_str(), wvNote.c_str());
    std::printf ("\nmisses vs targets: %s\n", misses.empty() ? "none" : "");
    for (const auto& m : misses)
        std::printf ("  - %s\n", m.c_str());

    // ---- json
    auto* root = new juce::DynamicObject();
#ifdef NDEBUG
    root->setProperty ("release_build", true);
#else
    root->setProperty ("release_build", false);
#endif
    root->setProperty ("first_editor_open_ms", firstOpenMs);
    root->setProperty ("idle_frames_3s", idleFrames);
    root->setProperty ("wave_view_build_ms", wvMs);
    root->setProperty ("wave_view_note", juce::String (wvNote));
    juce::Array<juce::var> cfgArr;
    for (const auto& r : results)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("size", juce::String (r.label));
        o->setProperty ("full_repaint_warm", statVar (r.warm));
        o->setProperty ("full_repaint_cold_ms", r.coldMs);
        o->setProperty ("cache_bytes", static_cast<juce::int64> (r.cacheBytes));
        o->setProperty ("cache_bytes_after_close", static_cast<juce::int64> (r.cacheAfterClose));
        o->setProperty ("editor_open_ms", r.openMs);
        o->setProperty ("editor_close_ms", r.closeMs);
        juce::Array<juce::var> parts;
        for (const auto& p : r.partials)
        {
            auto* po = new juce::DynamicObject();
            po->setProperty ("name", juce::String (p.name));
            po->setProperty ("cost", statVar (p.cost));
            po->setProperty ("rect", juce::String (std::to_string (p.rectW) + "x" + std::to_string (p.rectH)));
            if (p.extra >= 0)
                po->setProperty ("particles", p.extra);
            po->setProperty ("target_ms", p.target);
            po->setProperty ("note", juce::String (p.note));
            parts.add (juce::var (po));
        }
        o->setProperty ("partial", juce::var (parts));
        cfgArr.add (juce::var (o));
    }
    root->setProperty ("configs", juce::var (cfgArr));
    juce::Array<juce::var> missArr;
    for (const auto& m : misses)
        missArr.add (juce::String (m));
    root->setProperty ("misses", juce::var (missArr));
    outFile.getParentDirectory().createDirectory();
    outFile.replaceWithText (juce::JSON::toString (juce::var (root)));

    bd::plugin::ui::setMotionReducedForTest (std::nullopt);
    Editor::setPresetDirectoryForTest ({});
    presetScratchDir().deleteRecursively();
    std::printf ("\nbench json: %s\n", outFile.getFullPathName().toRawUTF8());
    return 0;
}

// The app icon: a kick drawn as the stage draws its wave (the wave colour, the neon glow), red on a black rounded square.
// Logical 256 x 256 drawn at scale 4 (1024 px PNG); the lines are thicker than on the stage so the small sizes still read.
int runIcon (const juce::File& file)
{
    using namespace bd::plugin::ui;
    constexpr float kScale = 4.0f, kSide = 256.0f;
    const juce::Rectangle<float> box (25.0f, 25.0f, 206.0f, 206.0f);   // the macOS icon grid: 824 of 1024, centred
    constexpr float kCorner = 46.0f;

    juce::Path wave;
    const float x0 = box.getX() + 18.0f, x1 = box.getRight() - 18.0f, cy = box.getCentreY(), amp = 80.0f;
    constexpr int kSteps = 1600;
    double phase = 0.0;
    for (int i = 0; i <= kSteps; ++i)
    {
        const double u = static_cast<double> (i) / kSteps;   // 0..1 across the icon
        const double f = 6.0 + 16.0 * std::exp (-u / 0.09);   // cycles per width: the pitch falls as a kick does
        if (i > 0)
            phase += 2.0 * juce::MathConstants<double>::pi * f / kSteps;
        const double att = std::min (1.0, u / 0.006);
        const double body = 0.35 + 0.65 * std::exp (-u / 0.2);
        const double fade = u < 0.62 ? 1.0 : 0.5 * (1.0 + std::cos (juce::MathConstants<double>::pi * (u - 0.62) / 0.38));
        const double y = std::sin (phase) * att * body * fade;
        const auto pt = juce::Point<float> (x0 + static_cast<float> (u) * (x1 - x0), cy - static_cast<float> (y) * amp);
        if (i == 0)
            wave.startNewSubPath (pt);
        else
            wave.lineTo (pt);
    }

    constexpr GlowRecipe kIconWave { { { { 30.0f, 7.0f, 0.3f, 0.0f }, { 12.0f, 3.4f, 0.65f, 0.0f }, { 3.0f, 1.9f, 1.0f, 0.18f } } }, 3 };
    const auto glow = GlowCache::bake (wave, colourOf (Hue::wave), kIconWave, kScale);

    const int side = static_cast<int> (kSide * kScale);
    juce::Image img (juce::Image::ARGB, side, side, true);
    {
        juce::Graphics g (img);
        juce::Path shape;
        shape.addRoundedRectangle (box.getX() * kScale, box.getY() * kScale, box.getWidth() * kScale, box.getHeight() * kScale,
                                   kCorner * kScale);
        g.setColour (juce::Colours::black);
        g.fillPath (shape);
        g.reduceClipRegion (shape);
        g.drawImageAt (glow.image, glow.origin.x, glow.origin.y);
        g.setColour (juce::Colour (0xff262626));   // the panel hairline, so the black square shows on a black dock
        g.strokePath (shape, juce::PathStrokeType (2.0f * kScale));
    }
    if (! writePng (img, file))
    {
        std::fprintf (stderr, "icon: cannot write %s\n", file.getFullPathName().toRawUTF8());
        return 1;
    }
    std::printf ("icon: %s\n", file.getFullPathName().toRawUTF8());
    return 0;
}

} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    const juce::String cmd = argc > 1 ? juce::String (argv[1]) : juce::String();
    juce::String out;
    for (int i = 2; i + 1 < argc; ++i)
        if (juce::String (argv[i]) == "--out")
            out = argv[i + 1];

    if ((cmd != "snap" && cmd != "bench" && cmd != "icon") || out.isEmpty())
    {
        std::fprintf (stderr, "usage: badoom_ui_tool snap --out DIR | bench --out FILE.json | icon --out FILE.png\n");
        return 64;
    }
    const auto path = juce::File::getCurrentWorkingDirectory().getChildFile (out);
    if (cmd == "icon")
        return runIcon (path);
    return cmd == "snap" ? runSnap (path) : runBench (path);
}
