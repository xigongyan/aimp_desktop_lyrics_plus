#include "lyrics_window_playback.h"

#include "lyrics_glyph_render.h"
#include "lyrics_render_internal.h"

#include <algorithm>
#include <cmath>
#include <mmsystem.h>

using lyrics_render::AnimationClock;
using lyrics_render::AnimationTimeMs;
using lyrics_render::kAnimationFrameMessage;
using lyrics_render::kAnimationFramePeriod;
using lyrics_render::MeasureTextWidth;
using lyrics_render::RenderLock;

namespace lyrics_render {

ULONGLONG AnimationTimeMs() {
    return static_cast<ULONGLONG>(std::chrono::duration_cast<std::chrono::milliseconds>(
        AnimationClock::now().time_since_epoch()).count());
}

} // namespace lyrics_render

namespace {

void CALLBACK PostAnimationFrame(UINT timer, UINT, DWORD_PTR window, DWORD_PTR, DWORD_PTR) {
    PostMessageW(reinterpret_cast<HWND>(window), kAnimationFrameMessage, timer, 0);
}

} // namespace

void LyricsWindow::SetLyrics(const LyricData& data) {
    RenderLock lock(m_render_cs);
    m_glyph_outlines.Clear();
    m_text_layouts.Clear();
    m_lyrics       = data;
    m_current_line = -1;
    SelectDisplayEffect(-1);
    m_pan_w_cur = m_pan_w_norm = 0.0f;
    m_pan_active = false;
    m_anim_base_ms = -1;
    FinishLineFade();
    StopAnimTimer();
    // Auto-enable bilingual display when the lyrics carry translations,
    // unless the user explicitly chose a setting this session.
    if (!m_show_translation_manual && !m_show_translation) {
        for (const auto& l : m_lyrics.lines) {
            if (!l.translation.empty()) {
                m_show_translation = true;
                break;
            }
        }
    }
    if (IsVisible()) Render();
}

