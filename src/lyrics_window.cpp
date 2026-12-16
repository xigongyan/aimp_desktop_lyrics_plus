#include "effect_draw_script.h"
#include "lyrics_window.h"

#include <algorithm>
#include <cmath>
#include <d2d1effects.h>
#include <dxgi.h>
#include <mmsystem.h>
#include <limits>
#include <winternl.h>
#include <vector>
#include <windowsx.h>
#include <wrl/client.h>

#pragma comment(lib, "msimg32.lib")   // AlphaBlend
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "winmm.lib")

namespace {

using AnimationClock = std::chrono::steady_clock;
constexpr auto kAnimationFramePeriod = std::chrono::nanoseconds(1'000'000'000 / 60);
constexpr UINT kAnimationFrameMessage = WM_APP + 1;
constexpr UINT kDockFrameMessage = WM_APP + 2;
constexpr int kMinimumDockWidth = 280;

ULONGLONG AnimationTimeMs() {
    return static_cast<ULONGLONG>(std::chrono::duration_cast<std::chrono::milliseconds>(
        AnimationClock::now().time_since_epoch()).count());
}

void CALLBACK PostAnimationFrame(UINT timer, UINT, DWORD_PTR window, DWORD_PTR, DWORD_PTR) {
    PostMessageW(reinterpret_cast<HWND>(window), kAnimationFrameMessage, timer, 0);
}

void CALLBACK PostDockFrame(UINT timer, UINT, DWORD_PTR window, DWORD_PTR, DWORD_PTR) {
    PostMessageW(reinterpret_cast<HWND>(window), kDockFrameMessage, timer, 0);
}

bool IsWindows7Runtime() {
    using RtlGetVersionProc = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto rtl_get_version = ntdll ? reinterpret_cast<RtlGetVersionProc>(
        GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
    RTL_OSVERSIONINFOW version = {};
    version.dwOSVersionInfoSize = sizeof(version);
    if (rtl_get_version && rtl_get_version(&version) == 0)
        return version.dwMajorVersion == 6 && version.dwMinorVersion == 1;

    // RtlGetVersion is present on every supported system.  Keep a conservative
    // fallback for unusual compatibility environments.
    OSVERSIONINFOW legacy = {};
    legacy.dwOSVersionInfoSize = sizeof(legacy);
#pragma warning(push)
#pragma warning(disable: 4996)
    if (GetVersionExW(&legacy))
        return legacy.dwMajorVersion == 6 && legacy.dwMinorVersion == 1;
#pragma warning(pop)
    return false;
}

struct HighlightSpan {
    float left;
    float right;
};

struct GlyphGlow {
    std::optional<D2D1_COLOR_F> color;
    float radius;
};

void DrawEffectScript(ID2D1Factory* factory, ID2D1RenderTarget* target,
                      ID2D1SolidColorBrush* brush, const std::wstring& script,
                      const D2D1_RECT_F& bounds, const EffectDrawFrame& frame, float scale,
                      unsigned& remaining_scripts) {
    if (!brush || script.empty() || remaining_scripts == 0) return;
    --remaining_scripts;
    std::vector<EffectDrawCommand> commands;
    if (!RunEffectDrawScript(script, frame, commands)) return;
    const float cx = (bounds.left + bounds.right) * 0.5f;
    const float cy = (bounds.top + bounds.bottom) * 0.5f;
    const auto previous_color = brush->GetColor();
    const auto previous_opacity = brush->GetOpacity();
    const auto point = [&](const auto& coordinates, unsigned i) {
        return D2D1::Point2F(cx + coordinates[i] * scale, cy + coordinates[i + 1] * scale);
    };
    for (const auto& cmd : commands) {
        brush->SetColor(D2D1::ColorF(cmd.rgb));
        brush->SetOpacity(cmd.opacity);
        const auto& coords = cmd.coordinates;
        switch (cmd.shape) {
        case EffectDrawCommand::Shape::Ellipse:
            target->FillEllipse(D2D1::Ellipse(point(coords, 0), coords[2] * scale, coords[3] * scale), brush);
            break;
        case EffectDrawCommand::Shape::Ring:
            target->DrawEllipse(D2D1::Ellipse(point(coords, 0), coords[2] * scale, coords[3] * scale),
                                brush, cmd.stroke * scale);
            break;
        case EffectDrawCommand::Shape::Line:
            target->DrawLine(point(coords, 0), point(coords, 2), brush, cmd.stroke * scale);
            break;
        case EffectDrawCommand::Shape::Polygon: {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) break;
            sink->BeginFigure(point(coords, 0), D2D1_FIGURE_BEGIN_FILLED);
            for (unsigned i = 1; i < cmd.points; ++i) sink->AddLine(point(coords, i * 2));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            if (SUCCEEDED(sink->Close())) target->FillGeometry(path.Get(), brush);
            break;
        }
        }
    }
    brush->SetColor(previous_color);
    brush->SetOpacity(previous_opacity);
}

void DrawScriptedParticles(ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, const EmberEffect& effect,
                const D2D1_RECT_F& text_rect, float text_width, uint32_t seed,
                float duration, float elapsed, float dpi_scale) {
    if (!brush || !effect.program || text_width <= 0.0f || duration <= 0.0f) return;
    const float center_x = (text_rect.left + text_rect.right) * 0.5f;
    const float text_height = text_rect.bottom - text_rect.top;
    // Derive positions from the outgoing line and elapsed time. Paused
    // frames are identical, and ending or seeking a transition drops its particles.
    seed ^= 0x9e3779b9u;
    const auto random = [&] {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / 16777216.0f;
    };
    const auto hot = D2D1::ColorF(effect.hot_color);
    const auto ash = D2D1::ColorF(effect.ash_color);
    const auto previous_color = brush->GetColor();
    const auto previous_opacity = brush->GetOpacity();
    const auto& program = *effect.program;
    const bool centered = program.centered;
    for (int i = 0; i < effect.count; ++i) {
        const float stagger = random() * duration * 0.24f;
        const float spread_x = (random() - 0.5f) * text_width;
        const float spread_y = (0.30f + random() * 0.40f) * text_height;
        const float birth = centered ? 0.0f : stagger;
        const float origin_x = center_x + (centered ? 0.0f : spread_x);
        const float origin_y = text_rect.top + (centered ? text_height * 0.5f : spread_y);
        random();
        random();
        const float size = effect.size * (0.5f + random() * 0.8f);
        const float lifetime = (std::min)(static_cast<float>(effect.lifetime_ms), duration - birth);
        const float age = (elapsed - birth) / lifetime;
        if (age <= 0.0f || age >= 1.0f) continue;
        const float index = static_cast<float>(i) / std::max(1, effect.count - 1);
        const float variation = static_cast<float>((seed ^ (seed >> 16)) & 0xffffu) / 65535.0f;
        const float dx = std::clamp(program.x.EvaluateParticle(age, index, variation, 0.0f), -512.0f, 512.0f);
        const float dy = std::clamp(program.y.EvaluateParticle(age, index, variation, 0.0f), -512.0f, 512.0f);
        const float scale = std::clamp(program.size.EvaluateParticle(age, index, variation, 1.0f), 0.0f, 3.0f);
        const float alpha = std::clamp(program.opacity.EvaluateParticle(age, index, variation, 0.0f), 0.0f, 1.0f);
        const float color = std::clamp(program.color.EvaluateParticle(age, index, variation, 0.0f), 0.0f, 1.0f);
        if (alpha <= 0.0f || scale <= 0.0f) continue;
        const auto position = D2D1::Point2F(origin_x + dx * dpi_scale, origin_y + dy * dpi_scale);
        const float radius = (centered ? effect.size : size) * dpi_scale * scale;
        brush->SetColor(D2D1::ColorF(
            hot.r + (ash.r - hot.r) * color, hot.g + (ash.g - hot.g) * color,
            hot.b + (ash.b - hot.b) * color));
        brush->SetOpacity(alpha * 0.22f);
        target->FillEllipse(D2D1::Ellipse(position, radius * 2.2f, radius * 2.2f), brush);
        brush->SetOpacity(alpha);
        target->FillEllipse(D2D1::Ellipse(position, radius, radius * 0.8f), brush);
    }
    brush->SetColor(previous_color);
    brush->SetOpacity(previous_opacity);
}

// Clip the original glyph geometry at the color boundary so DirectWrite
// shapes the text once and a moving edge can pass through a single glyph.
class GlyphGeometryRenderer final : public IDWriteTextRenderer {
public:
    GlyphGeometryRenderer(ID2D1Factory* factory, ID2D1RenderTarget* target,
                          ID2D1SolidColorBrush* outline, ID2D1Brush* fill,
                          float stroke_width, ID2D1StrokeStyle* stroke_style,
                          ID2D1Brush* highlight, const std::vector<HighlightSpan>& played,
                          ID2D1LinearGradientBrush* fill_gradient,
                          ID2D1LinearGradientBrush* highlight_gradient,
                          const GlyphGlow& base_glow, const GlyphGlow& played_glow,
                          D2D1_COLOR_F played_outline, const RevealEffect& reveal_style, float glyph_duration,
                          unsigned& draw_script_budget, bool reverse_style)
        : m_factory(factory), m_target(target), m_outline(outline),
          m_fill(fill), m_stroke_width(stroke_width), m_stroke_style(stroke_style),
          m_highlight(highlight), m_played(played), m_fill_gradient(fill_gradient),
          m_highlight_gradient(highlight_gradient), m_base_glow(base_glow), m_played_glow(played_glow),
          m_played_outline(played_outline), m_reveal_style(reveal_style), m_glyph_duration(glyph_duration),
          m_draw_script_budget(draw_script_budget),
          m_style_reversed(reverse_style && highlight),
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
        ID2D1PathGeometry* path = nullptr;
        HRESULT hr = m_factory->CreatePathGeometry(&path);
        if (FAILED(hr)) return hr;

        ID2D1GeometrySink* sink = nullptr;
        hr = path->Open(&sink);
        if (SUCCEEDED(hr)) {
            hr = run.fontFace->GetGlyphRunOutline(
                run.fontEmSize, run.glyphIndices + start,
                run.glyphAdvances ? run.glyphAdvances + start : nullptr,
                run.glyphOffsets ? run.glyphOffsets + start : nullptr,
                count, run.isSideways, (run.bidiLevel & 1) != 0, sink);
            const HRESULT close_hr = sink->Close();
            if (SUCCEEDED(hr)) hr = close_hr;
            sink->Release();
        }

        ID2D1TransformedGeometry* translated = nullptr;
        if (SUCCEEDED(hr)) {
            const D2D1_MATRIX_3X2_F translation =
                D2D1::Matrix3x2F::Translation(baseline_x, baseline_y);
            hr = m_factory->CreateTransformedGeometry(path, translation,
                                                       &translated);
        }
        if (SUCCEEDED(hr)) DrawColoredGlyphs(translated, cell);
        if (translated) translated->Release();
        path->Release();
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
            if (fraction <= 0.0f || fraction >= 1.0f) return;
            const float scale = m_stroke_width * 0.5f;
            DrawEffectScript(m_factory, m_target, m_outline, m_reveal_style.draw_script,
                bounds, {fraction, (bounds.right - bounds.left) / scale,
                         (bounds.bottom - bounds.top) / scale, glyph, m_style_reversed}, scale, m_draw_script_budget);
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

HRESULT DrawTextAsGeometry(IDWriteFactory* dwrite, ID2D1Factory* d2d,
                           ID2D1RenderTarget* target,
                           const std::wstring& text, IDWriteTextFormat* format,
                           const D2D1_RECT_F& rect, ID2D1SolidColorBrush* outline,
                           ID2D1Brush* fill, float stroke_width, ID2D1StrokeStyle* stroke_style,
                           ID2D1Brush* highlight, ID2D1LinearGradientBrush* fill_gradient,
                           ID2D1LinearGradientBrush* highlight_gradient,
                           const std::vector<LyricWord>* words, int64_t elapsed_ms,
                           float line_duration, D2D1_COLOR_F played_outline,
                           const GlyphGlow& base_glow, const GlyphGlow& played_glow,
                           const RevealEffect& reveal_style, unsigned& draw_script_budget, bool reverse_style = false) {
    if (!dwrite || !d2d || !target || !format || text.empty()) return S_OK;
    const FLOAT width = (std::max)(0.0f, rect.right - rect.left);
    const FLOAT height = (std::max)(0.0f, rect.bottom - rect.top);
    IDWriteTextLayout* layout = nullptr;
    HRESULT hr = dwrite->CreateTextLayout(text.c_str(),
                                          static_cast<UINT32>(text.size()),
                                          format, width, height, &layout);
    if (SUCCEEDED(hr)) {
        const auto spans = highlight && words
            ? MeasurePlayedSpans(layout, static_cast<UINT32>(text.size()),
                                 rect, *words, elapsed_ms, line_duration)
            : std::vector<HighlightSpan>{};
        GlyphGeometryRenderer renderer(d2d, target, outline, fill, stroke_width, stroke_style,
                                       highlight, spans, fill_gradient, highlight_gradient,
                                       base_glow, played_glow, played_outline, reveal_style,
                                       std::max(1.0f, line_duration / static_cast<float>(text.size())),
                                       draw_script_budget, reverse_style);
        hr = layout->Draw(nullptr, &renderer, rect.left, rect.top);
        layout->Release();
    }
    return hr;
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

// RAII guard: serializes rendering/state access between AIMP's callback
// thread and the window's animation-timer thread.
class RenderLock {
    CRITICAL_SECTION& cs;
public:
    explicit RenderLock(CRITICAL_SECTION& c) : cs(c) { EnterCriticalSection(&cs); }
    ~RenderLock() { LeaveCriticalSection(&cs); }
};

static const wchar_t* kClassName = L"AimpLyricOverlayWindow";

bool LyricsWindow::Create(int width, int height) {
    if (m_hwnd) return true;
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
// Data
// ---------------------------------------------------------------------------

void LyricsWindow::SetLyrics(const LyricData& data) {
    RenderLock lock(m_render_cs);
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

static float MeasureTextWidth(IDWriteFactory* dw, IDWriteTextFormat* fmt,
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

void LyricsWindow::SetTheme(const LyricTheme& theme) {
    RenderLock lock(m_render_cs);
    bool need_fonts = (theme.font_name  != m_theme.font_name ||
                       theme.font_weight != m_theme.font_weight ||
                       theme.font_style != m_theme.font_style ||
                       theme.font_size_current != m_theme.font_size_current ||
                       theme.font_size_normal  != m_theme.font_size_normal);
    const bool mode_changed = theme.display_mode != m_theme.display_mode;
    m_theme = theme;
    SelectDisplayEffect(DisplayTime());
    m_reveal_effect = m_effects.Reveal(theme.glyph_reveal);
    if (mode_changed || LineFadeDurationMs() == 0)
        FinishLineFade();
    if (!HasPlaybackAnimation() && !m_line_fade_active)
        StopAnimTimer();
    if (need_fonts && m_dw_factory) CreateFonts();
    RebuildGradientBrushes();
    if (IsVisible()) Render();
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

// ---------------------------------------------------------------------------
// D2D initialisation
// ---------------------------------------------------------------------------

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

struct RenderFont {
    std::wstring family;
    DWRITE_FONT_WEIGHT weight;
    DWRITE_FONT_STYLE style;
    DWRITE_FONT_STRETCH stretch = DWRITE_FONT_STRETCH_NORMAL;
};

static RenderFont resolve_font(IDWriteFactory* factory, const LyricTheme& theme) {
    using Microsoft::WRL::ComPtr;
    RenderFont resolved{theme.font_name, theme.font_weight, theme.font_style};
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

ID2D1RenderTarget* LyricsWindow::RenderTarget() const {
    if (m_device_context)
        return static_cast<ID2D1RenderTarget*>(m_device_context);
    return m_dc_target;
}

void LyricsWindow::DiscardTargetResources() {
    if (m_effect_brush) { m_effect_brush->Release(); m_effect_brush = nullptr; }
    if (m_brush)       { m_brush->Release();       m_brush       = nullptr; }
    if (m_fill_brush)  { m_fill_brush->Release();  m_fill_brush  = nullptr; }
    if (m_grad_cur)    { m_grad_cur->Release();    m_grad_cur    = nullptr; }
    if (m_grad_next)   { m_grad_next->Release();   m_grad_next   = nullptr; }
}

void LyricsWindow::DiscardDeviceContextBackend() {
    if (m_device_context) m_device_context->SetTarget(nullptr);
    if (m_target_bitmap) { m_target_bitmap->Release(); m_target_bitmap = nullptr; }
    if (m_gdi_interop) { m_gdi_interop->Release(); m_gdi_interop = nullptr; }
    if (m_device_context) {
        m_device_context->Release();
        m_device_context = nullptr;
    }
    if (m_d2d_device) { m_d2d_device->Release(); m_d2d_device = nullptr; }
    if (m_d3d_device) { m_d3d_device->Release(); m_d3d_device = nullptr; }
}

bool LyricsWindow::InitDeviceContextBackend(ID2D1Factory1* factory) {
    if (!factory) return false;

    static const D3D_FEATURE_LEVEL feature_levels[] = {
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
        D3D_FEATURE_LEVEL_9_3,
    };
    D3D_FEATURE_LEVEL selected_level = D3D_FEATURE_LEVEL_9_3;
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, feature_levels,
        ARRAYSIZE(feature_levels), D3D11_SDK_VERSION, &m_d3d_device,
        &selected_level, nullptr);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, feature_levels,
            ARRAYSIZE(feature_levels), D3D11_SDK_VERSION, &m_d3d_device,
            &selected_level, nullptr);
    }
    if (FAILED(hr)) {
        DiscardDeviceContextBackend();
        return false;
    }

    IDXGIDevice* dxgi_device = nullptr;
    hr = m_d3d_device->QueryInterface(__uuidof(IDXGIDevice),
                                      reinterpret_cast<void**>(&dxgi_device));
    if (SUCCEEDED(hr))
        hr = factory->CreateDevice(dxgi_device, &m_d2d_device);
    if (dxgi_device) dxgi_device->Release();
    if (SUCCEEDED(hr))
        hr = m_d2d_device->CreateDeviceContext(
            D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_device_context);
    if (SUCCEEDED(hr))
        hr = m_device_context->QueryInterface(
            __uuidof(ID2D1GdiInteropRenderTarget),
            reinterpret_cast<void**>(&m_gdi_interop));
    if (FAILED(hr)) {
        DiscardDeviceContextBackend();
        return false;
    }

    // Querying the newer interface does not introduce a static d2d1_3.dll
    // dependency.  It merely records the highest interface exposed by the
    // already-created runtime object.
    ID2D1DeviceContext2* context2 = nullptr;
    if (SUCCEEDED(m_device_context->QueryInterface(
            __uuidof(ID2D1DeviceContext2),
            reinterpret_cast<void**>(&context2)))) {
        m_render_backend = LyricRenderBackend::Direct2D13;
        context2->Release();
    } else {
        m_render_backend = LyricRenderBackend::Direct2D11;
    }

    // Treat effects as a runtime capability rather than assuming that every
    // successful 1.1 device exposes the two effects used by future style
    // settings.  This flag drives UI visibility and the soft/hard fallback.
    ID2D1Effect* blur = nullptr;
    ID2D1Effect* shadow = nullptr;
    const bool has_blur = SUCCEEDED(m_device_context->CreateEffect(
        CLSID_D2D1GaussianBlur, &blur));
    const bool has_shadow = SUCCEEDED(m_device_context->CreateEffect(
        CLSID_D2D1Shadow, &shadow));
    if (blur) blur->Release();
    if (shadow) shadow->Release();
    m_effects_available = has_blur && has_shadow;
    return true;
}

bool LyricsWindow::InitD2D() {
    m_is_windows7 = IsWindows7Runtime();
    // Multi-threaded factory: rendering is serialized by m_render_cs but can
    // be entered from AIMP's callback thread and the animation timer thread.
    ID2D1Factory1* factory1 = nullptr;
    HRESULT hr = D2D1CreateFactory(
        D2D1_FACTORY_TYPE_MULTI_THREADED, __uuidof(ID2D1Factory1), nullptr,
        reinterpret_cast<void**>(&factory1));
    if (SUCCEEDED(hr) && factory1) {
        m_has_d2d11_runtime = true;
        // Keep the reference through the base interface.  Factory1 inherits
        // ID2D1Factory, so geometry creation and the 1.0 fallback share it.
        m_d2d_factory = static_cast<ID2D1Factory*>(factory1);
        InitDeviceContextBackend(factory1);
    } else {
        m_has_d2d11_runtime = false;
        hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,
                               &m_d2d_factory);
        if (FAILED(hr)) return false;
    }

    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                              __uuidof(IDWriteFactory),
                              reinterpret_cast<IUnknown**>(&m_dw_factory));
    if (FAILED(hr)) return false;

    auto stroke = D2D1::StrokeStyleProperties();
    stroke.lineJoin = D2D1_LINE_JOIN_ROUND;
    m_d2d_factory->CreateStrokeStyle(stroke, nullptr, 0, &m_round_stroke);

    CreateFonts();
    if (!m_fmt_current || !m_fmt_normal) return false;

    return ResizeBuffer(m_width, m_height);
}

bool LyricsWindow::FallBackToD2D10() {
    DiscardTargetResources();
    DiscardDeviceContextBackend();
    m_render_backend = LyricRenderBackend::Direct2D10;
    m_effects_available = false;
    return ResizeBuffer(m_width, m_height);
}

void LyricsWindow::DiscardD2D() {
    RenderLock lock(m_render_cs);
    DiscardTargetResources();
    if (m_fmt_current) { m_fmt_current->Release(); m_fmt_current = nullptr; }
    if (m_fmt_normal)  { m_fmt_normal->Release();  m_fmt_normal  = nullptr; }
    if (m_dc_target)   { m_dc_target->Release();   m_dc_target   = nullptr; }
    DiscardDeviceContextBackend();
    if (m_dw_factory)  { m_dw_factory->Release();  m_dw_factory  = nullptr; }
    if (m_round_stroke) { m_round_stroke->Release(); m_round_stroke = nullptr; }
    if (m_d2d_factory) { m_d2d_factory->Release(); m_d2d_factory = nullptr; }

    if (m_old_bmp && m_buffer_dc) {
        SelectObject(m_buffer_dc, m_old_bmp);
        m_old_bmp = nullptr;
    }
    if (m_buffer_bmp) { DeleteObject(m_buffer_bmp); m_buffer_bmp = nullptr; }
    if (m_buffer_dc)  { DeleteDC(m_buffer_dc);       m_buffer_dc  = nullptr; }
}

bool LyricsWindow::ResizeBuffer(int w, int h) {
    m_width = w;
    m_height = h;
    DiscardTargetResources();

    if (m_device_context) {
        m_device_context->SetTarget(nullptr);
        if (m_target_bitmap) {
            m_target_bitmap->Release();
            m_target_bitmap = nullptr;
        }

        const D2D1_BITMAP_PROPERTIES1 bitmap_props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_GDI_COMPATIBLE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                              D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        HRESULT hr = m_device_context->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(w), static_cast<UINT32>(h)),
            nullptr, 0, bitmap_props, &m_target_bitmap);
        if (FAILED(hr)) return FallBackToD2D10();
        m_device_context->SetTarget(m_target_bitmap);
        m_buffer_size = {w, h};

        hr = m_device_context->CreateSolidColorBrush(
            D2D1::ColorF(1, 1, 1, 1), &m_brush);
        if (SUCCEEDED(hr))
            hr = m_device_context->CreateSolidColorBrush(
                D2D1::ColorF(1, 1, 1, 1), &m_fill_brush);
        if (FAILED(hr)) return FallBackToD2D10();
        RebuildGradientBrushes();
        return true;
    }

    if (m_dc_target) { m_dc_target->Release(); m_dc_target = nullptr; }
    if (m_old_bmp && m_buffer_dc) {
        SelectObject(m_buffer_dc, m_old_bmp);
        m_old_bmp = nullptr;
    }
    if (m_buffer_bmp) { DeleteObject(m_buffer_bmp); m_buffer_bmp = nullptr; }

    if (!m_buffer_dc) {
        HDC screen = GetDC(nullptr);
        m_buffer_dc = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
    }

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize        = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    m_buffer_bmp = CreateDIBSection(m_buffer_dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!m_buffer_bmp) return false;

    m_old_bmp = (HBITMAP)SelectObject(m_buffer_dc, m_buffer_bmp);
    m_buffer_size = {w, h};

    D2D1_RENDER_TARGET_PROPERTIES props =
        D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));

