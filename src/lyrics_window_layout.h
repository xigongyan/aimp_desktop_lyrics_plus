#pragma once

#include "lyrics_window.h"

#include <array>

namespace lyrics_render {

struct SplitFragment {
    float x, y, rotation;
};

struct SplitPlacement {
    float cut;
    float angle;
    bool fit_angle;
    std::array<SplitFragment, 2> fragments;
};

struct LinePlacement {
    float opacity = 1.0f;
    float y = 0.0f;
    float scale = 1.0f;
    float bloom = 0.0f;
    bool preview = false;
    float x = 0.0f;
    bool emit_embers = false;
    std::optional<SplitPlacement> split;
};

struct LyricBlockLayout {
    int line;
    LinePlacement placement;
    D2D1_RECT_F original;
    std::optional<D2D1_RECT_F> translation;
    float original_width;
    int64_t elapsed_ms;
    float duration_ms;
    const RevealEffect* reveal;
    bool reverse_style;
};

struct LyricFrameLayout {
    std::array<LyricBlockLayout, 3> blocks{};
    size_t count = 0;
    const DisplayEffect* display = nullptr;
    float fade_elapsed_ms = 0;
    float script_progress = 0;
    float dpi_scale = 1;
    bool timed_highlight = false;
};

} // namespace lyrics_render
