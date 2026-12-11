// The GLIDE panel (ref-page/synth-fine.html, "S:NNN" = its line; S:1839-1858, 1255-1290, 128-131, 202-204, FINE-CONCEPT 3): the
// picture of two notes and the slide between them, the row ms | sync with the tempo of the host (read only: 'bpm N'), the
// three modes off / legato / always and the line that explains the one under the mouse.
// Host parameters (ParamBinding): glideMode, glideMs, glideSync, glideNote, playStyle (read only: trigger plays one-shots, so
// the panel is dim and says so). The page counts the 13 note values from short to long (GNOTES, S:1260); the parameter
// stores them in the order of core/voice/glide_sync.h: the panel maps between the two. Message thread only.
#pragma once

#include <memory>

#include <juce_gui_basics/juce_gui_basics.h>

#include "plugin/ui/Gesture.h"
#include "plugin/ui/ModeRow.h"
#include "plugin/ui/Panel.h"
#include "plugin/ui/PanelDirt.h"
#include "plugin/ui/PicCanvas.h"
#include "plugin/ui/UiContext.h"

namespace bd::plugin::ui
{

class PanelGlide final : public Panel
{
public:
    static constexpr int kPicW = 284, kPicH = 130, kRowH = 30, kBlurbH = 14;
    static constexpr int kContentW = kPicW, kContentH = 8 + kPicH + 8 + kRowH + 12 + kRowH + 8 + kBlurbH;
    static constexpr int kNotes = 13, kLastNote = kNotes - 1;   // GN (S:1261)
    static constexpr int kMsMax = 1000, kMsDef = 90;            // GLIDE_MAX, GLIDE_DEF (S:1261, 843)
    enum Mode { mOff = 0, mLegato = 1, mAlways = 2 };
    enum Handle { hG = 0 };

    // The picture (S:1840 GG).
    struct Geom
    {
        static constexpr float x0 = 64, span = 196, yl = 82, yh = 30, ax = 108;
    };

    explicit PanelGlide (UiContext&);
    ~PanelGlide() override;

    juce::String readout() const override;

    // The tempo of the host (the editor feeds it from the host; 120 until it does). Sanitized to 10..1000 like the engine.
    void setHostBpm (double bpm);
    double hostBpm() const noexcept { return bpm_; }

    // What the panel shows now (derived from the host parameters).
    int mode() const;                    // Mode
    bool sync() const;
    bool trigger() const;                // play style = trigger: no glide
    int noteIndex() const;               // the page order, 0 (1/16T) .. 12 (1 bar)
    int glideMs() const;                 // the ms parameter as set
    int shownMs() const;                 // what the readout says: the ms, or the note value at the host tempo (S:1263)
    juce::String noteLabel() const;      // '1/16'
    juce::String blurbShown() const;
    juce::String bpmText() const;        // 'bpm 120'

    // The note order: page index (short to long) <-> the parameter index. Pure.
    static int paramNoteOfPage (int pageIndex) noexcept;
    static int pageNoteOfParam (int paramIndex) noexcept;
    static juce::String pageNoteLabel (int pageIndex);
    static double pageNoteMs (int pageIndex, double bpm);   // S:1261 noteMs

    ChoiceGrid& modes() noexcept { return modes_; }
    ModeRow& timeRow() noexcept { return time_; }
    PicCanvas& canvas() noexcept { return pic_; }

    void paintContent (juce::Graphics&, juce::Rectangle<int>) override;
    void layoutContent (juce::Rectangle<int>) override;

private:
    void onParam();
    void setMode (int m);
    void setGlide (double ms);
    void setNote (double pageIndex);
    void setSync (bool on);
    void glideSet (double v);            // S:1283: v < 0 = off, else the axis position 0..1
    std::vector<PicHandle> makeHandles();
    void paintPicture (juce::Graphics&, PicCanvas&);
    float nodeX() const;                 // S:1841 ggNow
    juce::Rectangle<int> blurbRect() const;
    juce::Rectangle<int> bpmRect() const;

    UiContext& ctx_;
    ParamBinding mode_, ms_, sync_, note_, style_;
    ModeRow time_;
    ChoiceGrid modes_;
    PicCanvas pic_;
    ParamTouch gesture_;
    GlowCache glow_ { 8 };
    double bpm_ = 120.0;
    int lastOn_ = mLegato;               // S:1257 lastOn
    int hoverMode_ = -1;
    double dragX_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PanelGlide)
};

} // namespace bd::plugin::ui