    HRESULT hr = m_d2d_factory->CreateDCRenderTarget(&props, &m_dc_target);
    if (FAILED(hr)) return false;

    RECT rc = {0, 0, w, h};
    hr = m_dc_target->BindDC(m_buffer_dc, &rc);
    if (FAILED(hr)) return false;

    hr = m_dc_target->CreateSolidColorBrush(D2D1::ColorF(1,1,1,1), &m_brush);
    if (FAILED(hr)) return false;
    hr = m_dc_target->CreateSolidColorBrush(D2D1::ColorF(1,1,1,1), &m_fill_brush);
    if (FAILED(hr)) return false;

    RebuildGradientBrushes();
    return true;
}

// ---------------------------------------------------------------------------
// Render - karaoke style: 1 or 2 lines, no scrolling
// ---------------------------------------------------------------------------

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

    // ---- Lyrics ----
    unsigned draw_script_budget = 12;
    auto draw_outlined = [&](const std::wstring& text, IDWriteTextFormat* fmt,
                             const D2D1_RECT_F& rc, float opacity,
                             const std::vector<LyricWord>* words, int64_t elapsed_ms,
                             float line_duration, float bloom, const RevealEffect& reveal, bool reverse_style) {
        const bool show_progress = m_theme.highlight_enabled && words && m_lyrics.timed_lines > 0;
        m_fill_brush->SetColor(m_theme.text_current);
        ID2D1Brush* fill = m_grad_cur ? static_cast<ID2D1Brush*>(m_grad_cur) : m_fill_brush;
        fill->SetOpacity(opacity * (show_progress ? 0.65f : 1.0f));

        auto outline = m_theme.outline;
        if (show_progress) outline.a *= 0.65f;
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
        DrawTextAsGeometry(m_dw_factory, m_d2d_factory, target, text, fmt, rc,
                           m_brush, fill, 2.0f * static_cast<float>(Scaled(1)), m_round_stroke,
                           highlight, m_grad_cur, highlight_gradient, words,
                           elapsed_ms, line_duration, m_theme.outline_next,
                           render_glow(m_theme.base_glow), render_glow(m_theme.played_glow),
                           reveal, draw_script_budget, reverse_style);
    };

    struct Placement {
        float opacity = 1.0f;
        float y = 0.0f;
        float scale = 1.0f;
        float bloom = 0.0f;
        bool preview = false;
        float x = 0.0f;
        bool emit_embers = false;
    };
    const auto& mode = m_display_effect;
    const bool relay = mode.relay;
    const auto center = D2D1::Point2F(w * 0.5f, h * 0.5f);
    const auto draw_embers = [&](const D2D1_RECT_F& rect, float width, int line) {
        if (!mode.draw_script.empty() && mode.duration_ms > 0) {
            const float progress = static_cast<float>(m_line_fade_elapsed_ms) / mode.duration_ms;
            DrawEffectScript(m_d2d_factory, target, m_effect_brush, mode.draw_script, rect,
                {std::clamp(progress, 0.0f, 1.0f), width / m_dpi_scale,
                 (rect.bottom - rect.top) / m_dpi_scale, static_cast<uint32_t>(line)}, m_dpi_scale, draw_script_budget);
        }
        if (mode.embers)
            DrawScriptedParticles(target, m_effect_brush, *mode.embers, rect, width, static_cast<uint32_t>(line),
                       static_cast<float>(mode.duration_ms), static_cast<float>(m_line_fade_elapsed_ms),
                       m_dpi_scale);
    };
    auto draw_lyric_block = [&](int active_line, const Placement& placement) {
        if (placement.opacity <= 0.0f && !placement.emit_embers) return;
        if (active_line < 0 || static_cast<size_t>(active_line) >= m_lyrics.lines.size()) return;
        const float layout_width = w / placement.scale;
        const float left = (w - layout_width) * 0.5f;
        const float right = left + layout_width;
        const float opacity = placement.opacity;
        const bool live = !placement.preview;
        D2D1_MATRIX_3X2_F previous_transform;
        target->GetTransform(&previous_transform);
        const auto transform = D2D1::Matrix3x2F::Scale(placement.scale, placement.scale, center) *
                               D2D1::Matrix3x2F::Translation(placement.x, placement.y);
        const auto& previous = *D2D1::Matrix3x2F::ReinterpretBaseType(&previous_transform);
        target->SetTransform(transform * previous);
        const int total = static_cast<int>(m_lyrics.lines.size());
        const int cur = active_line;
        const bool is_live_block = cur == m_current_line;
        const auto& active = m_lyrics.lines[cur];
        const auto mark = active.has_timestamp ? m_sections.find(active.time_ms) : m_sections.end();
        const bool reverse_style = mark != m_sections.end() && mark->second.reverse_style;
        std::optional<RevealEffect> override_reveal;
        if (mark != m_sections.end() && !mark->second.reveal_effect.empty()) {
            auto effect = m_effects.Reveal(mark->second.reveal_effect);
            if (effect.info.id == mark->second.reveal_effect) override_reveal = std::move(effect);
        }
        const auto& reveal = override_reveal ? *override_reveal : m_reveal_effect;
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
            if (d <= 0.0f) return 0.0f;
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
            draw_outlined(line.text, m_fmt_current, rc, opacity,
                          live ? &line.words : nullptr, elapsed_ms, raw_duration, placement.bloom, reveal, reverse_style);
            if (placement.emit_embers) draw_embers(rc, pan_w_cur, cur);
            y += lh_cur;

            if (!line.translation.empty()) {
                D2D1_RECT_F trc = { left, y, right, y + lh_norm };
                const float ox_norm = pan_offset(pan_w_norm);
                trc.left += ox_norm;
                trc.right += ox_norm;
                draw_outlined(line.translation, m_fmt_normal, trc, opacity,
                              live ? &line.translation_words : nullptr, elapsed_ms, raw_duration,
                              placement.bloom, reveal, reverse_style);
            }
        } else {
            const float line_h = RowHeight(m_fmt_current);
            const float y = (h - line_h) * 0.5f;
            const float ox = pan_offset(pan_w_cur);
            const D2D1_RECT_F rc = {left + ox, y, right + ox, y + line_h};
            draw_outlined(active.text, m_fmt_current, rc, opacity,
                          live ? &active.words : nullptr, elapsed_ms, raw_duration, placement.bloom, reveal, reverse_style);
            if (placement.emit_embers) draw_embers(rc, pan_w_cur, cur);
        }
        target->SetTransform(previous_transform);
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
                Placement outgoing{remaining, main_y - slot * progress, scale};
                outgoing.emit_embers = mode.embers.has_value() || !mode.draw_script.empty();
                draw_lyric_block(m_line_fade_from, outgoing);
            }
            draw_lyric_block(m_current_line, {preview_opacity + (1.0f - preview_opacity) * progress,
                main_y + slot * remaining, scale * (preview_scale + (1.0f - preview_scale) * progress)});
            draw_lyric_block(m_current_line + 1, {preview_opacity * progress,
                main_y + slot * (1.0f + remaining), scale * preview_scale, 0.0f, true});
        } else if (!transitioning) {
            draw_lyric_block(m_current_line, {});
        } else {
            Placement outgoing{remaining};
            Placement incoming{progress};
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
            draw_lyric_block(m_line_fade_from, outgoing);
            draw_lyric_block(m_current_line, incoming);
        }
    }

    // Do not leak transition opacity into the next frame's background fills.
    m_brush->SetOpacity(1.0f);
    m_fill_brush->SetOpacity(1.0f);
    if (m_grad_cur) m_grad_cur->SetOpacity(1.0f);
    if (m_grad_next) m_grad_next->SetOpacity(1.0f);

    // Present.  The 1.1/1.3 path exposes its GDI-compatible target bitmap
    // through GetDC; the 1.0 fallback keeps using the DIB section.
    BLENDFUNCTION blend = {};
    blend.BlendOp             = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat         = AC_SRC_ALPHA;

    HDC screen_dc = GetDC(nullptr);
    POINT pt_src  = {0, 0};
    POINT pt_dst  = {wr.left, wr.top};
    SIZE  sz      = {w, h};

    if (m_device_context && m_gdi_interop) {
        HDC target_dc = nullptr;
        const HRESULT dc_hr = m_gdi_interop->GetDC(
            D2D1_DC_INITIALIZE_MODE_COPY, &target_dc);
        if (SUCCEEDED(dc_hr) && target_dc) {
            UpdateLayeredWindow(m_hwnd, screen_dc, &pt_dst, &sz,
                                target_dc, &pt_src, 0, &blend, ULW_ALPHA);
            m_gdi_interop->ReleaseDC(nullptr);
        }
        const HRESULT end_hr = target->EndDraw();
        ReleaseDC(nullptr, screen_dc);
        if (FAILED(dc_hr) || FAILED(end_hr)) {
            // Device/interop loss is a session-local failure: keep the lyrics
            // usable immediately through the Direct2D 1.0 DCRenderTarget.
            if (FallBackToD2D10()) Render();
        }
        return;
    }

    const HRESULT end_hr = target->EndDraw();
    if (SUCCEEDED(end_hr)) {
        UpdateLayeredWindow(m_hwnd, screen_dc, &pt_dst, &sz,
                            m_buffer_dc, &pt_src, 0, &blend, ULW_ALPHA);
    } else if (end_hr == D2DERR_RECREATE_TARGET && ResizeBuffer(w, h)) {
        ReleaseDC(nullptr, screen_dc);
        Render();
        return;
    }
    ReleaseDC(nullptr, screen_dc);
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
// Persistence (simple INI format, standalone test app)
// ---------------------------------------------------------------------------

