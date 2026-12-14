#define NOMINMAX
#include <windows.h>

#include "effect_plugins.h"
#include "effect_builtin.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

namespace {
constexpr wchar_t kHeader[] = L"AIMP-LYRIC-EFFECTS-1";
constexpr int kMaxPackBytes = 128 * 1024;
constexpr size_t kMaxEffects = 256;

template <class Effects>
auto Find(const Effects& list, const std::wstring& id) {
    return std::find_if(list.begin(), list.end(), [&](const auto& effect) { return effect.info.id == id; });
}

bool Fail(std::wstring* error, std::wstring message) {
    if (error) *error = std::move(message);
    return false;
}

bool InRange(float value, float low, float high) { return value >= low && value <= high; }

bool ReadInfo(std::wistream& in, EffectInfo& info) {
    if (!(in >> info.id >> std::quoted(info.name) >> info.translation_key) ||
        info.id.empty() || info.id.size() > 80 || info.name.empty() || info.name.size() > 120 ||
        info.translation_key.size() > 80)
        return false;
    const auto allowed = L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-";
    if (info.id.find_first_not_of(allowed) != std::wstring::npos ||
        info.translation_key.find_first_not_of(allowed) != std::wstring::npos) return false;
    if (info.translation_key == L"-") info.translation_key.clear();
    return true;
}

bool ReadDisplay(std::wistream& in, DisplayEffect& mode) {
    std::wstring layout, easing;
    if (!ReadInfo(in, mode.info) || !(in >> mode.duration_ms >> layout >> easing
            >> mode.out_x >> mode.out_y >> mode.out_scale >> mode.in_x >> mode.in_y >> mode.in_scale
            >> mode.out_bloom >> mode.in_bloom >> mode.slot >> mode.preview_scale >> mode.preview_opacity))
        return false;
    mode.relay = layout == L"relay";
    mode.smooth = easing == L"smooth";
    if ((!mode.relay && layout != L"single") || (!mode.smooth && easing != L"linear") ||
        mode.duration_ms < 0 || mode.duration_ms > 4000) return false;
    for (float offset : {mode.out_x, mode.out_y, mode.in_x, mode.in_y})
        if (!InRange(offset, -300, 300)) return false;
    return InRange(mode.out_scale, 0.25f, 2.0f) && InRange(mode.in_scale, 0.25f, 2.0f) &&
        InRange(mode.out_bloom, 0, 32) && InRange(mode.in_bloom, 0, 32) &&
        InRange(mode.slot, 0.1f, 0.5f) && InRange(mode.preview_scale, 0.25f, 1) &&
        InRange(mode.preview_opacity, 0, 1) && mode.script.Read(in);
}

constexpr const wchar_t* kMasks[] = {L"clip", L"linear", L"radial", L"fade", L"step"};

bool ReadReveal(std::wistream& in, RevealEffect& effect) {
    std::wstring mask;
    if (!ReadInfo(in, effect.info) || !(in >> mask >> effect.dx >> effect.dy >>
            effect.feather >> effect.accent >> effect.radius >> effect.solid)) return false;
    const auto found = std::find(std::begin(kMasks), std::end(kMasks), mask);
    if (found == std::end(kMasks)) return false;
    effect.mask = static_cast<RevealMask>(found - std::begin(kMasks));
    const bool valid = InRange(effect.dx, -1, 1) && InRange(effect.dy, -1, 1) &&
        (effect.dx != 0 || effect.dy != 0) && InRange(effect.feather, 0.005f, 0.5f) &&
        InRange(effect.accent, 0, 1) && InRange(effect.radius, 0.5f, 2) &&
        InRange(effect.solid, 0.05f, 0.95f) &&
        (effect.accent == 0 || (effect.mask == RevealMask::Linear && effect.dx == 1 && effect.dy == 0)) &&
        effect.script.Read(in) && (effect.script.Empty() || (effect.mask != RevealMask::Clip && effect.mask != RevealMask::Step));
    if (!valid || (in >> std::ws).eof()) return valid;
    std::wstring preview;
    return effect.mask == RevealMask::Fade && !effect.script.Empty() &&
        (in >> preview >> effect.preview_distance) && preview == L"ahead1" &&
        InRange(effect.preview_distance, 1, 8) && effect.preview_script.Read(in) &&
        !effect.preview_script.Empty();
}

void WriteInfo(std::wostream& out, const EffectInfo& info) {
    out << info.id << ' ' << std::quoted(info.name) << ' '
        << (info.translation_key.empty() ? L"-" : info.translation_key) << ' ';
}
}

