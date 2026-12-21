#define NOMINMAX
#include <windows.h>

#include "effect_plugins.h"
#include "effect_draw_script.h"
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

bool ReadEmbers(std::wistream& in, std::optional<EmberEffect>& result, bool scripted) {
    EmberEffect effect;
    std::wstring hot, ash;
    if (!(in >> effect.count >> effect.lifetime_ms >> effect.size >>
          effect.velocity_x >> effect.velocity_y >> hot >> ash)) return false;
    const auto read_rgb = [](const std::wstring& text, uint32_t& rgb) {
        if (text.size() != 6 || text.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos)
            return false;
        rgb = static_cast<uint32_t>(std::wcstoul(text.c_str(), nullptr, 16));
        return true;
    };
    if (effect.count < 1 || effect.count > 64 ||
        effect.lifetime_ms < 40 || effect.lifetime_ms > 4000 || !InRange(effect.size, 0.5f, 8) ||
        !InRange(effect.velocity_x, -400, 400) || !InRange(effect.velocity_y, -400, 400) ||
        !read_rgb(hot, effect.hot_color) || !read_rgb(ash, effect.ash_color)) return false;
    if (scripted) {
        auto& program = effect.program.emplace();
        for (auto* script : {&program.x, &program.y, &program.size, &program.opacity, &program.color})
            if (!script->Read(in, true) || script->Empty()) return false;
        if (!(in >> std::ws).eof()) {
            std::wstring anchor;
            if (!(in >> anchor) || anchor != L"center1") return false;
            program.centered = true;
        }
    }
    // Keep old packs readable while discarding their fixed particle animation.
    if (scripted) result = std::move(effect);
    return true;
}

bool ReadDrawScript(std::wistream& in, std::wstring& source, const HorizontalSplit* split = nullptr) {
    std::vector<EffectDrawCommand> commands;
    EffectDrawFrame frame{0.5f, 96, 48, 1};
    if (split) {
        frame.split_enabled = true;
        frame.cut_y = (split->cut - 0.5f) * frame.height;
        frame.ink_left = -frame.width * 0.5f;
        frame.ink_right = frame.width * 0.5f;
    }
    return (in >> std::quoted(source)) && RunEffectDrawScript(source, frame, commands);
}