void LyricsWindow::SetPosition(int current_ms, bool force_resync) {
    RenderLock lock(m_render_cs);
    int effective = current_ms + m_lyrics.offset_ms;
    int line = FindLineIndex(m_lyrics, effective);

    ULONGLONG now = AnimationTimeMs();
    // AIMP keeps broadcasting the same frozen position while paused. Treat a
    // position identical to the previous report as a pause symptom and stop
    // the animation (double insurance for a stale PLAYER_STATE).
    const bool frozen = !force_resync && m_anim_base_ms >= 0 &&
                        (current_ms == m_current_ms);
    // A position far from the wall-clock prediction means a seek (or a missed
    // line boundary): re-anchor. Normal playback stays within jitter.
    const bool jumped = m_anim_base_ms >= 0 &&
        std::abs(current_ms - (m_anim_base_ms + (int)(now - m_anim_base_tick))) >
            kResyncThresholdMs;
    // A >500 ms clock deviation is also used as a panning-clock sanity
    // re-anchor.  It is not, by itself, reliable proof of an explicit seek:
    // delayed AIMP reports (especially after a heavier render) can cross that
    // threshold at an otherwise natural adjacent line boundary.  Suppressing
    // the fade in that case caused intermittent hard line switches.  Only an
    // explicit seek event, a backwards line move, or a multi-line skip bypasses
    // the transition; a normal next-line change is still allowed to fade.
    const bool discontinuous_line_jump =
        line != m_current_line &&
        (line < m_current_line || line > m_current_line + 1);
    const bool bypass_fade = force_resync ||
                             (jumped && discontinuous_line_jump);
    if (bypass_fade) {
        FinishLineFade();
        StopAnimTimer();
    }

    // Anchor the per-line clock only on real boundaries (verse change, seek,
    // explicit resync). Between anchors the progress runs on the local clock.
    if (!frozen && (force_resync || m_anim_base_ms < 0 || m_resync_on_next_advance ||
                    line != m_current_line || jumped)) {
        m_anim_base_ms   = current_ms;
        m_anim_base_tick = now;
        m_anim_ms        = current_ms;
        m_resync_on_next_advance = false;
    } else if (frozen && m_playing && m_anim_timer && !m_resync_on_next_advance) {
        // Freeze the interpolated time that is already on screen. Snapping to
        // current_ms here would move backwards by up to one HR update interval
        // because the 60 fps clock is normally ahead of the last ~10 fps
        // player report.
        m_anim_ms = m_anim_base_ms + (int)(now - m_anim_base_tick);
        m_anim_base_ms   = m_anim_ms;
        m_anim_base_tick = now;
        m_resync_on_next_advance = true;
    }

    const bool fade_was_active = m_line_fade_active;

    const bool line_changed = line != m_current_line;
    if (line_changed) {
        const int old_line = m_current_line;
        m_current_line = line;
        SelectDisplayEffect(force_resync ? effective : DisplayTime());
        UpdatePanState();
        if (!bypass_fade && m_playing && IsVisible() && line == old_line + 1 &&
            LineFadeDurationMs() > 0)
            StartLineFade(old_line, now);
        else
            FinishLineFade();
    }
    if (force_resync && !line_changed) SelectDisplayEffect(effective);
    m_current_ms = current_ms;
    // A duplicated position report may freeze/re-anchor horizontal panning,
    // but the crossfade owns a separate wall clock and must keep its timer.
    // The authoritative PLAYER_STATE event still freezes both on real pause.
    if (m_playing && (m_line_fade_active || (!frozen && HasPlaybackAnimation())))
        StartAnimTimer();
    else
        StopAnimTimer();
    const bool animation_stopped = !m_anim_timer && (HasPlaybackAnimation() ||
                                                    m_line_fade_active || fade_was_active);
    if (IsVisible() && (line_changed || bypass_fade || jumped || animation_stopped))
        Render();
}

void LyricsWindow::SetPlaying(bool playing) {
    RenderLock lock(m_render_cs);
    if (playing == m_playing) return;
    if (!playing) {
        // Freeze at the currently displayed interpolated time. m_current_ms
        // is only refreshed by AIMP at ~10 fps and can be about 100 ms behind,
        // which made a panning line visibly spring backwards on pause.
        const ULONGLONG now = AnimationTimeMs();
        const bool fade_was_active = m_line_fade_active;
        if (m_anim_timer) AdvanceLineFade(now);
        if (m_anim_timer && m_anim_base_ms >= 0 && !m_resync_on_next_advance) {
            m_anim_ms = m_anim_base_ms + (int)(now - m_anim_base_tick);
            m_anim_base_ms   = m_anim_ms;
            m_anim_base_tick = now;
        }
        m_playing = false;
        StopAnimTimer();
        if ((HasPlaybackAnimation() || m_line_fade_active || fade_was_active) && IsVisible())
            Render();
        return;
    }

    m_playing = true;
    // Wait for a position that has actually advanced before restarting. AIMP
    // may emit one or more copies of the paused position immediately after
    // the state change.
    m_resync_on_next_advance = true;
    if (m_line_fade_active) {
        m_line_fade_tick = AnimationTimeMs();
        if (IsVisible()) StartAnimTimer();
    }
}

// ---- Pan animation clock ---------------------------------------------------

