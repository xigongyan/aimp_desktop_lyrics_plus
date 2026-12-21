#include "lyrics_glyph_render.h"
#include "lyrics_effect_render.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <wrl/client.h>

namespace lyrics_render {

namespace {

struct HighlightSpan {
    float left;
    float right;
};

// Clip the original glyph geometry at the color boundary so DirectWrite
// shapes the text once and a moving edge can pass through a single glyph.
class GlyphGeometryRenderer final : public IDWriteTextRenderer {
public:
    GlyphGeometryRenderer(GlyphOutlineCache& outlines, ID2D1Factory* factory, ID2D1RenderTarget* target,
                          ID2D1SolidColorBrush* outline, ID2D1Brush* fill,
                          float stroke_width, ID2D1StrokeStyle* stroke_style,
                          ID2D1Brush* highlight, const std::vector<HighlightSpan>& played,
                          ID2D1LinearGradientBrush* fill_gradient,
                          ID2D1LinearGradientBrush* highlight_gradient,
                          const GlyphGlow& base_glow, const GlyphGlow& played_glow,
                          D2D1_COLOR_F played_outline, const RevealEffect& reveal_style, float glyph_duration,
                          unsigned& draw_script_budget, bool reverse_style, bool emit_glyph_effects)
        : m_outlines(outlines), m_factory(factory), m_target(target), m_outline(outline),
          m_fill(fill), m_stroke_width(stroke_width), m_stroke_style(stroke_style),
          m_highlight(highlight), m_played(played), m_fill_gradient(fill_gradient),
          m_highlight_gradient(highlight_gradient), m_base_glow(base_glow), m_played_glow(played_glow),
          m_played_outline(played_outline), m_reveal_style(reveal_style), m_glyph_duration(glyph_duration),
          m_draw_script_budget(draw_script_budget),
          m_style_reversed(reverse_style && highlight), m_emit_glyph_effects(emit_glyph_effects),
          m_unplayed_outline(outline->GetColor()) {}

