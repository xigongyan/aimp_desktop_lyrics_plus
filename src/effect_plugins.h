#pragma once

#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

inline constexpr wchar_t kDefaultDisplayEffect[] = L"crossfade";
inline constexpr wchar_t kDefaultRevealEffect[] = L"left-to-right";
std::wstring LegacyDisplayEffectId(int value);
std::wstring LegacyRevealEffectId(int value);

struct EffectInfo {
    std::wstring id;
    std::wstring name;
    std::wstring translation_key;
};

class AnimationScript {
public:
    bool Read(std::wistream& input, bool particle = false);
    void Write(std::wostream& output) const;
    float Evaluate(float progress, float fallback) const;
    float EvaluateParticle(float age, float index, float variation, float fallback) const;
    bool Empty() const { return m_code.empty(); }

private:
    enum class Op { Constant, Progress, Index, Variation, Add, Subtract, Multiply, Min, Max, Greater, Sin };
    struct Instruction {
        Op op;
        float value = 0;
    };
    std::wstring m_source;
    std::vector<Instruction> m_code;
};

struct ParticleProgram {
    bool centered = false;
    AnimationScript x, y, size, opacity, color;
};

struct EmberEffect {
    std::optional<ParticleProgram> program;
    int count = 0;
    int lifetime_ms = 0;
    float size = 0;
    float velocity_x = 0;
    float velocity_y = 0;
    uint32_t hot_color = 0;
    uint32_t ash_color = 0;
};

struct HorizontalSplit {
    float cut = 0.5f;
    float angle = 0.0f;
    bool fit_angle = false;
    bool full_opacity = false;
    bool impact_motion = false;
    int incoming_ms = -1;
    int split_ms = 35;
    int separate_ms = 75;
    int fade_start_ms = 200;
    int fade_end_ms = 280;
    float upper_x = 64.0f, upper_y = -18.0f, upper_rotation = -5.0f;
    float lower_x = -64.0f, lower_y = 18.0f, lower_rotation = 5.0f;
};

struct DisplayEffect {
    EffectInfo info;
    AnimationScript script;
    std::optional<EmberEffect> embers;
    std::wstring draw_script;
    int duration_ms = 180;
    bool relay = false;
    bool smooth = true;
    float out_x = 0, out_y = 0, out_scale = 1;
    float in_x = 0, in_y = 0, in_scale = 1;
    float out_bloom = 0, in_bloom = 0;
    float slot = 0.46f, preview_scale = 0.86f, preview_opacity = 0.65f;
    std::optional<HorizontalSplit> split;
};

enum class EffectKind { Display, Reveal };

enum class RevealMask { Clip, Linear, Radial, Fade, Step };

struct RevealEffect {
    EffectInfo info;
    std::optional<EmberEffect> embers;
    std::wstring draw_script;
    AnimationScript script;
    AnimationScript preview_script;
    float preview_distance = 0;
    RevealMask mask = RevealMask::Clip;
    float dx = 1, dy = 0, feather = 0.10f, accent = 0;
    float radius = 0.975f, solid = 0.74f;
};

struct EffectPack {
    std::vector<DisplayEffect> displays;
    std::vector<RevealEffect> reveals;
    static bool Parse(const std::wstring& text, EffectPack& result, std::wstring* error = nullptr);
    std::wstring Encode() const;
};

class EffectRegistry {
public:
    EffectRegistry();
    const EffectPack& Builtin() const { return m_builtin; }
    const EffectPack& Imported() const { return m_imported; }
    DisplayEffect Display(const std::wstring& id) const;
    RevealEffect Reveal(const std::wstring& id) const;
    const RevealEffect* FindReveal(const std::wstring& id) const;
    bool Add(const EffectPack& pack, std::wstring* error = nullptr,
             std::vector<std::wstring>* conflicts = nullptr);
    size_t Remove(const EffectPack& pack);
    EffectPack Dependencies(const std::wstring& display, const std::wstring& reveal) const;

private:
    EffectPack m_builtin;
    EffectPack m_imported;
};

bool ReadEffectPackFile(const wchar_t* path, EffectPack& pack, std::wstring& error);
