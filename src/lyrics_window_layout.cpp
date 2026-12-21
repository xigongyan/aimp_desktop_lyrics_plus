#include "lyrics_window_layout.h"

#include "lyrics_glyph_render.h"

#include <algorithm>

using lyrics_render::LinePlacement;
using lyrics_render::LyricFrameLayout;
using lyrics_render::MeasureTextWidth;
using lyrics_render::SplitPlacement;

namespace {

float IntervalProgress(float elapsed, int start, int end) {
    return std::clamp((elapsed - start) / (end - start), 0.0f, 1.0f);
}

LinePlacement SplitOutgoing(const DisplayEffect& mode, float elapsed, float dpi) {
    const auto& split = *mode.split;
    const float fade = IntervalProgress(elapsed, split.fade_start_ms, split.fade_end_ms);
    LinePlacement outgoing{1.0f - fade * fade};
    outgoing.emit_embers = mode.embers.has_value() || !mode.draw_script.empty();
    if (elapsed > split.split_ms && elapsed < split.fade_end_ms) {
        const float separate = IntervalProgress(elapsed, split.split_ms, split.separate_ms);
        const float fly = IntervalProgress(elapsed, split.separate_ms, split.fade_end_ms);
        float travel = 0.15f * separate + 0.85f * fly * fly;
        float drop = 0.0f;
        if (split.impact_motion) {
            const float airborne = IntervalProgress(elapsed, split.split_ms, split.fade_end_ms);
            const float impulse = 1.0f - separate;
            travel = 0.38f * (1.0f - impulse * impulse * impulse) + 0.62f * airborne;
            drop = 18.0f * airborne * airborne * dpi;
        }
        const float distance = travel * dpi;
        outgoing.split = SplitPlacement{split.cut, split.angle, split.fit_angle, {{
            {split.upper_x * distance, split.upper_y * distance + drop, split.upper_rotation * travel},
            {split.lower_x * distance, split.lower_y * distance + drop, split.lower_rotation * travel}
        }}};
    }
    return outgoing;
}

} // namespace