    HRESULT WINAPI QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IDWritePixelSnapping) ||
            riid == __uuidof(IDWriteTextRenderer)) {
            *object = static_cast<IDWriteTextRenderer*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG WINAPI AddRef() override { return 1; }
    ULONG WINAPI Release() override { return 1; }

    HRESULT WINAPI IsPixelSnappingDisabled(void*, BOOL* disabled) override {
        if (!disabled) return E_POINTER;
        *disabled = FALSE;
        return S_OK;
    }
    HRESULT WINAPI GetCurrentTransform(void*, DWRITE_MATRIX* transform) override {
        if (!transform || !m_target) return E_POINTER;
        D2D1_MATRIX_3X2_F matrix = {};
        m_target->GetTransform(&matrix);
        transform->m11 = matrix._11;
        transform->m12 = matrix._12;
        transform->m21 = matrix._21;
        transform->m22 = matrix._22;
        transform->dx = matrix._31;
        transform->dy = matrix._32;
        return S_OK;
    }
    HRESULT WINAPI GetPixelsPerDip(void*, FLOAT* pixels_per_dip) override {
        if (!pixels_per_dip || !m_target) return E_POINTER;
        FLOAT dpi_x = 96.0f, dpi_y = 96.0f;
        m_target->GetDpi(&dpi_x, &dpi_y);
        *pixels_per_dip = dpi_x / 96.0f;
        return S_OK;
    }

    HRESULT WINAPI DrawGlyphRun(void*, FLOAT baseline_x, FLOAT baseline_y,
                                DWRITE_MEASURING_MODE,
                                const DWRITE_GLYPH_RUN* run,
                                const DWRITE_GLYPH_RUN_DESCRIPTION* description,
                                IUnknown*) override {
        if (!run || !run->fontFace) return E_INVALIDARG;
        if (!run->glyphCount) return S_OK;
        const bool gradient = m_fill_gradient || (m_highlight_gradient && !m_played.empty());
        if ((!gradient && m_played.empty()) || !run->glyphAdvances || run->isSideways)
            return DrawGlyphOutline(*run, 0, run->glyphCount, baseline_x, baseline_y);

        // Keep marks and ligatures in their shaped cluster. The baseline
        // advances in logical glyph order, even in a right-to-left run.
        std::vector<bool> cluster_starts;
        if (description && description->clusterMap) {
            cluster_starts.resize(run->glyphCount);
            for (UINT32 i = 0; i < description->stringLength; ++i) {
                const auto index = description->clusterMap[i];
                if (index < run->glyphCount) cluster_starts[index] = true;
            }
        }
        const float direction = (run->bidiLevel & 1) ? -1.0f : 1.0f;
        UINT32 start = 0;
        while (start < run->glyphCount) {
            UINT32 end = start + 1;
            while (end < run->glyphCount && !cluster_starts.empty() && !cluster_starts[end])
                ++end;
            float next_baseline_x = baseline_x;
            for (UINT32 glyph = start; glyph < end; ++glyph)
                next_baseline_x += direction * run->glyphAdvances[glyph];
            const HighlightSpan cell{(std::min)(baseline_x, next_baseline_x),
                                     (std::max)(baseline_x, next_baseline_x)};
            const HRESULT hr = DrawGlyphOutline(*run, start, end - start, baseline_x, baseline_y,
                                                cell.right > cell.left ? &cell : nullptr);
            if (FAILED(hr)) return hr;
            baseline_x = next_baseline_x;
            start = end;
        }
        return S_OK;
    }

    HRESULT WINAPI DrawUnderline(void*, FLOAT, FLOAT,
                                 const DWRITE_UNDERLINE*, IUnknown*) override {
        return S_OK;
    }
    HRESULT WINAPI DrawStrikethrough(
        void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override {
        return S_OK;
    }
    HRESULT WINAPI DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*,
                                    BOOL, BOOL, IUnknown*) override {
        return S_OK;
    }

private:
    HRESULT DrawGlyphOutline(const DWRITE_GLYPH_RUN& run, UINT32 start, UINT32 count,
                             float baseline_x, float baseline_y, const HighlightSpan* cell = nullptr) {
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
        HRESULT hr = m_outlines.Get(m_factory, run, start, count, &path);
        if (FAILED(hr)) return hr;

        Microsoft::WRL::ComPtr<ID2D1TransformedGeometry> translated;
        const auto translation = D2D1::Matrix3x2F::Translation(baseline_x, baseline_y);
        hr = m_factory->CreateTransformedGeometry(path.Get(), translation, &translated);
        if (SUCCEEDED(hr)) DrawColoredGlyphs(translated.Get(), cell);
        return hr;
    }

    void DrawPalette(ID2D1Geometry* geometry, bool played) {
        if (m_style_reversed) played = !played;
        ID2D1Brush* fill = played ? m_highlight : m_fill;
        const auto& glow = played ? m_played_glow : m_base_glow;
        if (glow.radius > 0.0f) {
            ID2D1Brush* glow_brush = fill;
            if (glow.color) {
                if (!m_glow_brush) m_target->CreateSolidColorBrush(*glow.color, &m_glow_brush);
                if (m_glow_brush) {
                    m_glow_brush->SetColor(*glow.color);
                    glow_brush = m_glow_brush.Get();
                }
            }
            const float opacity = fill->GetOpacity();
            const float original_opacity = glow_brush->GetOpacity();
            constexpr float halo_opacity[] = {0.0f, 0.46f, 0.22f, 0.105f, 0.045f};
            for (int layer = 4; layer > 0; --layer) {
                glow_brush->SetOpacity(opacity * halo_opacity[layer]);
                m_target->DrawGeometry(geometry, glow_brush,
                    m_stroke_width + glow.radius * (layer + 1) * 0.4f, m_stroke_style);
            }
            glow_brush->SetOpacity(original_opacity);
        }
        m_outline->SetColor(played ? m_played_outline : m_unplayed_outline);
        m_target->DrawGeometry(geometry, m_outline, m_stroke_width, m_stroke_style);
        m_target->FillGeometry(geometry, fill);
    }

    void DrawMasked(ID2D1Geometry* geometry, bool played, const D2D1_RECT_F& bounds,
                    ID2D1Brush* mask, float opacity = 1.0f) {
        m_target->PushLayer(D2D1::LayerParameters(bounds, nullptr,
            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::Matrix3x2F::Identity(),
            opacity, mask), m_reveal_layer.Get());
        DrawPalette(geometry, played);
        m_target->PopLayer();
    }

    bool PrepareLinearMask() {
        if (m_linear_mask) return true;
        constexpr D2D1_GRADIENT_STOP stops[] = {{0.0f, {1, 1, 1, 1}}, {1.0f, {1, 1, 1, 0}}};
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> gradient;
        return SUCCEEDED(m_target->CreateGradientStopCollection(stops, 2, &gradient)) &&
            SUCCEEDED(m_target->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(), D2D1::Point2F(1, 0)),
                gradient.Get(), &m_linear_mask));
    }

    bool PrepareInkMasks() {
        for (int i = 0; i < 2; ++i) {
            if (m_ink_masks[i]) continue;
            const float inside = static_cast<float>(i);
            const D2D1_GRADIENT_STOP stops[] = {
                {0.0f, {1, 1, 1, inside}}, {m_reveal_style.solid, {1, 1, 1, inside}}, {1.0f, {1, 1, 1, 1.0f - inside}}
            };
            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> gradient;
            if (FAILED(m_target->CreateGradientStopCollection(stops, 3, &gradient)) ||
                FAILED(m_target->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(
                    D2D1::Point2F(), D2D1::Point2F(), 1, 1), gradient.Get(), &m_ink_masks[i])))
                return false;
        }
        return true;
    }

    bool DrawAnimatedGlyph(ID2D1Geometry* geometry, const D2D1_RECT_F& bounds,
                           const D2D1_RECT_F& ink, float progress) {
        if (!m_reveal_layer && FAILED(m_target->CreateLayer(&m_reveal_layer))) return false;
        if (m_reveal_style.mask == RevealMask::Fade) {
            DrawMasked(geometry, false, bounds, nullptr, 1.0f - progress);
            DrawMasked(geometry, true, bounds, nullptr, progress);
            return true;
        }

        const float width = (std::max)(1.0f, ink.right - ink.left);
        const float height = (std::max)(1.0f, ink.bottom - ink.top);
        if (m_reveal_style.mask == RevealMask::Radial) {
            if (!PrepareInkMasks()) return false;
            const auto center = D2D1::Point2F(ink.left + width * 0.5f, ink.top + height * 0.5f);
            // Reach the corners of the glyph and its halo at the end of the reveal.
            const float radius = m_reveal_style.radius * progress;
            const float radius_x = (width + (bounds.right - bounds.left - width) * progress) * radius;
            const float radius_y = (height + (bounds.bottom - bounds.top - height) * progress) * radius;
            for (int i = 0; i < 2; ++i) {
                auto* mask = m_ink_masks[i].Get();
                mask->SetCenter(center);
                mask->SetRadiusX(radius_x);
                mask->SetRadiusY(radius_y);
                DrawMasked(geometry, i != 0, bounds, mask);
            }
            return true;
        }

        if (!PrepareLinearMask()) return false;
        const float dx = width * m_reveal_style.dx;
        const float dy = height * m_reveal_style.dy;
        const auto origin = D2D1::Point2F(
            dx < 0.0f ? ink.right : ink.left, dy < 0.0f ? ink.bottom : ink.top);
        const float feather = m_reveal_style.feather;
        const auto point = [&](float phase) {
            return D2D1::Point2F(origin.x + dx * phase, origin.y + dy * phase);
        };
        // Move the entire feather through the glyph by the time it finishes.
        const float edge = progress * (1.0f + 2.0f * feather) - feather;
        const auto start = point(edge - feather);
        const auto end = point(edge + feather);
        m_linear_mask->SetStartPoint(end);
        m_linear_mask->SetEndPoint(start);
        DrawMasked(geometry, false, bounds, m_linear_mask.Get());
        m_linear_mask->SetStartPoint(start);
        m_linear_mask->SetEndPoint(end);
        DrawMasked(geometry, true, bounds, m_linear_mask.Get());

        if (m_reveal_style.accent > 0.0f) {
            if (!m_sweep_brush)
                m_target->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &m_sweep_brush);
            if (m_sweep_brush) {
                const float x = point(edge).x;
                const float half_width = std::clamp(width * 0.09f, 1.0f, 3.0f);
                m_sweep_brush->SetOpacity(m_highlight->GetOpacity() * m_reveal_style.accent * 4.0f *
                                           progress * (1.0f - progress));
                m_target->PushAxisAlignedClip(D2D1::RectF(x - half_width, bounds.top,
                    x + half_width, bounds.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
                m_target->FillGeometry(geometry, m_sweep_brush.Get());
                m_target->PopAxisAlignedClip();
            }
        }
        return true;
    }

    void DrawColoredGlyphs(ID2D1Geometry* geometry, const HighlightSpan* cell) {
        const auto glyph = m_glyph_ordinal++;
        const auto emit = [&](float fraction, const D2D1_RECT_F& bounds) {
            if (!m_emit_glyph_effects || fraction <= 0.0f || fraction >= 1.0f) return;
            const float scale = m_stroke_width * 0.5f;
            EffectDrawFrame frame{fraction, (bounds.right - bounds.left) / scale,
                (bounds.bottom - bounds.top) / scale, glyph, m_style_reversed};
            frame.glyph_ms = m_glyph_duration;
            DrawEffectScript(m_factory, m_target, m_outline, m_reveal_style.draw_script,
                             bounds, frame, scale, m_draw_script_budget);
            if (!m_reveal_style.embers) return;
            const auto& effect = *m_reveal_style.embers;
            const float duration = std::min(m_glyph_duration, effect.lifetime_ms * 1.24f);
            DrawScriptedParticles(m_target, m_outline, effect, bounds,
                       bounds.right - bounds.left, glyph, duration,
                       duration * fraction, m_stroke_width * 0.5f);
        };
        auto draw = [&](bool played) { DrawPalette(geometry, played); };
        if (!m_fill_gradient && !m_highlight_gradient && m_played.empty()) {
            draw(false);
            return;
        }

        D2D1_RECT_F bounds = {};
        if (FAILED(geometry->GetBounds(nullptr, &bounds)) || bounds.bottom <= bounds.top) return;
        const auto position_gradient = [&](ID2D1LinearGradientBrush* brush) {
            if (!brush) return;
            brush->SetStartPoint(D2D1::Point2F(bounds.left, bounds.top));
            brush->SetEndPoint(D2D1::Point2F(bounds.left, bounds.bottom));
        };
        position_gradient(m_fill_gradient);
        position_gradient(m_highlight_gradient);
        if (m_played.empty()) {
            draw(false);
            return;
        }
        const float padding = m_stroke_width + (std::max)(m_base_glow.radius, m_played_glow.radius) + 1.0f;
        const float left = bounds.left - padding;
        const float right = bounds.right + padding;
        float particle_progress = 0.0f;
        if (cell && (m_reveal_style.mask != RevealMask::Clip || m_reveal_style.embers || !m_reveal_style.draw_script.empty())) {
            float played_width = 0.0f;
            float previous_edge = cell->left - (std::numeric_limits<float>::max)();
            for (const auto& span : m_played) {
                if (span.left >= cell->right) break;
                if (span.right <= cell->left) previous_edge = span.right;
                played_width += (std::max)(0.0f, (std::min)(span.right, cell->right) -
                                                (std::max)(span.left, cell->left));
            }
            const float width = cell->right - cell->left;
            if (played_width <= 0.0f && width > 0.0f && !m_reveal_style.preview_script.Empty()) {
                const float distance = (cell->left - previous_edge) / width;
                if (distance > 0.0f && distance < m_reveal_style.preview_distance) {
                    const float proximity = 1.0f - distance / m_reveal_style.preview_distance;
                    const float preview = m_reveal_style.preview_script.Evaluate(proximity, 0.0f);
                    if (preview > 0.0f &&
                        DrawAnimatedGlyph(geometry, D2D1::RectF(left, bounds.top - padding,
                            right, bounds.bottom + padding), bounds, preview)) return;
                }
            }
            if (m_reveal_style.mask == RevealMask::Step ||
                played_width <= 0.0f || played_width >= width - 0.01f) {
                draw(played_width > 0.0f);
                emit(width > 0.0f ? played_width / width : 0.0f, bounds);
                return;
            }
            const auto layer_bounds = D2D1::RectF(left, bounds.top - padding,
                                                   right, bounds.bottom + padding);
            const float fraction = played_width / width;
            particle_progress = fraction;
            if (m_reveal_style.mask != RevealMask::Clip) {
                const float scripted = m_reveal_style.script.Evaluate(fraction, fraction);
                if (scripted <= 0.0f || scripted >= 1.0f) {
                    draw(scripted >= 1.0f);
                    emit(fraction, bounds);
                    return;
                }
                if (DrawAnimatedGlyph(geometry, layer_bounds, bounds, scripted)) {
                    emit(fraction, bounds);
                    return;
                }
            }
        }
        const auto draw_slice = [&](float from, float to, bool played) {
            if (to <= from) return;
            if (from <= left && to >= right) {
                draw(played);
                return;
            }
            m_target->PushAxisAlignedClip(
                D2D1::RectF(from, bounds.top - padding, to, bounds.bottom + padding),
                D2D1_ANTIALIAS_MODE_ALIASED);
            draw(played);
            m_target->PopAxisAlignedClip();
        };

        float position = left;
        for (const auto& span : m_played) {
            float span_left = span.left;
            float span_right = span.right;
            if (cell) {
                // Decide ownership by the shaped advance box, so italic
                // overhangs and glow cannot inherit a neighboring glyph's color.
                constexpr float snap_tolerance = 0.5f;
                if (span_right <= cell->left + snap_tolerance) continue;
                if (span_left >= cell->right - snap_tolerance) break;
                if (span_left <= cell->left + snap_tolerance) span_left = left;
                if (span_right >= cell->right - snap_tolerance) span_right = right;
            }
            if (span_right <= position) continue;
            if (span_left >= right) break;
            const float start = (std::max)(position, span_left);
            const float end = (std::min)(right, span_right);
            draw_slice(position, start, false);
            draw_slice(start, end, true);
            position = end;
        }
        draw_slice(position, right, false);
        emit(particle_progress, bounds);
    }

    GlyphOutlineCache& m_outlines;
    ID2D1Factory* m_factory;
    ID2D1RenderTarget* m_target;
    ID2D1SolidColorBrush* m_outline;
    ID2D1Brush* m_fill;
    float m_stroke_width;
    ID2D1StrokeStyle* m_stroke_style;
    ID2D1Brush* m_highlight;
    const std::vector<HighlightSpan>& m_played;
    ID2D1LinearGradientBrush* m_fill_gradient;
    ID2D1LinearGradientBrush* m_highlight_gradient;
    GlyphGlow m_base_glow;
    GlyphGlow m_played_glow;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_glow_brush;
    D2D1_COLOR_F m_played_outline;
    const RevealEffect& m_reveal_style;
    float m_glyph_duration;
    unsigned& m_draw_script_budget;
    bool m_style_reversed;
    bool m_emit_glyph_effects;
    uint32_t m_glyph_ordinal = 0;
    D2D1_COLOR_F m_unplayed_outline;
    Microsoft::WRL::ComPtr<ID2D1Layer> m_reveal_layer;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> m_linear_mask;
    Microsoft::WRL::ComPtr<ID2D1RadialGradientBrush> m_ink_masks[2];
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_sweep_brush;
};

