#include "lyrics_window.h"

#include "lyrics_window_playback.h"
#include "lyrics_render_internal.h"

#include <algorithm>
#include <cmath>
#include <mmsystem.h>
#include <windowsx.h>

#pragma comment(lib, "msimg32.lib")   // AlphaBlend
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "winmm.lib")

using lyrics_render::AnimationClock;
using lyrics_render::AnimationTimeMs;
using lyrics_render::kAnimationFrameMessage;
using lyrics_render::kAnimationFramePeriod;
using lyrics_render::RenderLock;

namespace {

constexpr UINT kDockFrameMessage = WM_APP + 2;
constexpr int kMinimumDockWidth = 280;

void CALLBACK PostDockFrame(UINT timer, UINT, DWORD_PTR window, DWORD_PTR, DWORD_PTR) {
    PostMessageW(reinterpret_cast<HWND>(window), kDockFrameMessage, timer, 0);
}

} // namespace

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

LyricsWindow::LyricsWindow() {
    InitializeCriticalSection(&m_render_cs);
}

LyricsWindow::~LyricsWindow() {
    Close();
    DeleteCriticalSection(&m_render_cs);
}

static const wchar_t* kClassName = L"AimpLyricOverlayWindow";

bool LyricsWindow::Create(int width, int height) {
    return CreateWindowHost(width, height, nullptr);
}

bool LyricsWindow::CreatePreview(HWND parent) {
    RECT bounds{};
    if (!parent || !GetClientRect(parent, &bounds)) return false;
    return CreateWindowHost((std::max)(1L, bounds.right), (std::max)(1L, bounds.bottom), parent);
}

