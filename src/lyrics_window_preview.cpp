#include "lyrics_window.h"

#include "lyrics_window_playback.h"
#include "lyrics_render_internal.h"

namespace {

constexpr UINT_PTR kPreviewTimer = 0x4C50;
constexpr UINT kPreviewTickMs = 80;

} // namespace

void LyricsWindow::StartPreview(int duration_ms) {
    if (!m_embedded_preview || !m_hwnd || duration_ms <= 0) return;
    m_preview_duration_ms = duration_ms;
    m_preview_epoch = lyrics_render::AnimationTimeMs();
    m_preview_position_ms = 0;
    SetPosition(0, true);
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
