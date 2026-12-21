#include "lyrics_window_style.h"

#include "lyrics_render_internal.h"

#include <algorithm>
#include <string_view>
#include <wrl/client.h>

using lyrics_render::RenderFont;
using lyrics_render::RenderLock;

static IDWriteTextFormat* create_fmt(IDWriteFactory* dw, const wchar_t* name,
                                    DWRITE_FONT_WEIGHT weight,
                                    float size, DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL) {
    IDWriteTextFormat* fmt = nullptr;
    dw->CreateTextFormat(name, nullptr, weight,
                         style, stretch,
                         size, L"", &fmt);
    if (fmt) {
        fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    return fmt;
}

static RenderFont resolve_font(IDWriteFactory* factory, const LyricTheme& theme) {
    using Microsoft::WRL::ComPtr;
    RenderFont resolved{theme.font_name, theme.font_weight, theme.font_style};
    if (theme.font_name == L"\u5F97\u610F\u9ED1") {
        ComPtr<IDWriteFontCollection> fonts;
        if (SUCCEEDED(factory->GetSystemFontCollection(&fonts))) {
            UINT32 index = 0;
            BOOL found = FALSE;
            fonts->FindFamilyName(theme.font_name.c_str(), &index, &found);
            if (!found) {
                for (const auto* family : {L"Smiley Sans Oblique", L"Smiley Sans",
                                            L"Source Han Sans SC", L"\u601D\u6E90\u9ED1\u4F53"}) {
                    if (FAILED(fonts->FindFamilyName(family, &index, &found)) || !found) continue;
                    const bool primary = std::wstring_view(family).find(L"Smiley") == 0;
                    return {family, primary ? theme.font_weight : DWRITE_FONT_WEIGHT_HEAVY, theme.font_style};
                }
            }
        }
    }
    LOGFONTW lf = {};
    if (theme.font_name.size() >= LF_FACESIZE) return resolved;
    wcscpy_s(lf.lfFaceName, theme.font_name.c_str());
    lf.lfWeight = static_cast<LONG>(theme.font_weight);
    lf.lfItalic = theme.font_style != DWRITE_FONT_STYLE_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;

    ComPtr<IDWriteGdiInterop> interop;
    ComPtr<IDWriteFont> font;
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteLocalizedStrings> names;
    UINT32 length = 0;
    // A GDI face name can encode stretch or weight as part of the name
    // (for example, Arial Narrow). DirectWrite needs family and axes separately.
    if (FAILED(factory->GetGdiInterop(&interop)) ||
        FAILED(interop->CreateFontFromLOGFONT(&lf, &font)) ||
        FAILED(font->GetFontFamily(&family)) ||
        FAILED(family->GetFamilyNames(&names)) ||
        FAILED(names->GetStringLength(0, &length))) return resolved;
    std::wstring family_name(length + 1, L'\0');
    if (FAILED(names->GetString(0, family_name.data(), length + 1))) return resolved;
    family_name.resize(length);
    resolved.family = std::move(family_name);
    resolved.stretch = font->GetStretch();
    const auto simulations = font->GetSimulations();
    if (!(simulations & DWRITE_FONT_SIMULATIONS_BOLD)) resolved.weight = font->GetWeight();
    if (!(simulations & DWRITE_FONT_SIMULATIONS_OBLIQUE)) resolved.style = font->GetStyle();
    return resolved;
}

void LyricsWindow::CreateFonts() {
    m_glyph_outlines.Clear();
    m_text_layouts.Clear();
    if (m_fmt_current) { m_fmt_current->Release(); m_fmt_current = nullptr; }
    if (m_fmt_normal)  { m_fmt_normal->Release();  m_fmt_normal  = nullptr; }

    float current = m_theme.font_size_current;
    float normal = m_theme.font_size_normal;
    if (m_docked) {
        current = static_cast<float>(m_dock_font_size);
        normal = current * 0.8f;
    }
    const auto font = resolve_font(m_dw_factory, m_theme);
    m_fmt_current = create_fmt(m_dw_factory, font.family.c_str(), font.weight,
                               current * m_dpi_scale, font.style, font.stretch);
    m_fmt_normal  = create_fmt(m_dw_factory, font.family.c_str(), font.weight,
                               normal * m_dpi_scale, font.style, font.stretch);
    UpdatePanState();
}

float LyricsWindow::RowHeight(IDWriteTextFormat* format) const {
    const float spacing = m_docked ? std::clamp(m_theme.line_spacing, 1.1f, 1.25f)
                                   : m_theme.line_spacing;
    return format ? format->GetFontSize() * spacing : 0.0f;
}

float LyricsWindow::RelaySlot() const {
    return m_docked ? std::max(0.42f, m_display_effect.slot) : m_display_effect.slot;
}

void LyricsWindow::RebuildGradientBrushes() {
    ID2D1RenderTarget* target = RenderTarget();
    if (!target) return;
    auto make = [&](ID2D1LinearGradientBrush** out, D2D1_COLOR_F top,
                    D2D1_COLOR_F bottom, int midpoint) {
        if (*out) { (*out)->Release(); *out = nullptr; }
        if (top.r == bottom.r && top.g == bottom.g && top.b == bottom.b && top.a == bottom.a)
            return;
        ID2D1GradientStopCollection* stops = nullptr;
        const D2D1_COLOR_F middle = {(top.r + bottom.r) * 0.5f, (top.g + bottom.g) * 0.5f,
                                    (top.b + bottom.b) * 0.5f, (top.a + bottom.a) * 0.5f};
        const D2D1_GRADIENT_STOP colors[] = {
            {0.0f, top},
            {std::clamp(midpoint, 1, 99) / 100.0f, middle},
            {1.0f, bottom},
        };
        if (FAILED(target->CreateGradientStopCollection(colors, 3, &stops)))
            return;
        target->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(
                D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, 1.0f)),
            stops, out);
        stops->Release();
    };
    make(&m_grad_cur, m_theme.text_current, m_theme.text_current_end,
         m_theme.unplayed_gradient_midpoint);
    make(&m_grad_next, m_theme.text_next, m_theme.text_next_end,
         m_theme.played_gradient_midpoint);
    if (!m_effect_brush)
        target->CreateSolidColorBrush(m_theme.text_next, &m_effect_brush);
}