std::vector<HighlightSpan> MeasurePlayedSpans(IDWriteTextLayout* layout, UINT32 length,
    const D2D1_RECT_F& rect, const std::vector<LyricWord>& words, int64_t elapsed_ms,
    float line_duration) {
    std::vector<HighlightSpan> spans;
    DWRITE_TEXT_METRICS metrics = {};
    if (FAILED(layout->GetMetrics(&metrics))) return spans;

    // Map timed text ranges to visual positions, including font fallback,
    // ligatures, and mixed reading directions. A partially played range
    // consumes a fraction of its measured width.
    std::vector<DWRITE_HIT_TEST_METRICS> hits(4);
    auto add_range = [&](DWRITE_TEXT_RANGE range, float progress) {
        if (range.length == 0 || progress <= 0.0f) return;
        UINT32 count = 0;
        auto hit_test = [&] {
            return layout->HitTestTextRange(range.startPosition, range.length,
                rect.left, rect.top, hits.data(), static_cast<UINT32>(hits.size()), &count);
        };
        HRESULT hr = hit_test();
        if (hr == E_NOT_SUFFICIENT_BUFFER) {
            hits.resize(count);
            hr = hit_test();
        }
        if (FAILED(hr)) return;
        float width = 0.0f;
        for (UINT32 i = 0; i < count; ++i) width += hits[i].width;
        float remaining = width * progress;
        for (UINT32 i = 0; i < count && remaining > 0.0f; ++i) {
            const auto& hit = hits[i];
            const float painted = (std::min)(hit.width, remaining);
            if (painted <= 0.0f) continue;
            const float left = hit.left;
            const float right = hit.left + painted;
            // Include overhang from italic glyphs or strokes at the row edges.
            const bool at_left = left <= rect.left + metrics.left + 0.01f;
            const bool at_right = right >= rect.left + metrics.left +
                metrics.widthIncludingTrailingWhitespace - 0.01f;
            spans.push_back({at_left ? -(std::numeric_limits<float>::max)() : left,
                             at_right ? (std::numeric_limits<float>::max)() : right});
            remaining -= painted;
        }
    };

    if (words.empty()) {
        add_range({0, length}, std::clamp(static_cast<float>(elapsed_ms) / line_duration,
                                          0.0f, 1.0f));
    } else {
        DWRITE_TEXT_RANGE complete = {};
        for (const auto& word : words) {
            const float start = static_cast<float>(word.offset_ms);
            const float end = word.end_offset_ms
                ? static_cast<float>(*word.end_offset_ms) : line_duration;
            const float progress = std::clamp((static_cast<float>(elapsed_ms) - start) /
                                               (std::max)(1.0f, end - start), 0.0f, 1.0f);
            if (progress == 1.0f) {
                if (complete.length && complete.startPosition + complete.length != word.start) {
                    add_range(complete, 1.0f);
                    complete.length = 0;
                }
                if (!complete.length) complete.startPosition = word.start;
                complete.length += word.length;
            } else {
                add_range(complete, 1.0f);
                complete.length = 0;
                add_range({word.start, word.length}, progress);
            }
        }
        add_range(complete, 1.0f);
    }
    std::sort(spans.begin(), spans.end(), [](const auto& a, const auto& b) {
        return a.left < b.left;
    });
    size_t span_count = 0;
    for (const auto& span : spans) {
        if (span_count && span.left <= spans[span_count - 1].right) {
            auto& previous = spans[span_count - 1];
            previous.right = (std::max)(previous.right, span.right);
        } else {
            spans[span_count++] = span;
        }
    }
    spans.resize(span_count);
    return spans;
}

} // namespace

