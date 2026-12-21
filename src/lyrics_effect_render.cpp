#include "lyrics_effect_render.h"

#include "lyrics_window_layout.h"

#include <algorithm>
#include <cmath>
#include <wrl/client.h>

namespace lyrics_render {

namespace {
constexpr float kRadiansPerDegree = 0.01745329252f;
}

float ResolveSplitAngle(float angle, bool fit, float cut, const D2D1_RECT_F& ink) {
    if (!fit) return angle;
    const float width = std::max(1.0f, ink.right - ink.left);
    const float height = std::max(0.0f, ink.bottom - ink.top);
    const float limit = std::atan(1.2f * height * std::min(cut, 1.0f - cut) / width)
                      / kRadiansPerDegree;
    return std::clamp(angle, -limit, limit);
}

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

void DrawLineTransitionEffect(ID2D1Factory* factory, ID2D1RenderTarget* target,
                              ID2D1SolidColorBrush* brush, const LyricFrameLayout& frame,
                              const LyricBlockLayout& block, unsigned& script_budget, const D2D1_RECT_F* ink) {
    const auto& effect = *frame.display;
    const auto& rect = block.original;
    const auto seed = static_cast<uint32_t>(block.line);
    if (!effect.draw_script.empty() && effect.duration_ms > 0) {
        EffectDrawFrame script_frame{frame.script_progress, block.original_width / frame.dpi_scale,
                                     (rect.bottom - rect.top) / frame.dpi_scale, seed};
        if (effect.split && ink) {
            const float cx = (rect.left + rect.right) * 0.5f;
            const float cy = (rect.top + rect.bottom) * 0.5f;
            const float cut = ink->top + (ink->bottom - ink->top) * effect.split->cut;
            script_frame.split_enabled = true;
            script_frame.cut_y = (cut - cy) / frame.dpi_scale;
            script_frame.ink_left = (ink->left - cx) / frame.dpi_scale;
            script_frame.ink_right = (ink->right - cx) / frame.dpi_scale;
            script_frame.cut_x = (script_frame.ink_left + script_frame.ink_right) * 0.5f;
            const auto& split = *effect.split;
            script_frame.cut_angle = ResolveSplitAngle(split.angle, split.fit_angle, split.cut, *ink)
                                   * kRadiansPerDegree;
            const float half_width = (ink->right - ink->left) * 0.5f;
            const float half_height = std::max(cut - ink->top, ink->bottom - cut);
            script_frame.cut_reach = std::min(half_width / std::max(0.0001f, std::abs(std::cos(script_frame.cut_angle))),
                                              half_height / std::max(0.0001f, std::abs(std::sin(script_frame.cut_angle))))
                                   / frame.dpi_scale;
        }
        DrawEffectScript(factory, target, brush, effect.draw_script, rect,
                         script_frame, frame.dpi_scale, script_budget);
    }
    if (effect.embers)
        DrawScriptedParticles(target, brush, *effect.embers, rect, block.original_width, seed,
                              static_cast<float>(effect.duration_ms), frame.fade_elapsed_ms, frame.dpi_scale);
}

} // namespace lyrics_render