bool LyricsWindow::CreateWindowHost(int width, int height, HWND preview_parent) {
    if (m_hwnd) return true;
    m_embedded_preview = preview_parent != nullptr;
    m_width  = width;
    m_height = height;

    HDC screen = GetDC(nullptr);
    m_dpi_scale = (float)GetDeviceCaps(screen, LOGPIXELSX) / 96.0f;
    ReleaseDC(nullptr, screen);

    HINSTANCE inst = GetModuleHandle(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = inst;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    if (m_embedded_preview) {
        m_hwnd = CreateWindowExW(0, kClassName, L"", WS_CHILD,
                                 0, 0, width, height, preview_parent, nullptr, inst, this);
        if (m_hwnd && InitD2D()) return true;
        Close();
        return false;
    }

    m_hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE |
            (m_locked ? WS_EX_TRANSPARENT : 0),
        kClassName, L"AIMP Desktop Lyrics Plus",
        WS_POPUP,
        CW_USEDEFAULT, CW_USEDEFAULT, width, height,
        nullptr, nullptr, inst, this);

    if (!m_hwnd) return false;
    ::SetWindowTextW(m_hwnd, L"AIMP Desktop Lyrics Plus");

    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    ::SetWindowPos(m_hwnd, nullptr,
                   (sw - width) / 2, sh - height - 80,
                   0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    return InitD2D();
}

void LyricsWindow::Show() {
    RenderLock lock(m_render_cs);
    if (!m_hwnd || m_docked) return;
    m_floating_visible = true;
    ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
    if (m_playing && m_line_fade_active) {
        m_line_fade_tick = AnimationTimeMs();
        StartAnimTimer();
    }
    Render();
    if (OnVisibilityChanged) OnVisibilityChanged();
}

void LyricsWindow::Hide() {
    RenderLock lock(m_render_cs);
    if (!m_hwnd || m_docked) return;
    m_floating_visible = false;
    ShowWindow(m_hwnd, SW_HIDE);
    StopAnimTimer();
    if (OnVisibilityChanged) OnVisibilityChanged();
}

void LyricsWindow::Close() {
    RenderLock lock(m_render_cs);
    if (m_hwnd) {
        StopDockFrames();
        StopAnimTimer();
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    DiscardD2D();
}

// ---------------------------------------------------------------------------
// Position
// ---------------------------------------------------------------------------

void LyricsWindow::MoveTo(int x, int y) {
    if (m_hwnd) {
        ::SetWindowPos(m_hwnd, nullptr, x, y, 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

bool LyricsWindow::GetPos(int& x, int& y) const {
    RECT r = m_floating_rect;
    if (!m_docked && !GetWindowRect(m_hwnd, &r)) return false;
    x = r.left; y = r.top;
    return true;
}

void LyricsWindow::SetDocked(bool docked) {
    RenderLock lock(m_render_cs);
    if (!m_hwnd || docked == m_docked) return;
    if (docked && !GetWindowRect(m_hwnd, &m_floating_rect)) return;
    m_docked = docked;
    if (docked) {
        if (m_dragging) ReleaseCapture();
        ScheduleDockFrame();
        if (m_dw_factory) CreateFonts();
        UpdateDock();
        Render();
    } else {
        StopDockFrames();
        m_dock_hidden = false;
        if (m_dw_factory) CreateFonts();
        const auto& rect = m_floating_rect;
        SetWindowPos(m_hwnd, nullptr, rect.left, rect.top, rect.right - rect.left,
                     rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(m_hwnd, m_floating_visible ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (m_floating_visible) {
            Render();
            StartAnimTimer();
        } else {
            StopAnimTimer();
        }
    }
    if (OnVisibilityChanged) OnVisibilityChanged();
}

void LyricsWindow::SetDockFontSize(int size) {
    RenderLock lock(m_render_cs);
    size = std::clamp(size, 12, 72);
    if (m_dock_font_size == size) return;
    m_dock_font_size = size;
    if (m_docked && m_dw_factory) {
        CreateFonts();
        UpdateDock();
        Render();
    }
}

void LyricsWindow::ScheduleDockFrame() {
    if (!m_hwnd || !m_docked || m_dock_timer) return;

    const auto now = AnimationClock::now();
    if (m_next_dock_frame == AnimationClock::time_point{}) {
        m_next_dock_frame = now + kAnimationFramePeriod;
    } else if (m_next_dock_frame <= now) {
        m_next_dock_frame += kAnimationFramePeriod *
            (1 + (now - m_next_dock_frame) / kAnimationFramePeriod);
    }
    const auto delay = std::chrono::ceil<std::chrono::milliseconds>(m_next_dock_frame - now);
    m_dock_timer = timeSetEvent(static_cast<UINT>(delay.count()), 1, PostDockFrame,
        reinterpret_cast<DWORD_PTR>(m_hwnd), TIME_ONESHOT | TIME_KILL_SYNCHRONOUS);
    if (!m_dock_timer) {
        m_dock_timer = SetTimer(m_hwnd, kDockTimerId, 16, nullptr);
        m_dock_timer_fallback = m_dock_timer != 0;
    }
}

void LyricsWindow::StopDockFrames() {
    if (m_dock_timer_fallback)
        KillTimer(m_hwnd, m_dock_timer);
    else if (m_dock_timer)
        timeKillEvent(static_cast<UINT>(m_dock_timer));
    m_dock_timer = 0;
    m_dock_timer_fallback = false;
    m_next_dock_frame = {};
}

void LyricsWindow::UpdateDock() {
    RenderLock lock(m_render_cs);
    if (!m_docked || !m_hwnd) return;
    const HWND host = OnDockHost ? OnDockHost() : nullptr;
    RECT bounds{};
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!host || !IsWindowVisible(host) || IsIconic(host) ||
        !GetWindowRect(host, &bounds) ||
        !GetMonitorInfoW(MonitorFromWindow(host, MONITOR_DEFAULTTONEAREST), &monitor)) {
        if (!m_dock_hidden) {
            m_dock_hidden = true;
            ShowWindow(m_hwnd, SW_HIDE);
            StopAnimTimer();
        }
        return;
    }

    const auto& work = monitor.rcWork;
    const LONG width = std::clamp(bounds.right - bounds.left, 1L, work.right - work.left);
    const bool fits = width >= Scaled(kMinimumDockWidth);
    float block_height = RowHeight(m_fmt_current) + Scaled(10);
    if (m_show_translation) block_height += RowHeight(m_fmt_normal);
    if (m_display_effect.relay) block_height /= RelaySlot();
    const LONG height = std::clamp(static_cast<LONG>(std::ceil(block_height)),
                                   1L, work.bottom - work.top);
    const LONG left = std::clamp(bounds.left, work.left, work.right - width);
    const LONG above = bounds.top - height;
    const LONG top = bounds.bottom + height > work.bottom && above >= work.top
        ? above : std::clamp(bounds.bottom, work.top, work.bottom - height);
    RECT target = fits ? RECT{left, top, left + width, top + height} : m_floating_rect;
    if (!fits && !MonitorFromRect(&target, MONITOR_DEFAULTTONULL)) {
        const LONG fallback_width = std::min(target.right - target.left, work.right - work.left);
        const LONG fallback_height = std::min(target.bottom - target.top, work.bottom - work.top);
        const LONG fallback_left = work.left + (work.right - work.left - fallback_width) / 2;
        target = {fallback_left, work.bottom - fallback_height, fallback_left + fallback_width, work.bottom};
    }
    RECT current{};
    const bool moved = !GetWindowRect(m_hwnd, &current) || !EqualRect(&current, &target);
    if (moved) {
        SetWindowPos(m_hwnd, nullptr, target.left, target.top, target.right - target.left,
                     target.bottom - target.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    const bool reveal = m_dock_hidden || !IsWindowVisible(m_hwnd);
    m_dock_hidden = false;
    if (reveal) {
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        m_line_fade_tick = AnimationTimeMs();
        StartAnimTimer();
    }
    if (moved || reveal) Render();
}

void LyricsWindow::GetSize(int& w, int& h) const {
    w = m_width; h = m_height;
}

// ---------------------------------------------------------------------------
// Window state
// ---------------------------------------------------------------------------

int LyricsWindow::Scaled(int v) const { return (int)(v * m_dpi_scale + 0.5f); }

void LyricsWindow::TogglePin() {
    SetPinned(!m_pinned);
    NotifySettingsChanged();
}

void LyricsWindow::SetPinned(bool pinned) {
    m_pinned = pinned;
    LONG_PTR ex = GetWindowLongPtr(m_hwnd, GWL_EXSTYLE);
    if (m_pinned)
        ex |= WS_EX_TOPMOST;
    else
        ex &= ~WS_EX_TOPMOST;
    SetWindowLongPtr(m_hwnd, GWL_EXSTYLE, ex);
    ::SetWindowPos(m_hwnd, m_pinned ? HWND_TOPMOST : HWND_NOTOPMOST,
                   0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Render();
}

void LyricsWindow::SetLocked(bool locked) {
    if (m_locked == locked) return;
    m_locked = locked;
    if (!m_hwnd) return;
    // Locked = mouse-transparent: WS_EX_TRANSPARENT makes the window's
    // hit-testing skip the overlay entirely (clicks reach whatever is
    // underneath), and WM_NCHITTEST returns HTTRANSPARENT as a second line
    // of defense for layered windows.
    LONG_PTR ex = GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE);
    if (m_locked)
        ex |= WS_EX_TRANSPARENT;
    else
        ex &= ~WS_EX_TRANSPARENT;
    SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, ex);
    if (m_locked && m_dragging) {
        m_dragging = false;
        if (GetCapture() == m_hwnd) ReleaseCapture();
    }
}

void LyricsWindow::SetShowTranslation(bool show, bool manual) {
    if (manual) m_show_translation_manual = true;
    if (m_show_translation == show) return;
    m_show_translation = show;
    if (IsVisible()) Render();
}

void LyricsWindow::ShowContextMenu(int x, int y) {
    auto L = [&](const wchar_t* key, const wchar_t* fb) -> std::wstring {
        return OnLocalize ? OnLocalize(key, fb) : std::wstring(fb);
    };
    HMENU menu = CreatePopupMenu();
    // Settings
    AppendMenuW(menu, MF_STRING, 1, L(L"Settings", L"Settings...").c_str());
    // Close
    AppendMenuW(menu, MF_STRING, 3, L(L"Close", L"Close").c_str());
    // Always on top (Pinned)
    AppendMenuW(menu, MF_STRING | (m_pinned ? MF_CHECKED : 0), 4,
                L(L"AlwaysOnTop", L"Always on Top").c_str());
    // Show translation (bilingual) - same state as the options page.
    AppendMenuW(menu, MF_STRING | (m_show_translation ? MF_CHECKED : 0), 5,
                L(L"ShowTranslation", L"Show Translation").c_str());
    // Playback control
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 6, L(L"PlayPause", L"Play/Pause").c_str());
    AppendMenuW(menu, MF_STRING, 7, L(L"StopTrack", L"Stop").c_str());
    AppendMenuW(menu, MF_STRING, 8, L(L"PrevTrack", L"Previous").c_str());
    AppendMenuW(menu, MF_STRING, 9, L(L"NextTrack", L"Next").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 10, L(L"OpenMainWindow", L"Open Main Window").c_str());

    POINT pt = {x, y};
    ClientToScreen(m_hwnd, &pt);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY,
                             pt.x, pt.y, 0, m_hwnd, nullptr);
    DestroyMenu(menu);

    switch (cmd) {
    case 1:  // Settings...
        if (OnSettingsRequested) OnSettingsRequested();
        break;
    case 3: Hide();        break;
    case 4: TogglePin();   break;
    case 5:  // Show Translation
        SetShowTranslation(!m_show_translation, true);
        NotifySettingsChanged();
        break;
    case 6:  // Play / Pause
        if (OnPlayerCommand) OnPlayerCommand(PlayerCommand::PlayPause);
        break;
    case 7:  // Stop
        if (OnPlayerCommand) OnPlayerCommand(PlayerCommand::Stop);
        break;
    case 8:  // Previous
        if (OnPlayerCommand) OnPlayerCommand(PlayerCommand::Prev);
        break;
    case 9:  // Next
        if (OnPlayerCommand) OnPlayerCommand(PlayerCommand::Next);
        break;
    case 10: // Open main window
        if (OnPlayerCommand) OnPlayerCommand(PlayerCommand::ShowMainWindow);
        break;
    }
}

void LyricsWindow::NotifySettingsChanged() {
    if (OnSettingsChanged) OnSettingsChanged();
}

// ---------------------------------------------------------------------------
// Message handling
// ---------------------------------------------------------------------------

LRESULT CALLBACK LyricsWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    LyricsWindow* self;
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCT*>(lp);
        self = static_cast<LyricsWindow*>(cs->lpCreateParams);
        SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<LyricsWindow*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    }
    if (self) {
        if (self->m_embedded_preview) return self->HandlePreviewMessage(hwnd, msg, wp, lp);
        return self->HandleMessage(msg, wp, lp);
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

LRESULT LyricsWindow::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    int x, y;
    switch (msg) {
    case WM_CREATE:
        return 0;

    case WM_NCHITTEST:
        // When locked, mouse clicks pass through the window (HTTRANSPARENT)
        // so they reach whatever is underneath; when unlocked the whole
        // window is a client area so dragging and the context menu work.
        return m_locked ? HTTRANSPARENT : HTCLIENT;

    case WM_DESTROY:
        m_hwnd = nullptr;
        PostQuitMessage(0);
        return 0;

    case WM_LBUTTONDOWN:
        x = GET_X_LPARAM(lp);
        y = GET_Y_LPARAM(lp);
        if (m_locked || m_docked) return 0;
        {
            POINT pt;
            GetCursorPos(&pt);
            RECT r;
            GetWindowRect(m_hwnd, &r);
            // Remember where inside the window the grab happened so dragging
            // doesn't jump the window's center onto the cursor.
            m_drag_offset.x = pt.x - r.left;
            m_drag_offset.y = pt.y - r.top;
        }
        m_dragging = true;
        SetCapture(m_hwnd);
        Render();   // redraw with the captured drag state
        return 0;

    case WM_LBUTTONUP:
        if (!m_dragging) return 0;
        m_dragging = false;
        ReleaseCapture();
        Render();   // redraw after releasing capture
        NotifySettingsChanged();
        return 0;

    case WM_CAPTURECHANGED:
        if (!m_dragging) return 0;
        m_dragging = false;
        Render();
        NotifySettingsChanged();
        return 0;

    case WM_SETCURSOR:
        SetCursor(LoadCursor(nullptr, (m_locked || m_docked) ? IDC_ARROW : IDC_SIZEALL));
        return TRUE;

    case WM_MOUSEMOVE:
        if (m_dragging) {
            POINT pt;
            GetCursorPos(&pt);
            ::SetWindowPos(m_hwnd, nullptr,
                           pt.x - m_drag_offset.x, pt.y - m_drag_offset.y,
                           0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;

    case WM_RBUTTONUP:
        if (m_locked) return 0;
        ShowContextMenu(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        return 0;

    case kAnimationFrameMessage: {
        RenderLock lock(m_render_cs);
        // Ignore messages that were posted before a pause, hide or seek.
        if (!m_anim_timer_fallback && m_anim_timer && wp == m_anim_timer) {
            m_anim_timer = 0;
            m_next_anim_frame += kAnimationFramePeriod;
            OnAnimTick();
        }
        return 0;
    }

    case kDockFrameMessage: {
        RenderLock lock(m_render_cs);
        if (!m_dock_timer_fallback && m_dock_timer && wp == m_dock_timer) {
            m_dock_timer = 0;
            m_next_dock_frame += kAnimationFramePeriod;
            UpdateDock();
            ScheduleDockFrame();
        }
        return 0;
    }

    case WM_TIMER:
        if (wp == kDockTimerId) {
            if (m_dock_timer_fallback) UpdateDock();
            return 0;
        }
        if (wp == kAnimTimerId) {
            RenderLock lock(m_render_cs);
            if (m_anim_timer_fallback) OnAnimTick();
            return 0;
        }
        return DefWindowProc(m_hwnd, msg, wp, lp);

    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) Hide();
        return 0;

    case WM_ERASEBKGND:
        return 1;

    default:
        return DefWindowProc(m_hwnd, msg, wp, lp);
    }
}