static std::wstring to_wstr(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static std::string to_utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

static std::string read_str(const std::string& data, const std::string& key) {
    size_t start = 0;
    while (start < data.size()) {
        auto newline = data.find('\n', start);
        auto end = newline == std::string::npos ? data.size() : newline;
        if (end - start > key.size() && data.compare(start, key.size(), key) == 0 &&
            data[start + key.size()] == ' ') {
            auto value = start + key.size() + 1;
            while (value < end && data[value] == ' ') ++value;
            if (end > value && data[end - 1] == '\r') --end;
            return data.substr(value, end - value);
        }
        if (newline == std::string::npos) break;
        start = newline + 1;
    }
    return {};
}

static int read_int(const std::string& line, const std::string& key, int def) {
    auto s = read_str(line, key);
    return s.empty() ? def : std::atoi(s.c_str());
}

static void wline(std::string& out, const std::string& key, const std::string& val) {
    out += key + " " + val + "\n";
}

bool LyricsWindow::SaveSettings(const std::wstring& path) const {
    std::string out;
    wline(out, "font_name",         to_utf8(m_theme.font_name));
    wline(out, "font_face_label", to_utf8(m_theme.font_face_label));
    wline(out, "font_weight",       std::to_string((int)m_theme.font_weight));
    wline(out, "font_style", std::to_string(static_cast<int>(m_theme.font_style)));
    wline(out, "display_effect", to_utf8(m_theme.display_mode));
    wline(out, "unplayed_gradient_midpoint", std::to_string(m_theme.unplayed_gradient_midpoint));
    wline(out, "played_gradient_midpoint", std::to_string(m_theme.played_gradient_midpoint));
    wline(out, "glyph_effect", to_utf8(m_theme.glyph_reveal));
    wline(out, "highlight_enabled", std::to_string(m_theme.highlight_enabled));
    wline(out, "glow_enabled", std::to_string(m_theme.glow_enabled));
    wline(out, "font_size_current", std::to_string((int)(m_theme.font_size_current * 10)));
    wline(out, "font_size_normal",  std::to_string((int)(m_theme.font_size_normal * 10)));
    auto c2h = [](D2D1_COLOR_F c) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%02X%02X%02X",
                 static_cast<unsigned>(std::lround(c.r * 255)),
                 static_cast<unsigned>(std::lround(c.g * 255)),
                 static_cast<unsigned>(std::lround(c.b * 255)));
        return std::string(buf);
    };
    wline(out, "base_glow_radius", std::to_string(m_theme.base_glow.radius));
    wline(out, "played_glow_radius", std::to_string(m_theme.played_glow.radius));
    if (m_theme.base_glow.color) wline(out, "base_glow_color", c2h(*m_theme.base_glow.color));
    if (m_theme.played_glow.color) wline(out, "played_glow_color", c2h(*m_theme.played_glow.color));
    wline(out, "color_current", c2h(m_theme.text_current));
    wline(out, "color_next",    c2h(m_theme.text_next));
    wline(out, "color_outline", c2h(m_theme.outline));
    wline(out, "color_outline_next", c2h(m_theme.outline_next));
    wline(out, "color_current_end", c2h(m_theme.text_current_end));
    wline(out, "color_next_end",    c2h(m_theme.text_next_end));
    wline(out, "background_enabled", std::to_string(m_theme.background_enabled ? 1 : 0));
    wline(out, "background_color",   c2h(m_theme.background));
    wline(out, "background_opacity", std::to_string((int)(m_theme.background.a * 100)));
    wline(out, "opacity",       std::to_string((int)(m_theme.text_current.a * 100)));
    wline(out, "opacity_next",  std::to_string((int)(m_theme.text_next.a * 100)));
    wline(out, "pinned",        std::to_string(m_pinned ? 1 : 0));
    wline(out, "locked",        std::to_string(m_locked ? 1 : 0));
    wline(out, "show_translation", std::to_string(m_show_translation ? 1 : 0));

    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    WriteFile(h, out.c_str(), (DWORD)out.size(), &written, nullptr);
    CloseHandle(h);
    return true;
}