bool AnimationScript::Read(std::wistream& input) {
    if ((input >> std::ws).eof()) return true;
    std::wstring version;
    if (!(input >> version >> std::quoted(m_source)) || version != L"script1" ||
        m_source.empty() || m_source.size() > 1024) return false;

    std::wistringstream tokens(m_source);
    tokens.imbue(std::locale::classic());
    std::wstring token;
    int depth = 0;
    constexpr std::pair<const wchar_t*, Op> operators[] = {
        {L"+", Op::Add}, {L"-", Op::Subtract}, {L"*", Op::Multiply},
        {L"min", Op::Min}, {L"max", Op::Max}, {L">", Op::Greater}, {L"sin", Op::Sin}
    };
    while (tokens >> token) {
        if (m_code.size() == 64) return false;
        if (token == L"t") {
            m_code.push_back({Op::Progress});
            ++depth;
            continue;
        }
        const auto op = std::find_if(std::begin(operators), std::end(operators),
            [&](const auto& entry) { return token == entry.first; });
        if (op != std::end(operators)) {
            const int operands = op->second == Op::Sin ? 1 : 2;
            if (depth < operands) return false;
            depth -= operands - 1;
            m_code.push_back({op->second});
            continue;
        }
        std::wistringstream number(token);
        number.imbue(std::locale::classic());
        float value;
        if (!(number >> value) || !number.eof() || !InRange(value, -100, 100)) return false;
        m_code.push_back({Op::Constant, value});
        ++depth;
    }
    return depth == 1;
}

void AnimationScript::Write(std::wostream& output) const {
    if (!Empty()) output << L" script1 " << std::quoted(m_source);
}

float AnimationScript::Evaluate(float progress, float fallback) const {
    if (Empty()) return fallback;
    std::array<float, 64> stack;
    size_t depth = 0;
    for (const auto& instruction : m_code) {
        switch (instruction.op) {
        case Op::Constant: stack[depth++] = instruction.value; continue;
        case Op::Progress: stack[depth++] = progress; continue;
        case Op::Sin: stack[depth - 1] = std::sin(stack[depth - 1]); continue;
        default: break;
        }
        const float right = stack[--depth];
        float& left = stack[depth - 1];
        switch (instruction.op) {
        case Op::Add: left += right; break;
        case Op::Subtract: left -= right; break;
        case Op::Multiply: left *= right; break;
        case Op::Min: left = std::min(left, right); break;
        case Op::Max: left = std::max(left, right); break;
        case Op::Greater: left = left > right ? 1.0f : 0.0f; break;
        default: break;
        }
        if (!std::isfinite(left)) return fallback;
    }
    return std::clamp(stack[0], 0.0f, 1.0f);
}

std::wstring LegacyDisplayEffectId(int value) {
    static constexpr const wchar_t* effects[] = {
        kDefaultDisplayEffect, L"gentle-rise", L"gentle-rise", kDefaultDisplayEffect,
        L"line-relay", L"soft-zoom", L"instant", L"dreamy"
    };
    return value >= 0 && value < static_cast<int>(std::size(effects)) ? effects[value] : kDefaultDisplayEffect;
}

std::wstring LegacyRevealEffectId(int value) {
    static constexpr const wchar_t* effects[] = {
        kDefaultRevealEffect, L"soft-edge", L"diagonal", L"bottom-up", L"ink-spread",
        L"light-sweep", L"whole-glyph-fade"
    };
    return value >= 0 && value < static_cast<int>(std::size(effects)) ? effects[value] : kDefaultRevealEffect;
}

bool EffectPack::Parse(const std::wstring& text, EffectPack& result, std::wstring* error) {
    std::wistringstream file(text);
    std::wstring line;
    if (!std::getline(file, line)) return Fail(error, L"Missing effect-pack header.");
    if (!line.empty() && line.front() == 0xfeff) line.erase(0, 1);
    if (!line.empty() && line.back() == L'\r') line.pop_back();
    if (line != kHeader) return Fail(error, L"Unsupported effect-pack header.");
    EffectPack parsed;
    size_t line_no = 1;
    while (std::getline(file, line)) {
        ++line_no;
        std::wistringstream in(line);
        in.imbue(std::locale::classic());
        std::wstring kind;
        if (!(in >> kind) || kind.front() == L'#') continue;
        bool valid = false;
        if (kind == L"display") {
            DisplayEffect mode;
            if ((valid = ReadDisplay(in, mode)) &&
                Find(parsed.displays, mode.info.id) == parsed.displays.end())
                parsed.displays.push_back(std::move(mode));
        } else if (kind == L"reveal") {
            RevealEffect effect;
            if ((valid = ReadReveal(in, effect)) &&
                Find(parsed.reveals, effect.info.id) == parsed.reveals.end())
                parsed.reveals.push_back(std::move(effect));
        }
        if (!valid || !(in >> std::ws).eof() || parsed.displays.size() + parsed.reveals.size() > kMaxEffects)
            return Fail(error, L"Invalid effect on line " + std::to_wstring(line_no) + L".");
    }
    result = std::move(parsed);
    return true;
}

