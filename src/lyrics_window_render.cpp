#include "lyrics_window_render.h"

#include "lyrics_effect_render.h"
#include "lyrics_glyph_render.h"
#include "lyrics_window_graphics.h"
#include "lyrics_window_layout.h"
#include "lyrics_render_internal.h"

#include <algorithm>
#include <cmath>

using lyrics_render::DrawLineTransitionEffect;
using lyrics_render::DrawTextAsGeometry;
using lyrics_render::GlyphGlow;
using lyrics_render::RenderLock;

void LyricsWindow::Render() {
    RenderLock lock(m_render_cs);
    if (m_dock_hidden) return;
    ID2D1RenderTarget* target = RenderTarget();
    if (!target || !m_hwnd) return;

    RECT cr, wr;
    GetClientRect(m_hwnd, &cr);
    GetWindowRect(m_hwnd, &wr);
    int w = cr.right - cr.left;
    int h = cr.bottom - cr.top;
    if (w <= 0 || h <= 0) return;
    if (w != m_buffer_size.cx || h != m_buffer_size.cy) {
        if (!ResizeBuffer(w, h)) return;
        target = RenderTarget();
        if (!target) return;
    }
    m_pan_active = m_pan_w_cur > w || (m_show_translation && m_pan_w_norm > w);

    target->BeginDraw();
    target->Clear(D2D1::ColorF(0, 0, 0, 0));

    // Keep the window draggable when the background is disabled.
    m_brush->SetOpacity(1.0f);
    m_brush->SetColor(D2D1::ColorF(0, 0, 0, 0.005f));
    target->FillRectangle(D2D1::RectF(0, 0, (float)w, (float)h), m_brush);
    if (m_docked || m_theme.background_enabled) {
        auto background = m_theme.background;
        if (m_docked) background.a = std::max(background.a, 0.60f);
        m_brush->SetColor(background);
        target->FillRectangle(D2D1::RectF(0, 0, (float)w, (float)h), m_brush);
    }

    const auto frame = BuildFrameLayout(w, h);

    unsigned draw_script_budget = lyrics_render::kFrameDrawScriptBudget;
    auto draw_outlined = [&](const std::wstring& text, IDWriteTextFormat* fmt,
                             const D2D1_RECT_F& rc, float opacity,
                             const std::vector<LyricWord>* words, int64_t elapsed_ms,
                             float line_duration, float bloom, const RevealEffect& reveal, bool reverse_style) {
        const bool show_progress = frame.timed_highlight && words;
        m_fill_brush->SetColor(m_theme.text_current);
        ID2D1Brush* fill = m_grad_cur ? static_cast<ID2D1Brush*>(m_grad_cur) : m_fill_brush;
        fill->SetOpacity(opacity * (show_progress ? 0.65f : 1.0f));

        auto outline = m_theme.outline;
        if (show_progress) outline.a *= 0.65f;
        m_brush->SetColor(outline);
        m_brush->SetOpacity(opacity);

        auto* highlight_gradient = show_progress ? m_grad_next : nullptr;
        ID2D1Brush* highlight = highlight_gradient;
        if (show_progress && !highlight && m_effect_brush) {
            m_effect_brush->SetColor(m_theme.text_next);
            highlight = m_effect_brush;
        }
        if (highlight) highlight->SetOpacity(opacity);
        const auto render_glow = [&](const LyricGlow& glow) {
            return GlyphGlow{m_theme.glow_enabled ? glow.color : std::nullopt,
                (m_theme.glow_enabled ? static_cast<float>(Scaled(glow.radius)) : 0.0f) + bloom};
        };
        DrawTextAsGeometry(m_text_layouts, m_glyph_outlines, m_dw_factory, m_d2d_factory, target, text, fmt, rc,
                           m_brush, fill, 2.0f * static_cast<float>(Scaled(1)), m_round_stroke,
                           highlight, m_grad_cur, highlight_gradient, words,
                           elapsed_ms, line_duration, m_theme.outline_next,
                           render_glow(m_theme.base_glow), render_glow(m_theme.played_glow),
                           reveal, draw_script_budget, reverse_style);
    };

    const auto center = D2D1::Point2F(w * 0.5f, h * 0.5f);
    for (size_t i = 0; i < frame.count; ++i) {
        const auto& block = frame.blocks[i];
        const auto& placement = block.placement;
        const auto& line = m_lyrics.lines[block.line];
        const bool live = !placement.preview;
        D2D1_MATRIX_3X2_F previous_transform;
        target->GetTransform(&previous_transform);
        const auto transform = D2D1::Matrix3x2F::Scale(placement.scale, placement.scale, center) *
                               D2D1::Matrix3x2F::Translation(placement.x, placement.y);
        const auto& previous = *D2D1::Matrix3x2F::ReinterpretBaseType(&previous_transform);
        if (m_embedded_preview && m_preview_fit_scale < 1.0f) {
            const auto fit = D2D1::Matrix3x2F::Scale(m_preview_fit_scale, m_preview_fit_scale, center);
            target->SetTransform(transform * fit * previous);
        } else {
            target->SetTransform(transform * previous);
        }
        draw_outlined(line.text, m_fmt_current, block.original, placement.opacity,
                      live ? &line.words : nullptr, block.elapsed_ms, block.duration_ms,
                      placement.bloom, *block.reveal, block.reverse_style);
        if (placement.emit_embers)
            DrawLineTransitionEffect(m_d2d_factory, target, m_effect_brush, frame, block, draw_script_budget);
        if (block.translation)
            draw_outlined(line.translation, m_fmt_normal, *block.translation, placement.opacity,
                          live ? &line.translation_words : nullptr, block.elapsed_ms, block.duration_ms,
                          placement.bloom, *block.reveal, block.reverse_style);
        target->SetTransform(previous_transform);
    }

    // Do not leak transition opacity into the next frame's background fills.
    m_brush->SetOpacity(1.0f);
    m_fill_brush->SetOpacity(1.0f);
    if (m_grad_cur) m_grad_cur->SetOpacity(1.0f);
    if (m_grad_next) m_grad_next->SetOpacity(1.0f);

    if (PresentFrame({target, wr, w, h})) Render();
}