LyricFrameLayout LyricsWindow::BuildFrameLayout(int w, int h) const {
    LyricFrameLayout frame;
    const auto& mode = m_display_effect;
    frame.display = &mode;
    frame.fade_elapsed_ms = static_cast<float>(m_line_fade_elapsed_ms);
    if (mode.duration_ms > 0)
        frame.script_progress = std::clamp(frame.fade_elapsed_ms / mode.duration_ms, 0.0f, 1.0f);
    frame.dpi_scale = m_dpi_scale;
    frame.timed_highlight = m_theme.highlight_enabled && m_lyrics.timed_lines > 0;
    const bool relay = mode.relay;
    const auto add_block = [&](int active_line, const LinePlacement& placement) {
        if (placement.opacity <= 0.0f && !placement.emit_embers) return;
        if (active_line < 0 || static_cast<size_t>(active_line) >= m_lyrics.lines.size()) return;
        const float layout_width = w / placement.scale;
        const float left = (w - layout_width) * 0.5f;
        const float right = left + layout_width;
        const bool live = !placement.preview;
        const int total = static_cast<int>(m_lyrics.lines.size());
        const int cur = active_line;
        const bool is_live_block = cur == m_current_line;
        const auto& active = m_lyrics.lines[cur];
        const int64_t elapsed_ms = static_cast<int64_t>(m_anim_ms) +
                                   m_lyrics.offset_ms - active.time_ms;
        const float pan_w_cur = is_live_block
            ? m_pan_w_cur
            : MeasureTextWidth(m_dw_factory, m_fmt_current, active.text);
        const float pan_w_norm = is_live_block
            ? m_pan_w_norm
            : MeasureTextWidth(m_dw_factory, m_fmt_normal, active.translation);
        const int next_t = cur + 1 < total ? m_lyrics.lines[cur + 1].time_ms : 0;
        const float raw_duration = (float)(next_t > active.time_ms
            ? next_t - active.time_ms : 4000);
        const float pan_duration = is_live_block
            ? m_pan_duration : (std::max)(800.0f, raw_duration);

        // Horizontal pan for lines wider than the window: the text moves from
        // left-aligned to right-aligned across the line's display duration.
        auto pan_offset = [&](float text_w) -> float {
            const float d = text_w - layout_width;
            if (d <= 0.0f || m_embedded_preview) return 0.0f;
            // Lines whose display gap exceeds 3 s hold still for 0.5 s at
            // both ends, then scroll across the remaining time.
            float dur  = pan_duration;
            float hold = dur > 3000.0f ? 500.0f : 0.0f;
            float t    = live ? static_cast<float>(elapsed_ms) : 0.0f;
            float progress;
            if (t <= hold)
                progress = 0.0f;
            else if (t >= dur - hold)
                progress = 1.0f;
            else if (dur > 2.0f * hold)
                progress = (t - hold) / (dur - 2.0f * hold);
            else
                progress = 0.0f;
            progress = (std::max)(0.0f, (std::min)(1.0f, progress));
            return d * 0.5f - progress * d;
        };

        const auto mark = active.has_timestamp ? m_sections.find(active.time_ms) : m_sections.end();
        const bool reverse_style = mark != m_sections.end() && mark->second.reverse_style;
        const auto* reveal = &m_reveal_effect;
        if (mark != m_sections.end() && !mark->second.reveal_effect.empty()) {
            if (const auto* override_reveal = m_effects.FindReveal(mark->second.reveal_effect))
                reveal = override_reveal;
        }
        auto& block = frame.blocks[frame.count++];
        block = {cur, placement, {}, std::nullopt, pan_w_cur, elapsed_ms, raw_duration,
                 reveal, reverse_style};
        if (m_show_translation) {
            // Bilingual mode: always render the current unit as "original +
            // translation" (one row each) and ignore the single/double-line
            // option. Lines without a translation render as a single row.
            const auto& line = m_lyrics.lines[cur];
            const float lh_cur = RowHeight(m_fmt_current);
            const float lh_norm = RowHeight(m_fmt_normal);
            float block_h = lh_cur + (line.translation.empty() ? 0.0f : lh_norm);
            float y = ((float)h - block_h) * 0.5f;

            D2D1_RECT_F rc = { left, y, right, y + lh_cur };
            const float ox_cur = pan_offset(pan_w_cur);
            rc.left += ox_cur;
            rc.right += ox_cur;
            block.original = rc;
            y += lh_cur;

            if (!line.translation.empty()) {
                D2D1_RECT_F trc = { left, y, right, y + lh_norm };
                const float ox_norm = pan_offset(pan_w_norm);
                trc.left += ox_norm;
                trc.right += ox_norm;
                block.translation = trc;
            }
        } else {
            const float line_h = RowHeight(m_fmt_current);
            const float y = (h - line_h) * 0.5f;
            const float ox = pan_offset(pan_w_cur);
            block.original = {left + ox, y, right + ox, y + line_h};
        }
    };

    if (m_current_line >= 0 && !m_lyrics.lines.empty()) {
        const bool transitioning = m_line_fade_active && m_line_fade_from != kNoFadeLine;
        const float time = transitioning
            ? std::clamp(static_cast<float>(m_line_fade_elapsed_ms) / LineFadeDurationMs(), 0.0f, 1.0f)
            : 1.0f;
        const float eased = mode.smooth ? time * time * (3.0f - 2.0f * time) : time;
        const float progress = transitioning ? mode.script.Evaluate(time, eased) : 1.0f;
        const float remaining = 1.0f - progress;

        if (relay) {
            const float slot = h * RelaySlot();
            const float main_y = -slot * 0.5f;
            const float max_block_height = RowHeight(m_fmt_current) +
                (m_show_translation ? RowHeight(m_fmt_normal) : 0.0f);
            const float scale = (std::min)(1.0f, slot / max_block_height);
            const float preview_scale = mode.preview_scale;
            const float preview_opacity = mode.preview_opacity;
            if (transitioning) {
                LinePlacement outgoing{remaining, main_y - slot * progress, scale};
                outgoing.emit_embers = mode.embers.has_value() || !mode.draw_script.empty();
                add_block(m_line_fade_from, outgoing);
            }
            add_block(m_current_line, {preview_opacity + (1.0f - preview_opacity) * progress,
                main_y + slot * remaining, scale * (preview_scale + (1.0f - preview_scale) * progress)});
            add_block(m_current_line + 1, {preview_opacity * progress,
                main_y + slot * (1.0f + remaining), scale * preview_scale, 0.0f, true});
        } else if (!transitioning) {
            add_block(m_current_line, {});
        } else if (mode.split) {
            add_block(m_line_fade_from, SplitOutgoing(mode, frame.fade_elapsed_ms, m_dpi_scale));
            const int incoming_ms = mode.split->incoming_ms >= 0 ? mode.split->incoming_ms : mode.split->fade_end_ms;
            const float u = IntervalProgress(frame.fade_elapsed_ms, incoming_ms, mode.duration_ms);
            const float p = mode.smooth ? u * u * (3.0f - 2.0f * u) : u;
            const float r = 1.0f - p;
            LinePlacement incoming{p};
            incoming.preview = p < 1.0f;
            incoming.x = mode.in_x * m_dpi_scale * r;
            incoming.y = mode.in_y * m_dpi_scale * r;
            incoming.scale = 1.0f + (mode.in_scale - 1.0f) * r;
            incoming.bloom = mode.in_bloom * m_dpi_scale * 4.0f * p * r;
            add_block(m_current_line, incoming);
        } else {
            LinePlacement outgoing{remaining};
            LinePlacement incoming{progress};
            const float bloom = 4.0f * progress * remaining;
            outgoing.x = mode.out_x * m_dpi_scale * progress;
            outgoing.y = mode.out_y * m_dpi_scale * progress;
            outgoing.scale = 1.0f + (mode.out_scale - 1.0f) * progress;
            outgoing.bloom = mode.out_bloom * m_dpi_scale * bloom;
            outgoing.emit_embers = mode.embers.has_value() || !mode.draw_script.empty();
            incoming.x = mode.in_x * m_dpi_scale * remaining;
            incoming.y = mode.in_y * m_dpi_scale * remaining;
            incoming.scale = 1.0f + (mode.in_scale - 1.0f) * remaining;
            incoming.bloom = mode.in_bloom * m_dpi_scale * bloom;
            add_block(m_line_fade_from, outgoing);
            add_block(m_current_line, incoming);
        }
    }

    return frame;
}
