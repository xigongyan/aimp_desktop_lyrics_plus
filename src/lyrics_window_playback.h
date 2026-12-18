#pragma once

#include "lyrics_window.h"

namespace lyrics_render {

using AnimationClock = std::chrono::steady_clock;
inline constexpr auto kAnimationFramePeriod = std::chrono::nanoseconds(1'000'000'000 / 60);
inline constexpr UINT kAnimationFrameMessage = WM_APP + 1;

ULONGLONG AnimationTimeMs();

} // namespace lyrics_render