bool ReadHorizontalSplit(std::wistream& in, DisplayEffect& mode, const std::wstring& marker) {
    auto& split = mode.split.emplace();
    if (!(in >> split.cut >> split.split_ms >> split.separate_ms >> split.fade_start_ms >> split.fade_end_ms
          >> split.upper_x >> split.upper_y >> split.upper_rotation
          >> split.lower_x >> split.lower_y >> split.lower_rotation)) return false;
    if (marker != L"split1" && !(in >> split.angle)) return false;
    if ((marker == L"split3" || marker == L"split4") &&
        !(in >> split.fit_angle >> split.incoming_ms >> split.full_opacity)) return false;
    if (marker == L"split4") split.impact_motion = true;
    return !mode.relay && InRange(split.cut, 0.05f, 0.95f) && InRange(split.angle, -180, 180) &&
        (split.incoming_ms == -1 || (split.incoming_ms >= split.separate_ms && split.incoming_ms < mode.duration_ms)) &&
        split.split_ms >= 0 && split.split_ms < split.separate_ms &&
        split.separate_ms <= split.fade_start_ms && split.fade_start_ms < split.fade_end_ms &&
        split.fade_end_ms < mode.duration_ms &&
        InRange(split.upper_x, -300, 300) && InRange(split.upper_y, -300, 300) &&
        InRange(split.lower_x, -300, 300) && InRange(split.lower_y, -300, 300) &&
        InRange(split.upper_rotation, -30, 30) && InRange(split.lower_rotation, -30, 30);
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
    const bool valid = InRange(mode.out_scale, 0.25f, 2.0f) && InRange(mode.in_scale, 0.25f, 2.0f) &&
        InRange(mode.out_bloom, 0, 32) && InRange(mode.in_bloom, 0, 32) &&
        InRange(mode.slot, 0.1f, 0.5f) && InRange(mode.preview_scale, 0.25f, 1) &&
        InRange(mode.preview_opacity, 0, 1);
    if (!valid || (in >> std::ws).eof()) return valid;
    auto start = in.tellg();
    std::wstring marker;
    in >> marker;
    if (marker == L"split1" || marker == L"split2" || marker == L"split3" || marker == L"split4") {
        if (!ReadHorizontalSplit(in, mode, marker)) return false;
        if ((in >> std::ws).eof()) return true;
        start = in.tellg();
        in >> marker;
    }
    if (marker == L"script1") {
        // A split uses its own millisecond timeline. It cannot also remap the
        // timing through the ordinary transition progress expression.
        if (mode.split) return false;
        in.seekg(start);
        if (!mode.script.Read(in)) return false;
        if ((in >> std::ws).eof()) return true;
        in >> marker;
    }
    if (marker == L"draw1") return mode.duration_ms > 0 &&
        ReadDrawScript(in, mode.draw_script, mode.split ? &*mode.split : nullptr);
    return (marker == L"embers1" || marker == L"particles1") && mode.duration_ms > 0 &&
        ReadEmbers(in, mode.embers, marker == L"particles1");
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
        (effect.accent == 0 || (effect.mask == RevealMask::Linear && effect.dx == 1 && effect.dy == 0));
    if (!valid || (in >> std::ws).eof()) return valid;
    const auto start = in.tellg();
    std::wstring marker;
    in >> marker;
    if (marker == L"script1") {
        in.seekg(start);
        if (effect.mask == RevealMask::Clip || effect.mask == RevealMask::Step ||
            !effect.script.Read(in)) return false;
        if ((in >> std::ws).eof()) return true;
        in >> marker;
    }
    if (marker == L"ahead1") {
        if ((effect.mask != RevealMask::Fade && effect.mask != RevealMask::Radial) ||
            effect.script.Empty() ||
            !(in >> effect.preview_distance) || !InRange(effect.preview_distance, 1, 8) ||
            !effect.preview_script.Read(in) || effect.preview_script.Empty()) return false;
        if ((in >> std::ws).eof()) return true;
        in >> marker;
    }
    if (marker == L"draw1") return ReadDrawScript(in, effect.draw_script);
    return (marker == L"embers1" || marker == L"particles1") &&
        ReadEmbers(in, effect.embers, marker == L"particles1");
}

void WriteEmbers(std::wostream& out, const std::optional<EmberEffect>& embers) {
    if (!embers) return;
    const auto& effect = *embers;
    out << L" particles1 "
        << effect.count << ' ' << effect.lifetime_ms << ' ' << effect.size << ' '
        << effect.velocity_x << ' ' << effect.velocity_y << ' '
        << std::hex << std::setfill(L'0') << std::setw(6) << effect.hot_color << ' '
        << std::setw(6) << effect.ash_color << std::dec << std::setfill(L' ');
    if (effect.program) {
        const auto& program = *effect.program;
        for (const auto* script : {&program.x, &program.y, &program.size, &program.opacity, &program.color})
            script->Write(out);
        if (program.centered) out << L" center1";
    }
}

void WriteInfo(std::wostream& out, const EffectInfo& info) {
    out << info.id << ' ' << std::quoted(info.name) << ' '
        << (info.translation_key.empty() ? L"-" : info.translation_key) << ' ';
}
}