std::wstring EffectPack::Encode() const {
    std::wostringstream out;
    out.imbue(std::locale::classic());
    out << kHeader << '\n' << std::setprecision(std::numeric_limits<float>::max_digits10);
    for (const auto& mode : displays) {
        out << L"display ";
        WriteInfo(out, mode.info);
        out << mode.duration_ms << ' ' << (mode.relay ? L"relay" : L"single") << ' '
            << (mode.smooth ? L"smooth" : L"linear") << ' '
            << mode.out_x << ' ' << mode.out_y << ' ' << mode.out_scale << ' '
            << mode.in_x << ' ' << mode.in_y << ' ' << mode.in_scale << ' '
            << mode.out_bloom << ' ' << mode.in_bloom << ' '
            << mode.slot << ' ' << mode.preview_scale << ' ' << mode.preview_opacity;
        mode.script.Write(out);
        out << '\n';
    }
    for (const auto& effect : reveals) {
        out << L"reveal ";
        WriteInfo(out, effect.info);
        out << kMasks[static_cast<int>(effect.mask)] << ' ' << effect.dx << ' ' << effect.dy << ' '
            << effect.feather << ' ' << effect.accent << ' ' << effect.radius << ' ' << effect.solid;
        effect.script.Write(out);
        if (!effect.preview_script.Empty()) {
            out << L" ahead1 " << effect.preview_distance;
            effect.preview_script.Write(out);
        }
        out << '\n';
    }
    return out.str();
}

EffectRegistry::EffectRegistry() { EffectPack::Parse(kBuiltinEffectPack, m_builtin); }

DisplayEffect EffectRegistry::Display(const std::wstring& id) const {
    const auto imported = Find(m_imported.displays, id);
    if (imported != m_imported.displays.end()) return *imported;
    const auto builtin = Find(m_builtin.displays, id);
    if (builtin != m_builtin.displays.end()) return *builtin;
    const auto fallback = Find(m_builtin.displays, kDefaultDisplayEffect);
    return fallback == m_builtin.displays.end() ? DisplayEffect{} : *fallback;
}

RevealEffect EffectRegistry::Reveal(const std::wstring& id) const {
    const auto imported = Find(m_imported.reveals, id);
    if (imported != m_imported.reveals.end()) return *imported;
    const auto builtin = Find(m_builtin.reveals, id);
    if (builtin != m_builtin.reveals.end()) return *builtin;
    const auto fallback = Find(m_builtin.reveals, kDefaultRevealEffect);
    return fallback == m_builtin.reveals.end() ? RevealEffect{} : *fallback;
}

bool EffectRegistry::Add(const EffectPack& pack, std::wstring* error) {
    EffectPack merged = m_imported;
    const auto append_unique = [](const auto& incoming, const auto& builtin, auto& installed) {
        for (const auto& effect : incoming)
            if (Find(builtin, effect.info.id) == builtin.end() &&
                Find(installed, effect.info.id) == installed.end())
                installed.push_back(effect);
    };
    append_unique(pack.displays, m_builtin.displays, merged.displays);
    append_unique(pack.reveals, m_builtin.reveals, merged.reveals);
    if (merged.displays.size() + merged.reveals.size() > kMaxEffects)
        return Fail(error, L"The imported effect limit has been reached.");
    m_imported = std::move(merged);
    return true;
}

size_t EffectRegistry::Remove(const EffectPack& pack) {
    const auto remove = [](auto& installed, const auto& requested) {
        const auto first = std::remove_if(installed.begin(), installed.end(), [&](const auto& effect) {
            return Find(requested, effect.info.id) != requested.end();
        });
        const auto count = static_cast<size_t>(installed.end() - first);
        installed.erase(first, installed.end());
        return count;
    };
    return remove(m_imported.displays, pack.displays) + remove(m_imported.reveals, pack.reveals);
}

EffectPack EffectRegistry::Dependencies(const std::wstring& display, const std::wstring& reveal) const {
    EffectPack pack;
    const auto mode = Find(m_imported.displays, display);
    if (mode != m_imported.displays.end()) pack.displays.push_back(*mode);
    const auto glyph = Find(m_imported.reveals, reveal);
    if (glyph != m_imported.reveals.end()) pack.reveals.push_back(*glyph);
    return pack;
}

bool ReadEffectPackFile(const wchar_t* path, EffectPack& pack, std::wstring& error) {
    std::ifstream file(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size > kMaxPackBytes) return Fail(&error, L"The effect pack cannot be opened or exceeds 128 KiB.");
    std::string utf8(static_cast<size_t>(size), '\0');
    if (!file.seekg(0).read(utf8.data(), static_cast<std::streamsize>(size)))
        return Fail(&error, L"The effect pack cannot be read.");
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
        static_cast<int>(utf8.size()), nullptr, 0);
    if (!chars) return Fail(&error, L"The effect pack is not valid UTF-8.");
    std::wstring text(chars, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
        static_cast<int>(utf8.size()), text.data(), chars)) return Fail(&error, L"The effect pack is not valid UTF-8.");
    return EffectPack::Parse(text, pack, &error);
}
