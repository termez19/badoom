// What the audio thread last played, for the editor (playhead, dust, shake). B2-A fills it from atomics written in
// processBlock; the editor parts read copies. Declared only here: nobody redeclares it.
#pragma once

#include <cstdint>

namespace bd::plugin
{

struct PlayInfo { std::uint32_t hits = 0; double hitMs = 0, upMs = 0; bool held = false, sounding = false; int semi = 0; };

} // namespace bd::plugin
