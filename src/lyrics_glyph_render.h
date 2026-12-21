#pragma once

#include "lyrics_window.h"

namespace lyrics_render {

struct GlyphGlow {
    std::optional<D2D1_COLOR_F> color;
    float radius;
};

float MeasureTextWidth(IDWriteFactory* dw, IDWriteTextFormat* fmt,
                              const std::wstring& text);

D2D1_RECT_F MeasureTextInk(TextLayoutCache& layouts, IDWriteFactory* factory, IDWriteTextFormat* format,
                          const std::wstring& text, const D2D1_RECT_F& rect);

HRESULT DrawTextAsGeometry(TextLayoutCache& layouts, GlyphOutlineCache& outlines,
                           IDWriteFactory* dwrite, ID2D1Factory* d2d,
                           ID2D1RenderTarget* target,
                           const std::wstring& text, IDWriteTextFormat* format,
                           const D2D1_RECT_F& rect, ID2D1SolidColorBrush* outline,
                           ID2D1Brush* fill, float stroke_width, ID2D1StrokeStyle* stroke_style,
                           ID2D1Brush* highlight, ID2D1LinearGradientBrush* fill_gradient,
                           ID2D1LinearGradientBrush* highlight_gradient,
                           const std::vector<LyricWord>* words, int64_t elapsed_ms,
                           float line_duration, D2D1_COLOR_F played_outline,
                           const GlyphGlow& base_glow, const GlyphGlow& played_glow,
                           const RevealEffect& reveal_style, unsigned& draw_script_budget, bool reverse_style,
                           bool emit_glyph_effects = true);

} // namespace lyrics_render
