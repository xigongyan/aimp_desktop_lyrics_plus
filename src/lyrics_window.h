#pragma once

#include "lyrics_provider.h"
#include "effect_plugins.h"

#define NOMINMAX
#include <map>
#include <optional>
#include <windows.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <d2d1_3.h>
#include <d3d11.h>
#include <dwrite.h>
#include <chrono>
#include <functional>
#include <string>

#include "lyrics_glyph_outline_cache.h"
#include "lyrics_text_layout_cache.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

inline constexpr int kDefaultGlowRadius = 5;
inline constexpr int kMaxGlowRadius = 24;

struct LyricGlow {
    std::optional<D2D1_COLOR_F> color;
    int radius = kDefaultGlowRadius;
};

struct LyricTheme {
    std::wstring font_name       = L"\u5FAE\u8F6F\u96C5\u9ED1";   // Microsoft YaHei
    DWRITE_FONT_WEIGHT font_weight = DWRITE_FONT_WEIGHT_REGULAR;
    std::wstring font_face_label;
    DWRITE_FONT_STYLE font_style = DWRITE_FONT_STYLE_NORMAL;
    std::wstring display_mode = kDefaultDisplayEffect;
    std::wstring glyph_reveal = kDefaultRevealEffect;
    bool highlight_enabled = true;
    bool glow_enabled = false;
    LyricGlow base_glow;
    LyricGlow played_glow;
    int unplayed_gradient_midpoint = 50;
    int played_gradient_midpoint = 50;
    D2D1_COLOR_F text_current    = {0.0f, 1.0f, 1.0f, 1.0f};    // 00FFFF
    D2D1_COLOR_F text_next       = {0.5019608f, 1.0f, 1.0f, 1.0f}; // 80FFFF
    // The two configured colors are the top and bottom gradient stops.
    D2D1_COLOR_F text_current_end = {1.0f, 0.5019608f, 0.7529412f, 1.0f}; // FF80C0
    D2D1_COLOR_F text_next_end    = {1.0f, 0.6588235f, 0.8274510f, 1.0f}; // FFA8D3
    D2D1_COLOR_F outline         = {0.0f, 0.0f, 0.0f, 0.75f};
    D2D1_COLOR_F outline_next    = {0.0f, 0.0f, 0.0f, 0.75f};   // next line outline
    // Backup of the user's custom palette. Selecting a preset overwrites the
    // active colors; this copy lets "Custom" restore them later.
    D2D1_COLOR_F custom_text_current     = {0.0f, 1.0f, 1.0f, 1.0f};        // 00FFFF
    D2D1_COLOR_F custom_text_next        = {0.5019608f, 1.0f, 1.0f, 1.0f};   // 80FFFF
    D2D1_COLOR_F custom_text_current_end = {1.0f, 0.5019608f, 0.7529412f, 1.0f}; // FF80C0
    D2D1_COLOR_F custom_text_next_end    = {1.0f, 0.6588235f, 0.8274510f, 1.0f}; // FFA8D3
    bool         background_enabled = true;
    D2D1_COLOR_F background      = {0.0f, 0.0f, 0.0f, 0.45f};
    float font_size_current      = 38.4f;
    float font_size_normal       = 32.0f;
    int   color_scheme           = 6;   // 0..5 preset, 6 = custom (see options_frame.h)
    float line_spacing           = 1.6f;
};

// Player transport commands issued from the context menu. Handled by the
// plugin so the window itself stays decoupled from AIMP services.
enum class PlayerCommand {
    PlayPause,
    Stop,
    Prev,
    Next,
    ShowMainWindow,
};

// The interface level actually used by the renderer.  Direct2D 1.3 is
// preferred when ID2D1DeviceContext2 is exposed by the installed runtime;
// Direct2D 1.1 supplies the same effect pipeline on Windows 8/8.1 and on
// Windows 7 SP1 with the Platform Update.  The 1.0 path remains the final
// software-compatible fallback.
enum class LyricRenderBackend {
    Direct2D10,
    Direct2D11,
    Direct2D13,
};

struct LyricSection {
    std::wstring label;
    std::wstring display_effect;
    std::wstring reveal_effect;
    bool reverse_style = false;
};
using LyricSections = std::map<int, LyricSection>;
const LyricSection* FindLyricSection(const LyricSections& sections, int lyric_ms);

namespace lyrics_render {
struct FrameSurface;
struct LyricFrameLayout;
}

class LyricsWindow {
public:
    LyricsWindow();
    ~LyricsWindow();

    bool Create(int width, int height);
    bool CreatePreview(HWND parent);
    void StartPreview(int duration_ms);
    void Show();
    void Hide();
    void Close();

