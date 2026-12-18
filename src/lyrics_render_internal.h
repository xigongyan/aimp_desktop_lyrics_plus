#pragma once

#include "lyrics_window.h"

namespace lyrics_render {

// RAII guard: serializes rendering/state access between AIMP's callback
// thread and the window's animation-timer thread.
class RenderLock {
    CRITICAL_SECTION& cs;
public:
    explicit RenderLock(CRITICAL_SECTION& c) : cs(c) { EnterCriticalSection(&cs); }
    ~RenderLock() { LeaveCriticalSection(&cs); }
};

} // namespace lyrics_render
