#define NOMINMAX
#include <windows.h>

#include "style_package_json.h"
#include <nlohmann/json.hpp>

#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>

namespace {
using Json = nlohmann::ordered_json;

enum class Type { String, Token, Integer, Number, Boolean };
struct Field { const char* name; Type type; };
constexpr Field style_fields[] = {
    {"name", Type::String}, {"font", Type::String}, {"font_face", Type::String},
    {"font_weight", Type::Integer}, {"font_style", Type::Integer},
    {"display_effect", Type::String}, {"reveal_effect", Type::String},
    {"highlight_enabled", Type::Boolean}, {"glow_enabled", Type::Boolean},
    {"background_enabled", Type::Boolean}, {"unplayed_gradient_midpoint", Type::Integer},
    {"played_gradient_midpoint", Type::Integer}, {"font_size_current", Type::Number},
    {"font_size_normal", Type::Number}, {"line_spacing", Type::Number}, {"color_scheme", Type::Integer}
};
constexpr const char* colors[] = {
    "base_top", "base_bottom", "base_outline", "played_top", "played_bottom",
    "played_outline", "background", "custom_base_top", "custom_base_bottom",
    "custom_played_top", "custom_played_bottom"
};
constexpr Field info_fields[] = {
    {"id", Type::Token}, {"name", Type::String}, {"translation_key", Type::Token}
};
constexpr Field display_fields[] = {
    {"duration_ms", Type::Integer}, {"layout", Type::Token}, {"easing", Type::Token},
    {"out_x", Type::Number}, {"out_y", Type::Number}, {"out_scale", Type::Number},
    {"in_x", Type::Number}, {"in_y", Type::Number}, {"in_scale", Type::Number},
    {"out_bloom", Type::Number}, {"in_bloom", Type::Number}, {"slot", Type::Number},
    {"preview_scale", Type::Number}, {"preview_opacity", Type::Number}
};
constexpr Field split_fields[] = {
    {"cut", Type::Number}, {"split_ms", Type::Integer}, {"separate_ms", Type::Integer},
    {"fade_start_ms", Type::Integer}, {"fade_end_ms", Type::Integer},
    {"upper_x", Type::Number}, {"upper_y", Type::Number}, {"upper_rotation", Type::Number},
    {"lower_x", Type::Number}, {"lower_y", Type::Number}, {"lower_rotation", Type::Number}
};
constexpr Field reveal_fields[] = {
    {"mask", Type::Token}, {"dx", Type::Number}, {"dy", Type::Number}, {"feather", Type::Number},
    {"accent", Type::Number}, {"radius", Type::Number}, {"solid", Type::Number}
};
constexpr Field particle_fields[] = {
    {"count", Type::Integer}, {"lifetime_ms", Type::Integer}, {"radius", Type::Number},
    {"velocity_x", Type::Number}, {"velocity_y", Type::Number},
    {"hot_color", Type::Token}, {"ash_color", Type::Token}
};
constexpr const char* particle_scripts[] = {"x", "y", "scale", "opacity", "color"};
constexpr const char* glow_keys[] = {"base_glow", "played_glow"};

void Require(bool valid) {
    if (!valid) throw std::invalid_argument("Invalid style package field");
}

std::string Utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int count = static_cast<int>(text.size());
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), count,
                                        nullptr, 0, nullptr, nullptr);
    Require(size > 0);
    std::string result(size, '\0');
    Require(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), count,
                               result.data(), size, nullptr, nullptr) == size);
    return result;
}

std::wstring Wide(const std::string& text) {
    if (text.empty()) return {};
    const int count = static_cast<int>(text.size());
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), count, nullptr, 0);
    Require(size > 0);
    std::wstring result(size, L'\0');
    Require(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), count,
                               result.data(), size) == size);
    return result;
}

Json ReadValue(std::wistream& in, Type type) {
    if (type == Type::String || type == Type::Token) {
        std::wstring text;
        if (type == Type::String) in >> std::quoted(text);
        else in >> text;
        Require(static_cast<bool>(in));
        return Utf8(text);
    }
    std::wstring token;
    Require(static_cast<bool>(in >> token));
    const auto value = Json::parse(Utf8(token));
    if (type == Type::Boolean) {
        Require(value == 0 || value == 1);
        return value == 1;
    }
    Require(type == Type::Integer ? value.is_number_integer() : value.is_number());
    return value;
}