void LyricsWindow::StartAnimTimer() {
    if (!m_hwnd || !IsVisible() || m_dock_hidden || m_anim_timer) return;

    const auto now = AnimationClock::now();
    if (m_next_anim_frame == AnimationClock::time_point{}) {
        m_next_anim_frame = now + kAnimationFramePeriod;
    } else if (m_next_anim_frame <= now) {
        // Skip missed deadlines instead of queuing multiple frames after a stall.
        m_next_anim_frame += kAnimationFramePeriod *
            (1 + (now - m_next_anim_frame) / kAnimationFramePeriod);
    }
    const auto delay = std::chrono::ceil<std::chrono::milliseconds>(m_next_anim_frame - now);
    m_anim_timer = timeSetEvent(static_cast<UINT>(delay.count()), 1, PostAnimationFrame,
        reinterpret_cast<DWORD_PTR>(m_hwnd), TIME_ONESHOT | TIME_KILL_SYNCHRONOUS);
    if (!m_anim_timer) {
        m_anim_timer = SetTimer(m_hwnd, kAnimTimerId, 16, nullptr);
        m_anim_timer_fallback = m_anim_timer != 0;
    }
}

void LyricsWindow::StopAnimTimer() {
    if (m_anim_timer_fallback)
        KillTimer(m_hwnd, m_anim_timer);
    else if (m_anim_timer)
        timeKillEvent(static_cast<UINT>(m_anim_timer));
    m_anim_timer = 0;
    m_anim_timer_fallback = false;
    m_next_anim_frame = {};
}

int LyricsWindow::LineFadeDurationMs() const {
    return m_display_effect.duration_ms;
}

void LyricsWindow::StartLineFade(int from_line, ULONGLONG now) {
    if (from_line == m_current_line || from_line == kNoFadeLine) {
        FinishLineFade();
        return;
    }
    m_line_fade_active = true;
    m_line_fade_from = from_line;
    m_line_fade_elapsed_ms = 0;
    m_line_fade_tick = now;
}

void LyricsWindow::FinishLineFade() {
    m_line_fade_active = false;
    m_line_fade_from = kNoFadeLine;
    m_line_fade_elapsed_ms = 0;
    m_line_fade_tick = 0;
}

void LyricsWindow::AdvanceLineFade(ULONGLONG now) {
    if (!m_line_fade_active || !m_playing) return;
    if (!m_line_fade_tick) {
        m_line_fade_tick = now;
        return;
    }
    const ULONGLONG delta = now - m_line_fade_tick;
    m_line_fade_tick = now;
    const int duration = LineFadeDurationMs();
    const int remaining = duration - m_line_fade_elapsed_ms;
    // A delayed window-timer/render callback must not jump directly from the
    // first frame to the completed frame.  Keep at least a few observable
    // blend steps; normal 16 ms ticks are unaffected.
    const ULONGLONG step = (std::min)(
        delta, (ULONGLONG)(std::min)(remaining, kMaxLineFadeFrameStepMs));
    m_line_fade_elapsed_ms += (int)step;
    if (m_line_fade_elapsed_ms >= duration)
        FinishLineFade();
}

// Advances the pan clock at wall-clock rate from the last anchor, giving
// ~60 fps scrolling. The anchor is refreshed on verse changes and seeks;
// pause/stop freeze the clock via SetPlaying and the frozen-position guard.
void LyricsWindow::OnAnimTick() {
    RenderLock lock(m_render_cs);
    if (!m_hwnd || !IsVisible() || !m_playing ||
        (!HasPlaybackAnimation() && !m_line_fade_active)) {
        StopAnimTimer();
        return;
    }
    const ULONGLONG now = AnimationTimeMs();
    if (HasPlaybackAnimation() && !m_resync_on_next_advance && m_anim_base_ms >= 0)
        m_anim_ms = m_anim_base_ms + (int)(now - m_anim_base_tick);
    AdvanceLineFade(now);
    Render();
    if (HasPlaybackAnimation() || m_line_fade_active)
        StartAnimTimer();
    else
        StopAnimTimer();
}

