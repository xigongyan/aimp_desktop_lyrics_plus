#pragma once

#include "lyrics_window.h"

namespace lyrics_render {

struct FrameSurface {
    ID2D1RenderTarget* target;
    RECT window_rect;
    int width;
    int height;
};

} // namespace lyrics_render