float MeasureTextWidth(IDWriteFactory* dw, IDWriteTextFormat* fmt,
                              const std::wstring& text) {
    if (!dw || !fmt || text.empty()) return 0.0f;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dw->CreateTextLayout(text.c_str(), (UINT32)text.size(), fmt,
                                    10000.0f, 100.0f, &layout)))
        return 0.0f;
    DWRITE_TEXT_METRICS tm = {};
    layout->GetMetrics(&tm);
    layout->Release();
    return tm.widthIncludingTrailingWhitespace;
}


D2D1_RECT_F MeasureTextInk(TextLayoutCache& layouts, IDWriteFactory* factory, IDWriteTextFormat* format,
                          const std::wstring& text, const D2D1_RECT_F& rect) {
    if (!factory || !format || text.empty()) return rect;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    if (FAILED(layouts.Get(factory, format, text, rect.right - rect.left, rect.bottom - rect.top,
                           layout.GetAddressOf()))) return rect;
    DWRITE_OVERHANG_METRICS overhang{};
    if (FAILED(layout->GetOverhangMetrics(&overhang))) return rect;
    const auto ink = D2D1::RectF(rect.left - overhang.left, rect.top - overhang.top,
                                rect.right + overhang.right, rect.bottom + overhang.bottom);
    return ink.left < ink.right && ink.top < ink.bottom ? ink : rect;
}