// Measures the current line's rows and the pan duration (time until the next
// line). Called whenever the current line changes.
void LyricsWindow::UpdatePanState() {
    m_pan_w_cur = 0.0f;
    m_pan_w_norm = 0.0f;
    m_pan_duration = 4000.0f;
    m_pan_active = false;
    if (m_current_line < 0 || (size_t)m_current_line >= m_lyrics.lines.size())
        return;
    const auto& l = m_lyrics.lines[m_current_line];
    m_pan_w_cur = MeasureTextWidth(m_dw_factory, m_fmt_current, l.text);
    if (!l.translation.empty())
        m_pan_w_norm = MeasureTextWidth(m_dw_factory, m_fmt_normal, l.translation);
    const int total = (int)m_lyrics.lines.size();
    const int next_t = m_current_line + 1 < total
        ? m_lyrics.lines[m_current_line + 1].time_ms : 0;
    const float dur = (float)(next_t > l.time_ms ? next_t - l.time_ms : 4000);
    m_pan_duration = (std::max)(800.0f, dur);
}

bool LyricsWindow::HasPlaybackAnimation() const {
    if (m_pan_active) return true;
    if (!m_theme.highlight_enabled || m_current_line < 0) return false;
    return m_lyrics.timed_lines > 0;
}

int LyricsWindow::DisplayTime() const {
    return m_current_line >= 0 ? m_lyrics.lines[m_current_line].time_ms : -1;
}

const LyricSection* FindLyricSection(const LyricSections& sections, int lyric_ms) {
    auto after = sections.upper_bound(lyric_ms);
    while (after != sections.begin()) {
        const auto& section = (--after)->second;
        if (!section.display_effect.empty() || (section.reveal_effect.empty() && !section.reverse_style))
            return &section;
    }
    return nullptr;
}

void LyricsWindow::SelectDisplayEffect(int lyric_ms) {
    const auto* section = FindLyricSection(m_sections, lyric_ms);
    if (section && !section->display_effect.empty()) {
        auto effect = m_effects.Display(section->display_effect);
        if (effect.info.id == section->display_effect) {
            m_display_effect = std::move(effect);
            return;
        }
    }
    m_display_effect = m_effects.Display(m_theme.display_mode);
}

void LyricsWindow::SetSections(LyricSections sections) {
    RenderLock lock(m_render_cs);
    m_sections = std::move(sections);
    SelectDisplayEffect(DisplayTime());
    FinishLineFade();
    if (IsVisible()) Render();
}

LyricData LyricsWindow::CopyLyrics() {
    RenderLock lock(m_render_cs);
    return m_lyrics;
}

int LyricsWindow::LyricCueAt(int playback_ms, std::wstring* text, bool previous) {
    RenderLock lock(m_render_cs);
    if (m_lyrics.timed_lines == 0) return -1;
    int index = FindLineIndex(m_lyrics, playback_ms + m_lyrics.offset_ms);
    if (previous && index > 0) --index;
    if (index < 0 || !m_lyrics.lines[index].has_timestamp || m_lyrics.lines[index].time_ms < 0) return -1;
    if (text) *text = m_lyrics.lines[index].text;
    return m_lyrics.lines[index].time_ms;
}

int LyricsWindow::PlaybackTimeForCue(int lyric_ms, bool previous) {
    RenderLock lock(m_render_cs);
    if (previous && m_lyrics.timed_lines > 0) {
        const int index = FindLineIndex(m_lyrics, lyric_ms - 1);
        if (index >= 0 && m_lyrics.lines[index].has_timestamp && m_lyrics.lines[index].time_ms >= 0)
            lyric_ms = m_lyrics.lines[index].time_ms;
    }
    return static_cast<int>(std::clamp<int64_t>(
        static_cast<int64_t>(lyric_ms) - m_lyrics.offset_ms, 0, INT_MAX));
}

void LyricsWindow::SetEffects(EffectRegistry effects) {
    RenderLock lock(m_render_cs);
    m_effects = std::move(effects);
    SelectDisplayEffect(DisplayTime());
    m_reveal_effect = m_effects.Reveal(m_theme.glyph_reveal);
    FinishLineFade();
    if (IsVisible()) Render();
}
