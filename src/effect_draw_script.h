#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct EffectDrawCommand {
    enum class Shape { Ellipse, Ring, Line, Polygon };
    Shape shape;
    std::array<float, 24> coordinates{};
    unsigned points = 0;
    uint32_t rgb = 0;
    float opacity = 1;
    float stroke = 1;
};

struct EffectDrawFrame {
    float progress = 0;
    float width = 0;
    float height = 0;
    uint32_t seed = 0;
    bool style_reversed = false;
};

bool RunEffectDrawScript(const std::wstring& source, const EffectDrawFrame& frame,
                         std::vector<EffectDrawCommand>& commands);
