#pragma once

// Text of the stage that StageView and StageEditor both print (part3:166-167). One copy instead of two.
//
// What is NOT here, and why (tests/plugin/test_ui_stage_text.cpp compares the old copies on a grid):
//  - fms: StageView::fms rounds with the printf of juce::String (t, 1), StageEditor::fms rounds t * 10 with std::round first. They
//    print different text from 0 ms (0.25 ms: '0.2' and '0.3'; 9.96 ms: '10.0 ms' and '10 ms'), so each keeps its own.
//  - rnd / lvl (CurveEdit.cpp: jsRound, StageEditor.cpp: std::round): the same for t >= 0 and a level in 0..1, but a negative
//    half rounds the other way (rnd -2.5) and lvl gives -0 for one and +0 for the other; kept apart.

#include <cmath>
#include <string>

namespace bd::plugin::ui
{

// A level 0..1 as a percent: '35%' (llround, half away from zero).
inline std::string pctText (double g) { return std::to_string (static_cast<long long> (std::llround (g * 100.0))) + "%"; }

}  // namespace bd::plugin::ui
