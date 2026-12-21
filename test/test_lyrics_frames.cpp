#include "lyrics_window_layout.h"
#include "effect_draw_script.h"

#include <cmath>
#include <iostream>

namespace {

bool Near(float actual, float expected) {
    return std::abs(actual - expected) < 0.001f;
}

bool CheckGlyphOutlineCache(IDWriteFactory* dwrite) {
    using Microsoft::WRL::ComPtr;
    ComPtr<ID2D1Factory> d2d;
    ComPtr<IDWriteFontCollection> fonts;
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteFont> font;
    ComPtr<IDWriteFontFace> face;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf())) ||
        FAILED(dwrite->GetSystemFontCollection(&fonts)) || !fonts->GetFontFamilyCount() ||
        FAILED(fonts->GetFontFamily(0, &family)) ||
        FAILED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                          DWRITE_FONT_STYLE_NORMAL, &font)) ||
        FAILED(font->CreateFontFace(&face)))
        return false;

    const UINT32 codepoints[] = {L'A', L'B'};
    UINT16 glyphs[2]{};
    if (FAILED(face->GetGlyphIndices(codepoints, 2, glyphs))) return false;
    FLOAT advances[] = {20.0f, 18.0f};
    DWRITE_GLYPH_OFFSET offsets[2]{};
    DWRITE_GLYPH_RUN run{face.Get(), 24.0f, 2, glyphs, advances, offsets, FALSE, 0};

    lyrics_render::GlyphOutlineCache cache;
    ComPtr<ID2D1PathGeometry> first, reused, shifted, rtl, fallback, cold;
    const auto get = [&](auto& geometry) {
        return SUCCEEDED(cache.Get(d2d.Get(), run, 0, run.glyphCount, geometry.GetAddressOf()));
    };
    if (!get(first) || !get(reused) || first.Get() != reused.Get()) return false;

    offsets[0].advanceOffset = 5.0f;
    if (!get(shifted) || shifted.Get() == first.Get()) return false;
    offsets[0].advanceOffset = 0.0f;
    run.bidiLevel = 1;
    if (!get(rtl) || rtl.Get() == first.Get()) return false;
    run.bidiLevel = 0;
    run.glyphAdvances = nullptr;
    if (!get(fallback) || fallback.Get() == first.Get()) return false;

    run.glyphAdvances = advances;
    cache.Clear();
    if (!get(cold) || first.Get() == cold.Get()) return false;
    D2D1_RECT_F first_bounds{}, cold_bounds{};
    UINT32 first_segments = 0, cold_segments = 0;
    return SUCCEEDED(first->GetBounds(nullptr, &first_bounds)) &&
           SUCCEEDED(cold->GetBounds(nullptr, &cold_bounds)) &&
           SUCCEEDED(first->GetSegmentCount(&first_segments)) &&
           SUCCEEDED(cold->GetSegmentCount(&cold_segments)) &&
           first_segments == cold_segments &&
           first_bounds.left == cold_bounds.left && first_bounds.top == cold_bounds.top &&
           first_bounds.right == cold_bounds.right && first_bounds.bottom == cold_bounds.bottom;
}

} // namespace