void WriteValue(std::wostream& out, const Json& value, Type type) {
    if (type == Type::String || type == Type::Token) {
        Require(value.is_string());
        const auto text = Wide(value.get<std::string>());
        Require(text.find_first_of(std::wstring{L'\r', L'\n', L'\0'}) == std::wstring::npos);
        if (type == Type::String) out << std::quoted(text);
        else {
            Require(!text.empty() && text.find_first_of(L" \t\v\f") == std::wstring::npos);
            out << text;
        }
    } else if (type == Type::Boolean) {
        Require(value.is_boolean());
        out << (value.get<bool>() ? 1 : 0);
    } else {
        Require(type == Type::Integer ? value.is_number_integer() : value.is_number());
        out << Wide(value.dump());
    }
    out << ' ';
}

template <size_t Count>
void ReadFields(std::wistream& in, Json& obj, const Field (&fields)[Count]) {
    for (const auto& f : fields) obj[f.name] = ReadValue(in, f.type);
}

template <size_t Count>
void WriteFields(std::wostream& out, const Json& obj, const Field (&fields)[Count]) {
    for (const auto& f : fields) WriteValue(out, obj.at(f.name), f.type);
}

Json ReadColor(std::wistream& in) {
    Json color = Json::array();
    for (int n = 0; n < 4; ++n) color.push_back(ReadValue(in, Type::Number));
    return color;
}

void WriteColor(std::wostream& out, const Json& color) {
    Require(color.is_array() && color.size() == 4);
    for (const auto& channel : color) WriteValue(out, channel, Type::Number);
}

Json ReadStyle(const std::wstring& style) {
    std::wistringstream in(style);
    std::wstring header;
    Require((in >> header) && header == L"AIMP-LYRIC-STYLE-2");
    Json result = Json::object();
    ReadFields(in, result, style_fields);
    for (const auto* key : colors) result["colors"][key] = ReadColor(in);
    for (const auto* key : glow_keys) {
        auto& glow = result[key];
        glow["radius"] = ReadValue(in, Type::Integer);
        const auto enabled = ReadValue(in, Type::Boolean);
        glow["color"] = enabled.get<bool>() ? ReadColor(in) : Json(nullptr);
    }
    Require((in >> std::ws).eof());
    return result;
}

std::wstring WriteStyle(const Json& style) {
    std::wostringstream out;
    out << L"AIMP-LYRIC-STYLE-2 ";
    WriteFields(out, style, style_fields);
    for (const auto* key : colors) WriteColor(out, style.at("colors").at(key));
    for (const auto* key : glow_keys) {
        const auto& glow = style.at(key);
        WriteValue(out, glow.at("radius"), Type::Integer);
        const auto& color = glow.at("color");
        WriteValue(out, !color.is_null(), Type::Boolean);
        if (!color.is_null()) WriteColor(out, color);
    }
    return out.str();
}

Json ReadEffects(const std::wstring& effects) {
    std::wistringstream in(effects);
    std::wstring header;
    Require(std::getline(in, header) && header == L"AIMP-LYRIC-EFFECTS-1");
    Json result = Json::array();
    std::wstring text;
    while (std::getline(in, text)) {
        std::wistringstream line(text);
        std::wstring kind;
        if (!(line >> kind)) continue;
        Require(kind == L"display" || kind == L"reveal");
        Json effect = {{"kind", Utf8(kind)}};
        ReadFields(line, effect, info_fields);
        if (kind == L"display") ReadFields(line, effect, display_fields);
        else ReadFields(line, effect, reveal_fields);

        std::wstring marker;
        while (line >> marker) {
            if (marker == L"script1") effect["progress_script"] = ReadValue(line, Type::String);
            else if (marker == L"draw1") effect["lua_draw"] = ReadValue(line, Type::String);
            else if (marker == L"split1" || marker == L"split2" || marker == L"split3" || marker == L"split4") {
                Require(kind == L"display");
                ReadFields(line, effect["split"], split_fields);
                if (marker != L"split1") effect["split"]["angle"] = ReadValue(line, Type::Number);
                if (marker == L"split4") effect["split"]["impact_motion"] = true;
                if (marker == L"split3" || marker == L"split4") {
                    effect["split"]["fit_angle"] = ReadValue(line, Type::Boolean);
                    effect["split"]["incoming_ms"] = ReadValue(line, Type::Integer);
                    effect["split"]["full_opacity"] = ReadValue(line, Type::Boolean);
                }
            } else if (marker == L"ahead1") {
                effect["preview"]["distance"] = ReadValue(line, Type::Number);
                Require((line >> marker) && marker == L"script1");
                effect["preview"]["script"] = ReadValue(line, Type::String);
            } else {
                Require(marker == L"particles1");
                auto& particles = effect["particles"];
                ReadFields(line, particles, particle_fields);
                for (const auto* key : particle_scripts) {
                    Require((line >> marker) && marker == L"script1");
                    particles["scripts"][key] = ReadValue(line, Type::String);
                }
                particles["centered"] = false;
                if (!(line >> std::ws).eof()) {
                    Require((line >> marker) && marker == L"center1");
                    particles["centered"] = true;
                }
            }
        }
        result.push_back(std::move(effect));
    }
    return result;
}