    void SetLyrics(const LyricData& data);
    // Position report from AIMP. Normally only used to detect verse changes
    // and far jumps; the in-verse progress runs on the local wall clock.
    // force_resync = true re-anchors immediately (seek via
    // AIMP_MSG_EVENT_PROPERTY_VALUE / AIMP_MSG_PROPERTY_PLAYER_POSITION).
    void SetPosition(int current_ms, bool force_resync = false);
    // Playback state from AIMP (AIMP_MSG_EVENT_PLAYER_STATE). While not
    // playing, the pan clock is frozen: AIMP keeps broadcasting position
    // updates even when paused, so the wall-clock animation must not run.
    void SetPlaying(bool playing);
    void SetTheme(const LyricTheme& theme);
    const LyricTheme& GetTheme() const { return m_theme; }
    const EffectRegistry& GetEffects() const { return m_effects; }
    void SetEffects(EffectRegistry effects);
    void SetSections(LyricSections sections);
    LyricData CopyLyrics();
    int LyricCueAt(int playback_ms, std::wstring* text = nullptr, bool previous = false);
    int PlaybackTimeForCue(int lyric_ms, bool previous);

    HWND Hwnd() const { return m_hwnd; }
    bool IsVisible() const {
        return m_embedded_preview ? m_hwnd && IsWindowVisible(m_hwnd) : m_docked || m_floating_visible;
    }
    bool IsPinned() const { return m_pinned; }
    bool IsLocked() const { return m_locked; }
    bool IsShowTranslation() const { return m_show_translation; }
    LyricRenderBackend GetRenderBackend() const { return m_render_backend; }
    bool SupportsD2DEffects() const { return m_effects_available; }
    // True only on Windows 7 when the Direct2D 1.1 factory interface is
    // absent.  The plugin uses this to offer the Microsoft Platform Update.
    bool NeedsWin7PlatformUpdate() const {
        return m_is_windows7 && !m_has_d2d11_runtime;
    }
    void SetPinned(bool pinned);
    void SetLocked(bool locked);
    // `manual` marks an explicit user choice (options page / dialog); once
    // set, auto-enabling on bilingual lyrics is disabled for the session.
    void SetShowTranslation(bool show, bool manual = false);

    void MoveTo(int x, int y);
    bool IsDocked() const { return m_docked; }
    void SetDocked(bool docked);
    int DockFontSize() const { return m_dock_font_size; }
    void SetDockFontSize(int size);
    bool IsFloatingVisible() const { return m_floating_visible; }
    std::function<HWND()> OnDockHost;
    bool GetPos(int& x, int& y) const;
    void GetSize(int& w, int& h) const;

    // Called whenever settings change (font, color, pin, line count)
    std::function<void()> OnSettingsChanged;
    // Called whenever the window is shown or hidden (menu check sync).
    std::function<void()> OnVisibilityChanged;
    // Called when "Settings..." is clicked in context menu
    std::function<void()> OnSettingsRequested;
    // Called when a player control item is chosen in the context menu
    std::function<void(PlayerCommand)> OnPlayerCommand;
    // Optional localization hook (key, fallback) -> translated text.
    std::function<std::wstring(const wchar_t*, const wchar_t*)> OnLocalize;

    // File-based persistence (for standalone test app)
    bool SaveSettings(const std::wstring& path) const;
    bool LoadSettings(const std::wstring& path);

private:
    friend struct LyricsFrameTest;

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandlePreviewMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    bool CreateWindowHost(int width, int height, HWND preview_parent);

    bool InitD2D();
    bool InitDeviceContextBackend(ID2D1Factory1* factory);
    bool FallBackToD2D10();
    void DiscardTargetResources();
    void DiscardDeviceContextBackend();
    ID2D1RenderTarget* RenderTarget() const;
    void CreateFonts();
    void RebuildGradientBrushes();
    void DiscardD2D();
    bool ResizeBuffer(int w, int h);
    void Render();
    lyrics_render::LyricFrameLayout BuildFrameLayout(int width, int height) const;
    bool PresentFrame(const lyrics_render::FrameSurface& surface);
    void UpdateDock();
    void ScheduleDockFrame();
    void StopDockFrames();
    float RowHeight(IDWriteTextFormat* format) const;
    float RelaySlot() const;

    int  Scaled(int v) const;
    void TogglePin();
    void ShowContextMenu(int x, int y);
    void UpdatePanState();
    bool HasPlaybackAnimation() const;

    HWND m_hwnd = nullptr;
    bool m_embedded_preview = false;
    int m_preview_duration_ms = 0;
    ULONGLONG m_preview_epoch = 0;
    int m_preview_position_ms = 0;
    int  m_width = 800, m_height = 120;
    float m_dpi_scale = 1.0f;