struct LyricsFrameTest {
    static bool CheckSplitPixels() {
        const HWND host = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 700, 240,
                                          nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!host) return false;
        const bool passed = [&] {
            LyricsWindow preview;
            if (!preview.CreatePreview(host)) return false;
            LyricTheme theme;
            theme.font_name = L"Segoe UI";
            theme.font_size_current = 64;
            theme.line_spacing = 1.15f;
            theme.highlight_enabled = false;
            theme.glow_enabled = false;
            theme.background_enabled = false;
            theme.text_current = theme.text_current_end = D2D1::ColorF(D2D1::ColorF::White);
            theme.outline = D2D1::ColorF(0, 0.0f);
            preview.SetTheme(theme);
            LyricData lyrics;
            if (!ParseLRC("[00:01.000]HHHH\n[00:04.000]Next\n", lyrics)) return false;
            preview.SetLyrics(lyrics);
            preview.SetPosition(4000, true);
            preview.m_display_effect.duration_ms = 330;
            auto& split = preview.m_display_effect.split.emplace();
            split.upper_x = 110;
            split.lower_x = -110;
            split.upper_y = -20;
            split.lower_y = 20;
            preview.m_line_fade_from = 0;
            preview.m_line_fade_active = true;

            const auto centers = [&](int elapsed) {
                preview.m_line_fade_elapsed_ms = elapsed;
                preview.Render();
                GdiFlush();
                std::array<double, 3> sums{};
                std::array<int, 2> counts{};
                DIBSECTION dib{};
                if (GetObjectW(preview.m_buffer_bmp, sizeof(dib), &dib) != sizeof(dib) ||
                    !dib.dsBm.bmBits) return sums;
                const auto* pixels = static_cast<const unsigned char*>(dib.dsBm.bmBits);
                for (int y = 0; y < dib.dsBm.bmHeight; ++y) {
                    const int half = y < dib.dsBm.bmHeight / 2 ? 0 : 1;
                    for (int x = 0; x < dib.dsBm.bmWidth; ++x) {
                        const auto* pixel = pixels + y * dib.dsBm.bmWidthBytes + 4 * x;
                        if (pixel[2] > 180) { sums[half] += x; ++counts[half]; ++sums[2]; }
                    }
                }
                for (size_t half = 0; half < counts.size(); ++half)
                    if (counts[half]) sums[half] /= counts[half];
                return sums;
            };

            const auto before = centers(0);
            const auto after = centers(200);
            split.angle = -8;
            const auto diagonal = centers(200);
            if (diagonal == after || diagonal[2] < before[2] * 0.8) return false;
            return before[0] > 0 && before[1] > 0 && after[0] > before[0] + 20 &&
                   after[1] > 0 && after[1] < before[1] - 20 &&
                   after[2] > before[2] * 0.8 && after[2] < before[2] * 1.2;
        }();
        DestroyWindow(host);
        return passed;
    }

    static bool Run() {
        LyricsWindow window;
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown**>(&window.m_dw_factory))))
            return false;
        window.CreateFonts();
        if (!CheckGlyphOutlineCache(window.m_dw_factory)) {
            std::cerr << "Glyph outline cache regression.\\n";
            return false;
        }

        LyricData lyrics;
        if (!ParseLRC("[00:01.000]<00:01.000>First<00:01.500> line\n"
                      "[00:01.000]Translation\n"
                      "[00:04.000]<00:04.000>Next<00:04.500> line\n", lyrics))
            return false;
        window.SetLyrics(lyrics);
        window.SetShowTranslation(true);
        window.SetSections({{1000, {L"Reverse", {}, kDefaultRevealEffect, true}},
                            {4000, {L"Fallback", {}, L"missing.reveal", false}}});
        window.SetPosition(1250, true);
        window.SetPlaying(false);

        constexpr int width = 600;
        constexpr int height = 160;
        const auto still = window.BuildFrameLayout(width, height);
        const auto repeated = window.BuildFrameLayout(width, height);
        if (still.count != 1 || !still.timed_highlight || !still.blocks[0].translation ||
            !still.blocks[0].reverse_style || still.blocks[0].line != 0 ||
            still.blocks[0].reveal->info.id != kDefaultRevealEffect ||
            still.blocks[0].elapsed_ms != 250 ||
            repeated.blocks[0].elapsed_ms != still.blocks[0].elapsed_ms ||
            !Near(repeated.blocks[0].original.top, still.blocks[0].original.top))
            return false;

        window.SetPosition(4300, true);
        const auto jumped = window.BuildFrameLayout(width, height);
        if (jumped.count != 1 || jumped.blocks[0].line != 1 ||
            jumped.blocks[0].elapsed_ms != 300 || jumped.blocks[0].reverse_style ||
            jumped.blocks[0].reveal != &window.m_reveal_effect)
            return false;

        window.m_display_effect = {};
        window.m_display_effect.duration_ms = 200;
        window.m_display_effect.out_x = -20;
        window.m_display_effect.in_x = 20;
        window.m_display_effect.draw_script = L"ellipse(0xFFFFFF, t, 0, 0, 2, 2)";
        window.m_line_fade_from = 0;
        window.m_line_fade_active = true;
        window.m_line_fade_elapsed_ms = 100;
        const auto fading = window.BuildFrameLayout(width, height);
        if (fading.count != 2 || fading.blocks[0].line != 0 || fading.blocks[1].line != 1 ||
            !fading.blocks[0].placement.emit_embers || fading.blocks[1].placement.emit_embers ||
            !Near(fading.blocks[0].placement.opacity, 0.5f) ||
            !Near(fading.blocks[0].placement.x, -10.0f) ||
            !Near(fading.blocks[1].placement.x, 10.0f))
            return false;

        std::vector<EffectDrawCommand> commands;
        if (!RunEffectDrawScript(fading.display->draw_script,
                                 {fading.script_progress, 100, 40, 0}, commands) ||
            commands.size() != 1 || commands[0].shape != EffectDrawCommand::Shape::Ellipse ||
            !Near(commands[0].opacity, 0.5f))
            return false;

        window.m_display_effect.duration_ms = 330;
        window.m_display_effect.split.emplace();
        const auto layout_at = [&](int ms) {
            window.m_line_fade_elapsed_ms = ms;
            return window.BuildFrameLayout(width, height);
        };
        const auto start = layout_at(0);
        const auto onset = layout_at(35);
        const auto parted = layout_at(75);
        const auto flying = layout_at(200);
        const auto exit = layout_at(280);
        const auto incoming = layout_at(305);
        const auto settled = layout_at(330);
        if (start.count != 1 || start.blocks[0].placement.split ||
            onset.blocks[0].placement.split || !parted.blocks[0].placement.split ||
            !flying.blocks[0].placement.split ||
            !(parted.blocks[0].placement.split->fragments[0].x > 0) ||
            !(flying.blocks[0].placement.split->fragments[0].x > parted.blocks[0].placement.split->fragments[0].x) ||
            !(flying.blocks[0].placement.split->fragments[1].y > 0) ||
            exit.count != 1 || !Near(exit.blocks[0].placement.opacity, 0.0f) ||
            !exit.blocks[0].placement.emit_embers ||
            incoming.count != 2 || !Near(incoming.blocks[1].placement.opacity, 0.5f) ||
            !incoming.blocks[1].placement.preview ||
            settled.count != 2 || settled.blocks[1].placement.preview ||
            !Near(settled.blocks[1].placement.opacity, 1.0f))
            return false;
        window.m_display_effect.split->impact_motion = true;
        const auto impact = layout_at(75);
        const auto& thrown = impact.blocks[0].placement.split->fragments;
        if (!(thrown[0].x > parted.blocks[0].placement.split->fragments[0].x * 2.0f) ||
            !(thrown[0].y < 0.0f && thrown[1].y > 0.0f))
            return false;
        window.m_display_effect.split.reset();
        window.m_display_effect.relay = true;
        window.m_current_line = 0;
        window.m_line_fade_from = -1;
        const auto relay = window.BuildFrameLayout(width, height);
        if (relay.count != 2 || relay.blocks[0].line != 0 || relay.blocks[1].line != 1 ||
            !relay.blocks[1].placement.preview)
            return false;

        Microsoft::WRL::ComPtr<IDWriteTextLayout> first, reused, resized, cleared;
        auto& cache = window.m_text_layouts;
        const auto get = [&](float w, IDWriteTextLayout** out) {
            return SUCCEEDED(cache.Get(window.m_dw_factory, window.m_fmt_current,
                                       L"First line", w, 40, out));
        };
        if (!get(200, first.GetAddressOf()) || !get(200, reused.GetAddressOf()) ||
            !get(201, resized.GetAddressOf()) || first.Get() != reused.Get() ||
            first.Get() == resized.Get())
            return false;
        cache.Clear();
        return get(200, cleared.GetAddressOf()) && first.Get() != cleared.Get();
    }
};

int main() {
    if (!LyricsFrameTest::Run() || !LyricsFrameTest::CheckSplitPixels()) {
        std::cerr << "Lyric frame or layout cache regression.\n";
        return 1;
    }
    std::cout << "Fixed-time lyric frames, clipped split pixels, effect commands and caches passed.\n";
}