std::wstring WriteEffects(const Json& effects) {
    Require(effects.is_array() && effects.size() <= 256);
    std::wostringstream out;
    out << L"AIMP-LYRIC-EFFECTS-1\n";
    for (const auto& effect : effects) {
        const auto kind = effect.at("kind").get<std::string>();
        Require(kind == "display" || kind == "reveal");
        out << Wide(kind) << ' ';
        WriteFields(out, effect, info_fields);
        if (kind == "display") WriteFields(out, effect, display_fields);
        else WriteFields(out, effect, reveal_fields);

        const auto script = [&](const Json& value) {
            out << L"script1 ";
            WriteValue(out, value, Type::String);
        };
        if (effect.contains("split")) {
            Require(kind == "display");
            const auto& split = effect.at("split");
            const bool angled = split.contains("angle");
            const bool impact = split.value("impact_motion", false);
            const bool extended = impact || split.contains("fit_angle") || split.contains("incoming_ms") || split.contains("full_opacity");
            out << (impact ? L"split4 " : extended ? L"split3 " : angled ? L"split2 " : L"split1 ");
            WriteFields(out, split, split_fields);
            if (extended || angled) WriteValue(out, split.value("angle", 0.0), Type::Number);
            if (extended) {
                WriteValue(out, split.value("fit_angle", false), Type::Boolean);
                WriteValue(out, split.value("incoming_ms", -1), Type::Integer);
                WriteValue(out, split.value("full_opacity", false), Type::Boolean);
            }
        }
        if (effect.contains("progress_script")) script(effect.at("progress_script"));
        if (effect.contains("preview")) {
            const auto& preview = effect.at("preview");
            out << L"ahead1 ";
            WriteValue(out, preview.at("distance"), Type::Number);
            script(preview.at("script"));
        }
        if (effect.contains("particles")) {
            const auto& particles = effect.at("particles");
            out << L"particles1 ";
            WriteFields(out, particles, particle_fields);
            for (const auto* key : particle_scripts) script(particles.at("scripts").at(key));
            if (particles.at("centered").get<bool>()) out << L"center1 ";
        }
        if (effect.contains("lua_draw")) {
            out << L"draw1 ";
            WriteValue(out, effect.at("lua_draw"), Type::String);
        }
        out << '\n';
    }
    return out.str();
}
}

bool EncodeStylePackageJson(const std::wstring& style, const std::wstring* effects, std::wstring& json) {
    try {
        Json result = {{"format", effects ? "AIMP-LYRIC-BUNDLE" : "AIMP-LYRIC-STYLE"},
                       {"version", 1}, {"style", ReadStyle(style)}};
        if (effects) result["effects"] = ReadEffects(*effects);
        json = Wide(result.dump(2)) + L'\n';
        return true;
    } catch (const Json::exception&) {
        return false;
    } catch (const std::invalid_argument&) {
        return false;
    }
}

bool DecodeStylePackageJson(const std::wstring& json, std::wstring& style, std::wstring* effects) {
    try {
        const auto document = Json::parse(Utf8(json), [](int depth, Json::parse_event_t, Json&) {
            Require(depth <= 16);
            return true;
        });
        const auto format = document.at("format").get<std::string>();
        const auto& version = document.at("version");
        Require(version.is_number_integer() && version == 1);
        Require(format == "AIMP-LYRIC-STYLE" || (effects && format == "AIMP-LYRIC-BUNDLE"));
        auto style_record = WriteStyle(document.at("style"));
        if (effects) {
            *effects = format == "AIMP-LYRIC-BUNDLE"
                ? WriteEffects(document.at("effects")) : L"AIMP-LYRIC-EFFECTS-1\n";
        }
        style = std::move(style_record);
        return true;
    } catch (const Json::exception&) {
        return false;
    } catch (const std::invalid_argument&) {
        return false;
    }
}
