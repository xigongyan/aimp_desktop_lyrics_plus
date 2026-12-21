#include "lyrics_window.h"

#include "lyrics_window_playback.h"
#include "lyrics_render_internal.h"
#include "lyrics_glyph_render.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr UINT_PTR kPreviewTimer = 0x4C50;
constexpr UINT kPreviewTickMs = 80;

} // namespace

void LyricsWindow::UpdatePreviewFit() {
    m_preview_fit_scale = 1.0f;
    RECT viewport{};
    if (!m_fmt_current || !m_dw_factory || !GetClientRect(m_hwnd, &viewport) ||
        viewport.right <= 0 || viewport.bottom <= 0) return;
    float width = 0.0f;
    for (const auto& line : m_lyrics.lines)
        width = (std::max)(width, lyrics_render::MeasureTextWidth(m_dw_factory, m_fmt_current, line.text));
    const float row = RowHeight(m_fmt_current);
    const auto& mode = m_display_effect;
    const float scale = mode.relay ? 1.0f : std::max({1.0f, mode.out_scale, mode.in_scale});
    const float glow = m_theme.glow_enabled ? static_cast<float>(
        (std::max)(m_theme.base_glow.radius, m_theme.played_glow.radius)) : 0.0f;
    const float padding = (8.0f + glow + (std::max)(mode.out_bloom, mode.in_bloom)) * m_dpi_scale;
    float x = (std::max)(std::abs(mode.out_x), std::abs(mode.in_x));
    float y = (std::max)(std::abs(mode.out_y), std::abs(mode.in_y));
    if (mode.split) {
        const auto& split = *mode.split;
        x = std::max({x, std::abs(split.upper_x), std::abs(split.lower_x)});
        y = std::max({y, std::abs(split.upper_y), std::abs(split.lower_y)});
    }
    x *= m_dpi_scale;
    y *= m_dpi_scale;
    const float required_width = width * scale + 2.0f * (padding + x);
    const float required_height = row * scale * (mode.relay ? 2.0f : 1.0f) + 2.0f * (padding + y);
    m_preview_fit_scale = std::min({1.0f, viewport.right / (std::max)(1.0f, required_width),
                                    viewport.bottom / (std::max)(1.0f, required_height)});
}

void LyricsWindow::StartPreview(int duration_ms) {
    if (!m_embedded_preview || !m_hwnd || duration_ms <= 0) return;
    m_preview_duration_ms = duration_ms;
    m_preview_epoch = lyrics_render::AnimationTimeMs();
    m_preview_position_ms = 0;
    SetPosition(0, true);
    UpdatePreviewFit();
    Show();
    if (IsVisible()) SetTimer(m_hwnd, kPreviewTimer, kPreviewTickMs, nullptr);
}

LRESULT LyricsWindow::HandlePreviewMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_DESTROY:
        KillTimer(hwnd, kPreviewTimer);
        StopAnimTimer();
        m_hwnd = nullptr;
        return 0;
    case WM_SIZE:
        if (m_preview_duration_ms) {
            UpdatePreviewFit();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(hwnd, &paint);
        EndPaint(hwnd, &paint);
        if (IsVisible() && m_preview_duration_ms) {
            SetTimer(hwnd, kPreviewTimer, kPreviewTickMs, nullptr);
            Render();
        }
        return 0;
    }
    case WM_SHOWWINDOW:
        if (!wp) {
            KillTimer(hwnd, kPreviewTimer);
            StopAnimTimer();
        } else {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    case WM_TIMER:
        if (wp == kPreviewTimer) {
            if (!IsVisible() || !m_preview_duration_ms) {
                KillTimer(hwnd, kPreviewTimer);
                StopAnimTimer();
                return 0;
            }
            const auto elapsed = lyrics_render::AnimationTimeMs() - m_preview_epoch;
            const int position = static_cast<int>(elapsed % m_preview_duration_ms);
            SetPosition(position, position < m_preview_position_ms);
            m_preview_position_ms = position;
            return 0;
        }
        if (wp == kAnimTimerId) return HandleMessage(msg, wp, lp);
        break;
    default:
        // The renderer's normal glyph-animation timer posts this private message.
        if (msg == lyrics_render::kAnimationFrameMessage) return HandleMessage(msg, wp, lp);
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