bool LyricsWindow::LoadSettings(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD size = GetFileSize(h, nullptr);
    if (size == 0 || size > 4096) { CloseHandle(h); return false; }
    std::string raw(size, '\0');
    DWORD read = 0;
    ReadFile(h, &raw[0], size, &read, nullptr);
    CloseHandle(h);

    auto h2c = [](const std::string& hex) -> D2D1_COLOR_F {
        if (hex.size() < 6) return {1,1,1,1};
        auto b = [&](int i) { return (float)std::strtol(hex.substr(i,2).c_str(), nullptr, 16) / 255.0f; };
        return {b(0), b(2), b(4), 1.0f};
    };

    m_theme.font_name         = to_wstr(read_str(raw, "font_name"));
    m_theme.font_face_label = to_wstr(read_str(raw, "font_face_label"));
    m_theme.font_weight       = (DWRITE_FONT_WEIGHT)read_int(raw, "font_weight", (int)DWRITE_FONT_WEIGHT_REGULAR);
    m_theme.font_style = read_int(raw, "font_style", 0) == DWRITE_FONT_STYLE_ITALIC
        ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
    m_theme.display_mode = to_wstr(read_str(raw, "display_effect"));
    if (m_theme.display_mode.empty()) m_theme.display_mode = LegacyDisplayEffectId(read_int(raw, "display_mode", 0));
    m_theme.unplayed_gradient_midpoint = std::clamp(read_int(raw, "unplayed_gradient_midpoint", 50), 1, 99);
    m_theme.played_gradient_midpoint = std::clamp(read_int(raw, "played_gradient_midpoint", 50), 1, 99);
    m_theme.glyph_reveal = to_wstr(read_str(raw, "glyph_effect"));
    if (m_theme.glyph_reveal.empty()) m_theme.glyph_reveal = LegacyRevealEffectId(read_int(raw, "glyph_reveal", 0));
    SelectDisplayEffect(DisplayTime());
    m_reveal_effect = m_effects.Reveal(m_theme.glyph_reveal);
    m_theme.highlight_enabled = read_int(raw, "highlight_enabled", 1) != 0;
    m_theme.glow_enabled = read_int(raw, "glow_enabled", 0) != 0;
    const auto read_glow = [&](const char* color_key, const char* radius_key) {
        LyricGlow glow;
        const auto hex = read_str(raw, color_key);
        if (hex.size() == 6) glow.color = h2c(hex);
        glow.radius = std::clamp(read_int(raw, radius_key, kDefaultGlowRadius), 0, kMaxGlowRadius);
        return glow;
    };
    m_theme.base_glow = read_glow("base_glow_color", "base_glow_radius");
    m_theme.played_glow = read_glow("played_glow_color", "played_glow_radius");
    m_theme.font_size_current = read_int(raw, "font_size_current", 384) / 10.0f;
    m_theme.font_size_normal  = read_int(raw, "font_size_normal", 320) / 10.0f;
    m_theme.text_current      = h2c(read_str(raw, "color_current"));
    m_theme.text_next         = h2c(read_str(raw, "color_next"));
    m_theme.outline           = h2c(read_str(raw, "color_outline"));
    m_theme.outline_next      = h2c(read_str(raw, "color_outline_next"));
    m_theme.text_current_end  = h2c(read_str(raw, "color_current_end"));
    m_theme.text_next_end     = h2c(read_str(raw, "color_next_end"));
    m_theme.background_enabled = read_int(raw, "background_enabled", 0) != 0;
    const std::string background_hex = read_str(raw, "background_color");
    m_theme.background         = background_hex.empty()
        ? D2D1_COLOR_F{0, 0, 0, 1} : h2c(background_hex);
    float background_opacity  = read_int(raw, "background_opacity", 45) / 100.0f;
    if (background_opacity < 0.0f) background_opacity = 0.0f;
    if (background_opacity > 1.0f) background_opacity = 1.0f;
    m_theme.background.a      = background_opacity;
    float opacity             = read_int(raw, "opacity", 100) / 100.0f;
    if (opacity < 0.1f) opacity = 0.1f;
    if (opacity > 1.0f) opacity = 1.0f;
    m_theme.text_current.a    = opacity;
    m_theme.outline.a         = opacity * 0.75f;
    float opacity_next        = read_int(raw, "opacity_next", 100) / 100.0f;
    if (opacity_next < 0.1f) opacity_next = 0.1f;
    if (opacity_next > 1.0f) opacity_next = 1.0f;
    m_theme.text_next.a       = opacity_next;
    m_theme.outline_next.a    = opacity_next * 0.75f;
    m_theme.text_current_end.a = m_theme.text_current.a;
    m_theme.text_next_end.a    = m_theme.text_next.a;
    m_pinned                  = read_int(raw, "pinned", 1) != 0;
    const bool locked         = read_int(raw, "locked", 0) != 0;
    m_show_translation        = read_int(raw, "show_translation", 0) != 0;

    if (m_theme.font_name.empty()) m_theme.font_name = L"\u5FAE\u8F6F\u96C5\u9ED1";
    if (m_dw_factory) CreateFonts();
    RebuildGradientBrushes();
    // Apply pinned state
    LONG_PTR ex = GetWindowLongPtr(m_hwnd, GWL_EXSTYLE);
    if (m_pinned) ex |= WS_EX_TOPMOST; else ex &= ~WS_EX_TOPMOST;
    SetWindowLongPtr(m_hwnd, GWL_EXSTYLE, ex);
    ::SetWindowPos(m_hwnd, m_pinned ? HWND_TOPMOST : HWND_NOTOPMOST,
                   0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetLocked(locked);
    return true;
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
    if (self)
        return self->HandleMessage(msg, wp, lp);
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
