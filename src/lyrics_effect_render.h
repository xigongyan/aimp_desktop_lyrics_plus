#pragma once

#include "effect_draw_script.h"
#include "lyrics_window.h"

namespace lyrics_render {

float ResolveSplitAngle(float angle, bool fit, float cut, const D2D1_RECT_F& ink);

void DrawEffectScript(ID2D1Factory* factory, ID2D1RenderTarget* target,
                      ID2D1SolidColorBrush* brush, const std::wstring& script,
                      const D2D1_RECT_F& bounds, const EffectDrawFrame& frame, float scale,
                      unsigned& remaining_scripts);

void DrawScriptedParticles(ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, const EmberEffect& effect,
                const D2D1_RECT_F& text_rect, float text_width, uint32_t seed,
                float duration, float elapsed, float dpi_scale);

struct LyricBlockLayout;
struct LyricFrameLayout;

void DrawLineTransitionEffect(ID2D1Factory* factory, ID2D1RenderTarget* target,
                              ID2D1SolidColorBrush* brush, const LyricFrameLayout& frame,
                              const LyricBlockLayout& block, unsigned& script_budget,
                              const D2D1_RECT_F* ink = nullptr);

} // namespace lyrics_render