    LyricData  m_lyrics;
    LyricTheme m_theme;
    EffectRegistry m_effects;
    DisplayEffect m_display_effect;
    LyricSections m_sections;
    void SelectDisplayEffect(int lyric_ms);
    int DisplayTime() const;
    RevealEffect m_reveal_effect;
    int        m_current_ms = 0;
    int        m_current_line = -1;
    bool       m_floating_visible = false;
    bool       m_docked = false;
    bool       m_dock_hidden = false;
    RECT       m_floating_rect{};
    int        m_dock_font_size = 30;
    static constexpr UINT_PTR kDockTimerId = 0x4C5A;
    UINT_PTR   m_dock_timer = 0;
    bool       m_dock_timer_fallback = false;
    std::chrono::steady_clock::time_point m_next_dock_frame{};
    bool       m_dragging = false;
    POINT      m_drag_offset = {0, 0};   // cursor offset from window origin
    bool       m_pinned = true;
    bool       m_locked = false;
    bool       m_playing = true;
    // Re-anchor on the next position that actually advances after a pause
    // (including one inferred from repeated frozen position reports).
    bool       m_resync_on_next_advance = false;
    bool       m_show_translation_manual = false;
    bool       m_show_translation = false;

    // Pan animation for lines wider than the window: measured text width per
    // row and the duration of the current line (next line time - this time).
    float m_pan_w_cur  = 0.0f;
    float m_pan_w_norm = 0.0f;
    float m_pan_duration = 4000.0f;
    bool  m_pan_active = false;

    // AIMP only pushes position updates at ~10 fps (AIMP_MSG_EVENT_PLAYER_
    // UPDATE_POSITION_HR), so the pan clock advances on a local ~60 fps
    // timer between those updates for smooth scrolling.
    static const UINT_PTR kAnimTimerId = 0x4C59;   // 'LY'
    // If a reported position deviates from the wall-clock prediction by more
    // than this, treat it as a seek and re-anchor the per-line clock. Kept in
    // line with the ~0.5 s end-hold margin, which absorbs smaller jitter.
    static const int kResyncThresholdMs = 500;
    // Clamp one delayed timer update so a temporary render/message stall
    // cannot consume the complete transition in a single invisible step.
    static const int kMaxLineFadeFrameStepMs = 64;
    static const int kNoFadeLine = -2;
    UINT_PTR  m_anim_timer = 0;
    bool      m_anim_timer_fallback = false;
    std::chrono::steady_clock::time_point m_next_anim_frame;
    ULONGLONG m_anim_base_tick = 0;   // wall time of the last position resync
    int       m_anim_base_ms   = -1;  // playback ms at the last resync (-1 = unset)
    int       m_anim_ms        = 0;   // interpolated clock used by pan_offset
    bool      m_line_fade_active = false;
    int       m_line_fade_from = kNoFadeLine; // -1 means no active lyric before the first line
    int       m_line_fade_elapsed_ms = 0;
    ULONGLONG m_line_fade_tick = 0;
    void StartAnimTimer();
    void StopAnimTimer();
    int LineFadeDurationMs() const;
    void StartLineFade(int from_line, ULONGLONG now);
    void FinishLineFade();
    void AdvanceLineFade(ULONGLONG now);
    void OnAnimTick();

    // AIMP delivers playback messages (CoreMessage) on its own thread while
    // the animation timer renders on the window's thread, so all rendering
    // and theme/lyrics state changes are serialized through this critical
    // section (recursive, so nested Render() calls are safe).
    CRITICAL_SECTION m_render_cs;

    void NotifySettingsChanged();

    // D2D resources
    LyricRenderBackend m_render_backend = LyricRenderBackend::Direct2D10;
    bool                m_is_windows7 = false;
    bool                m_has_d2d11_runtime = false;
    bool                m_effects_available = false;
    ID2D1StrokeStyle*    m_round_stroke = nullptr;
    ID2D1Factory*        m_d2d_factory = nullptr;
    IDWriteFactory*      m_dw_factory  = nullptr;
    ID3D11Device*        m_d3d_device  = nullptr;
    ID2D1Device*         m_d2d_device  = nullptr;
    ID2D1DeviceContext*  m_device_context = nullptr;
    ID2D1Bitmap1*        m_target_bitmap = nullptr;
    ID2D1GdiInteropRenderTarget* m_gdi_interop = nullptr;
    ID2D1DCRenderTarget* m_dc_target   = nullptr;
    ID2D1SolidColorBrush* m_brush      = nullptr;
    ID2D1SolidColorBrush* m_fill_brush = nullptr;  // solid fill; m_brush stays the outline brush
    ID2D1LinearGradientBrush* m_grad_cur  = nullptr;  // current line gradient
    ID2D1LinearGradientBrush* m_grad_next = nullptr;  // next line gradient
    ID2D1SolidColorBrush* m_effect_brush = nullptr;
    lyrics_render::GlyphOutlineCache m_glyph_outlines;
    lyrics_render::TextLayoutCache m_text_layouts;
    IDWriteTextFormat*   m_fmt_current = nullptr;
    IDWriteTextFormat*   m_fmt_normal  = nullptr;

    // Off-screen buffer
    HDC     m_buffer_dc  = nullptr;
    HBITMAP m_buffer_bmp = nullptr;
    HBITMAP m_old_bmp    = nullptr;
    SIZE    m_buffer_size = {0, 0};
};