HRESULT DrawTextAsGeometry(TextLayoutCache& layouts, GlyphOutlineCache& outlines,
                           IDWriteFactory* dwrite, ID2D1Factory* d2d,
                           ID2D1RenderTarget* target,
                           const std::wstring& text, IDWriteTextFormat* format,
                           const D2D1_RECT_F& rect, ID2D1SolidColorBrush* outline,
                           ID2D1Brush* fill, float stroke_width, ID2D1StrokeStyle* stroke_style,
                           ID2D1Brush* highlight, ID2D1LinearGradientBrush* fill_gradient,
                           ID2D1LinearGradientBrush* highlight_gradient,
                           const std::vector<LyricWord>* words, int64_t elapsed_ms,
                           float line_duration, D2D1_COLOR_F played_outline,
                           const GlyphGlow& base_glow, const GlyphGlow& played_glow,
                           const RevealEffect& reveal_style, unsigned& draw_script_budget, bool reverse_style,
                           bool emit_glyph_effects) {
    if (!dwrite || !d2d || !target || !format || text.empty()) return S_OK;
    const FLOAT width = (std::max)(0.0f, rect.right - rect.left);
    const FLOAT height = (std::max)(0.0f, rect.bottom - rect.top);
    IDWriteTextLayout* layout = nullptr;
    HRESULT hr = layouts.Get(dwrite, format, text, width, height, &layout);
    if (SUCCEEDED(hr)) {
        const auto spans = highlight && words
            ? MeasurePlayedSpans(layout, static_cast<UINT32>(text.size()),
                                 rect, *words, elapsed_ms, line_duration)
            : std::vector<HighlightSpan>{};
        GlyphGeometryRenderer renderer(outlines, d2d, target, outline, fill, stroke_width, stroke_style,
                                       highlight, spans, fill_gradient, highlight_gradient,
                                       base_glow, played_glow, played_outline, reveal_style,
                                       std::max(1.0f, line_duration / static_cast<float>(text.size())),
                                       draw_script_budget, reverse_style, emit_glyph_effects);
        hr = layout->Draw(nullptr, &renderer, rect.left, rect.top);
        layout->Release();
    }
    return hr;
}

} // namespace lyrics_render
