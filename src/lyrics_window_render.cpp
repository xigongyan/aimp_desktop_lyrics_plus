#include "lyrics_window_render.h"

#include "lyrics_effect_render.h"
#include "lyrics_glyph_render.h"
#include "lyrics_window_graphics.h"
#include "lyrics_window_layout.h"
#include "lyrics_render_internal.h"

#include <algorithm>
#include <cmath>
#include <wrl/client.h>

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
                             float line_duration, float bloom, const RevealEffect& reveal, bool reverse_style,
                             bool emit_glyph_effects) {
        const bool show_progress = frame.timed_highlight && words;
        m_fill_brush->SetColor(m_theme.text_current);
        ID2D1Brush* fill = m_grad_cur ? static_cast<ID2D1Brush*>(m_grad_cur) : m_fill_brush;
        const bool dim_base = show_progress && !(frame.display->split && frame.display->split->full_opacity);
        fill->SetOpacity(opacity * (dim_base ? 0.65f : 1.0f));

        auto outline = m_theme.outline;
        if (dim_base) outline.a *= 0.65f;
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
                           reveal, draw_script_budget, reverse_style, emit_glyph_effects);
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
        const auto fit = D2D1::Matrix3x2F::Scale(m_embedded_preview ? m_preview_fit_scale : 1.0f,
                                                m_embedded_preview ? m_preview_fit_scale : 1.0f, center);
        const auto block_transform = transform * fit * previous;
        target->SetTransform(block_transform);

        const bool split_effect = frame.display->split && (placement.split || placement.emit_embers);
        const auto original_ink = split_effect
            ? lyrics_render::MeasureTextInk(m_text_layouts, m_dw_factory, m_fmt_current, line.text, block.original)
            : block.original;
        const auto draw_row = [&](const std::wstring& text, IDWriteTextFormat* font, const D2D1_RECT_F& rect,
                                  const std::vector<LyricWord>& words, D2D1_RECT_F ink) {
            if (placement.opacity <= 0.0f) return;
            const auto draw = [&](float opacity, bool emit_glyph_effects) {
                draw_outlined(text, font, rect, opacity, live ? &words : nullptr,
                              block.elapsed_ms, block.duration_ms, placement.bloom,
                              *block.reveal, block.reverse_style, emit_glyph_effects);
            };
            if (!placement.split) {
                draw(placement.opacity, true);
                return;
            }

            if (!m_split_layer && FAILED(target->CreateLayer(nullptr, &m_split_layer))) {
                draw(placement.opacity, false);
                return;
            }
            const auto& split = *placement.split;
            const float cut = ink.top + (ink.bottom - ink.top) * split.cut;
            const float padding = 2.0f * (placement.bloom + static_cast<float>(Scaled(4 +
                (m_theme.glow_enabled ? std::max(m_theme.base_glow.radius, m_theme.played_glow.radius) : 0))));
            const D2D1_RECT_F masks[] = {
                D2D1::RectF(ink.left - padding, ink.top - padding, ink.right + padding, cut),
                D2D1::RectF(ink.left - padding, cut, ink.right + padding, ink.bottom + padding)
            };
            const auto pivot = D2D1::Point2F((ink.left + ink.right) * 0.5f, cut);
            const float angle = lyrics_render::ResolveSplitAngle(split.angle, split.fit_angle, split.cut, ink);
            const auto mask_transform = D2D1::Matrix3x2F::Rotation(angle, pivot);
            const auto layer_bounds = D2D1::RectF(masks[0].left, masks[0].top, masks[1].right, masks[1].bottom);
            const float extent = layer_bounds.right - layer_bounds.left + layer_bounds.bottom - layer_bounds.top;
            std::array<Microsoft::WRL::ComPtr<ID2D1RectangleGeometry>, 2> geometry;
            for (size_t half = 0; half < geometry.size(); ++half) {
                const auto mask = split.angle == 0.0f ? masks[half] : D2D1::RectF(
                    pivot.x - extent, half == 0 ? cut - extent : cut,
                    pivot.x + extent, half == 0 ? cut : cut + extent);
                if (FAILED(m_d2d_factory->CreateRectangleGeometry(mask, geometry[half].GetAddressOf()))) {
                    draw(placement.opacity, false);
                    return;
                }
            }
            for (size_t half = 0; half < geometry.size(); ++half) {
                const auto& fragment = split.fragments[half];
                const float size = split.fit_angle && font
                    ? std::clamp(font->GetFontSize() / (40.8f * frame.dpi_scale), 0.55f, 1.7f) : 1.0f;
                const float dy = split.fit_angle
                    ? std::clamp(fragment.y * size, -0.42f * h, 0.42f * h) : fragment.y;
                const auto motion = D2D1::Matrix3x2F::Rotation(fragment.rotation, pivot) *
                                    D2D1::Matrix3x2F::Translation(fragment.x * size, dy);
                target->SetTransform(motion * block_transform);
                // The mask follows the fragment in local text coordinates,
                // so a rotation cannot turn the cut into an axis-aligned box.
                target->PushLayer(D2D1::LayerParameters(split.angle == 0.0f ? masks[half] : layer_bounds,
                                  geometry[half].Get(), D2D1_ANTIALIAS_MODE_ALIASED, mask_transform, placement.opacity),
                                  m_split_layer);
                draw(1.0f, false);
                target->PopLayer();
            }
            target->SetTransform(block_transform);
        };

        draw_row(line.text, m_fmt_current, block.original, line.words, original_ink);
        if (placement.emit_embers)
            DrawLineTransitionEffect(m_d2d_factory, target, m_effect_brush, frame, block, draw_script_budget,
                                     split_effect ? &original_ink : nullptr);
        if (block.translation) {
            const auto translation_ink = placement.split
                ? lyrics_render::MeasureTextInk(m_text_layouts, m_dw_factory, m_fmt_normal,
                                               line.translation, *block.translation)
                : *block.translation;
            draw_row(line.translation, m_fmt_normal, *block.translation, line.translation_words, translation_ink);
        }
        target->SetTransform(previous_transform);
    }

    // Do not leak transition opacity into the next frame's background fills.
    m_brush->SetOpacity(1.0f);
    m_fill_brush->SetOpacity(1.0f);
    if (m_grad_cur) m_grad_cur->SetOpacity(1.0f);
    if (m_grad_next) m_grad_next->SetOpacity(1.0f);

    if (PresentFrame({target, wr, w, h})) Render();
}
