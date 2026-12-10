// The macOS "reduce motion" switch (System Settings > Accessibility > Display), read through CFPreferences
// (com.apple.universalaccess, reduceMotion) at most once per second. Other systems: false. Any thread.
// The effects that move for their own sake (dust, shake, eases) check it and stay still when it is on (PLAN 3.5).
#pragma once

#include <optional>

namespace bd::plugin::ui
{

bool motionReduced() noexcept;

// Tests and the tool: a fixed answer instead of the system one; std::nullopt gives the system back.
void setMotionReducedForTest (std::optional<bool> forced) noexcept;

// How many times the system was asked since the start (tests: the once-per-second cache).
int motionPrefsReadsForTest() noexcept;

} // namespace bd::plugin::ui