bool AnimationScript::Read(std::wistream& input, bool particle) {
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
        if (token == L"t" || (particle && (token == L"i" || token == L"r"))) {
            const auto variable = token == L"t" ? Op::Progress : token == L"i" ? Op::Index : Op::Variation;
            m_code.push_back({variable});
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
    return std::clamp(EvaluateParticle(progress, 0.0f, 0.0f, fallback), 0.0f, 1.0f);
}

float AnimationScript::EvaluateParticle(float age, float index, float variation, float fallback) const {
    if (Empty()) return fallback;
    std::array<float, 64> stack;
    size_t depth = 0;
    for (const auto& instruction : m_code) {
        switch (instruction.op) {
        case Op::Constant: stack[depth++] = instruction.value; continue;
        case Op::Progress: stack[depth++] = age; continue;
        case Op::Index: stack[depth++] = index; continue;
        case Op::Variation: stack[depth++] = variation; continue;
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
    return std::isfinite(stack[0]) ? stack[0] : fallback;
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
        if (mode.split) {
            const auto& split = *mode.split;
            const bool extended = split.fit_angle || split.incoming_ms >= 0 || split.full_opacity || split.impact_motion;
            out << (split.impact_motion ? L" split4 " : extended ? L" split3 " :
                    split.angle == 0.0f ? L" split1 " : L" split2 ") << split.cut << ' ' << split.split_ms << ' ' << split.separate_ms << ' '
                << split.fade_start_ms << ' ' << split.fade_end_ms << ' '
                << split.upper_x << ' ' << split.upper_y << ' ' << split.upper_rotation << ' '
                << split.lower_x << ' ' << split.lower_y << ' ' << split.lower_rotation;
            if (extended || split.angle != 0.0f) out << ' ' << split.angle;
            if (extended) out << ' ' << split.fit_angle << ' ' << split.incoming_ms << ' ' << split.full_opacity;
        }
        mode.script.Write(out);
        WriteEmbers(out, mode.embers);
        if (!mode.draw_script.empty()) out << L" draw1 " << std::quoted(mode.draw_script);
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
        WriteEmbers(out, effect.embers);
        if (!effect.draw_script.empty()) out << L" draw1 " << std::quoted(effect.draw_script);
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

const RevealEffect* EffectRegistry::FindReveal(const std::wstring& id) const {
    const auto imported = Find(m_imported.reveals, id);
    if (imported != m_imported.reveals.end()) return &*imported;
    const auto builtin = Find(m_builtin.reveals, id);
    return builtin != m_builtin.reveals.end() ? &*builtin : nullptr;
}

RevealEffect EffectRegistry::Reveal(const std::wstring& id) const {
    if (const auto* effect = FindReveal(id)) return *effect;
    const auto fallback = Find(m_builtin.reveals, kDefaultRevealEffect);
    return fallback == m_builtin.reveals.end() ? RevealEffect{} : *fallback;
}

bool EffectRegistry::Add(const EffectPack& pack, std::wstring* error,
                         std::vector<std::wstring>* conflicts) {
    EffectPack merged = m_imported;
    std::vector<std::wstring> found_conflicts;
    const auto append_unique = [&](auto member) {
        auto& installed = merged.*member;
        const auto& builtin = m_builtin.*member;
        const auto encode = [member](const auto& effect) {
            EffectPack single;
            (single.*member).push_back(effect);
            return single.Encode();
        };
        for (const auto& effect : pack.*member) {
            const auto base = Find(builtin, effect.info.id);
            const auto saved = Find(installed, effect.info.id);
            if (base == builtin.end() && saved == installed.end()) {
                installed.push_back(effect);
            } else if (conflicts) {
                const auto& existing = base != builtin.end() ? *base : *saved;
                if (encode(existing) != encode(effect)) found_conflicts.push_back(effect.info.id);
            }
        }
    };
    append_unique(&EffectPack::displays);
    append_unique(&EffectPack::reveals);
    if (merged.displays.size() + merged.reveals.size() > kMaxEffects)
        return Fail(error, L"The imported effect limit has been reached.");
    m_imported = std::move(merged);
    if (conflicts) *conflicts = std::move(found_conflicts);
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