namespace {

bool SameColor(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

bool CurrentGradient(ID2D1LinearGradientBrush* brush, const D2D1_COLOR_F& old_top,
                     const D2D1_COLOR_F& old_bottom, const D2D1_COLOR_F& top,
                     const D2D1_COLOR_F& bottom, int old_midpoint, int midpoint) {
    if (!brush) return SameColor(top, bottom);
    return old_midpoint == midpoint && SameColor(old_top, top) && SameColor(old_bottom, bottom);
}

} // namespace

void LyricsWindow::SetTheme(const LyricTheme& theme) {
    RenderLock lock(m_render_cs);
    bool need_fonts = (theme.font_name  != m_theme.font_name ||
                       theme.font_weight != m_theme.font_weight ||
                       theme.font_style != m_theme.font_style ||
                       theme.font_size_current != m_theme.font_size_current ||
                       theme.font_size_normal  != m_theme.font_size_normal);
    const bool mode_changed = theme.display_mode != m_theme.display_mode;
    const bool need_brushes = !m_effect_brush ||
        !CurrentGradient(m_grad_cur, m_theme.text_current, m_theme.text_current_end,
                         theme.text_current, theme.text_current_end,
                         m_theme.unplayed_gradient_midpoint, theme.unplayed_gradient_midpoint) ||
        !CurrentGradient(m_grad_next, m_theme.text_next, m_theme.text_next_end,
                         theme.text_next, theme.text_next_end,
                         m_theme.played_gradient_midpoint, theme.played_gradient_midpoint);
    m_theme = theme;
    SelectDisplayEffect(DisplayTime());
    m_reveal_effect = m_effects.Reveal(theme.glyph_reveal);
    if (mode_changed || LineFadeDurationMs() == 0)
        FinishLineFade();
    if (!HasPlaybackAnimation() && !m_line_fade_active)
        StopAnimTimer();
    if (need_fonts && m_dw_factory) CreateFonts();
    if (need_brushes) RebuildGradientBrushes();
    if (IsVisible()) Render();
}
