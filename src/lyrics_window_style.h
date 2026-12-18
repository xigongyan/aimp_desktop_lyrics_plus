#pragma once

#include "lyrics_window.h"

namespace lyrics_render {

struct RenderFont {
    std::wstring family;
    DWRITE_FONT_WEIGHT weight;
    DWRITE_FONT_STYLE style;
    DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL;
};

} // namespace lyrics_render
