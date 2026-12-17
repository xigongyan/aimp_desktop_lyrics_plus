#include "song_styles.h"
#include <limits>
#include "style_package_json.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

namespace {
constexpr int kMaxEntries = 100000;
constexpr int kMaxShareBytes = 256 * 1024;

void WriteColor(std::wostream& out, const D2D1_COLOR_F& color) {
    out << color.r << ' ' << color.g << ' ' << color.b << ' ' << color.a << ' ';
}

bool ReadColor(std::wistream& in, D2D1_COLOR_F& c) {
    if (!(in >> c.r >> c.g >> c.b >> c.a)) return false;
    for (float value : {c.r, c.g, c.b, c.a})
        if (!std::isfinite(value) || value < 0 || value > 1) return false;
    return true;
}

void WriteTheme(std::wostream& out, const LyricTheme& t) {
    out << std::setprecision(std::numeric_limits<float>::max_digits10)
        << std::quoted(t.font_name) << ' ' << std::quoted(t.font_face_label) << ' '
        << static_cast<int>(t.font_weight) << ' ' << static_cast<int>(t.font_style) << ' '
        << std::quoted(t.display_mode) << ' ' << std::quoted(t.glyph_reveal) << ' '
        << t.highlight_enabled << ' ' << t.glow_enabled << ' ' << t.background_enabled << ' '
        << t.unplayed_gradient_midpoint << ' ' << t.played_gradient_midpoint << ' '
        << t.font_size_current << ' ' << t.font_size_normal << ' ' << t.line_spacing << ' '
        << t.color_scheme << ' ';
    for (const auto& color : {t.text_current, t.text_current_end, t.outline, t.text_next,
                              t.text_next_end, t.outline_next, t.background,
                              t.custom_text_current, t.custom_text_current_end,
                              t.custom_text_next, t.custom_text_next_end})
        WriteColor(out, color);
    for (const auto* glow : {&t.base_glow, &t.played_glow}) {
        out << glow->radius << ' ' << glow->color.has_value() << ' ';
        if (glow->color) WriteColor(out, *glow->color);
    }
}

bool ReadTheme(std::wistream& in, LyricTheme& t, bool legacy) {
    int weight, style;
    if (!(in >> std::quoted(t.font_name) >> std::quoted(t.font_face_label) >> weight >> style))
        return false;
    if (legacy) {
        int mode, reveal;
        if (!(in >> mode >> reveal)) return false;
        t.display_mode = LegacyDisplayEffectId(mode);
        t.glyph_reveal = LegacyRevealEffectId(reveal);
    } else if (!(in >> std::quoted(t.display_mode) >> std::quoted(t.glyph_reveal)) ||
               t.display_mode.empty() || t.display_mode.size() > 80 ||
               t.glyph_reveal.empty() || t.glyph_reveal.size() > 80) {
        return false;
    }
    if (!(in >> t.highlight_enabled >> t.glow_enabled
          >> t.background_enabled >> t.unplayed_gradient_midpoint >> t.played_gradient_midpoint
          >> t.font_size_current >> t.font_size_normal >> t.line_spacing >> t.color_scheme))
        return false;
    if (t.font_name.empty() || weight < 1 || weight > 999 || style < 0 || style > 2 ||
        !(t.font_size_current >= 8 && t.font_size_current <= 100) ||
        !(t.font_size_normal >= 8 && t.font_size_normal <= 100) ||
        !(t.line_spacing >= 0.5f && t.line_spacing <= 4.0f) ||
        t.color_scheme < 0 || t.color_scheme > 6 ||
        t.unplayed_gradient_midpoint < 1 || t.unplayed_gradient_midpoint > 99 ||
        t.played_gradient_midpoint < 1 || t.played_gradient_midpoint > 99)
        return false;
    t.font_weight = static_cast<DWRITE_FONT_WEIGHT>(weight);
    t.font_style = static_cast<DWRITE_FONT_STYLE>(style);
    for (auto* color : {&t.text_current, &t.text_current_end, &t.outline, &t.text_next,
                        &t.text_next_end, &t.outline_next, &t.background,
                        &t.custom_text_current, &t.custom_text_current_end,
                        &t.custom_text_next, &t.custom_text_next_end})
        if (!ReadColor(in, *color)) return false;
    for (auto* glow : {&t.base_glow, &t.played_glow}) {
        bool has_color;
        if (!(in >> glow->radius >> has_color) || glow->radius < 0 || glow->radius > kMaxGlowRadius)
            return false;
        if (has_color && !ReadColor(in, glow->color.emplace())) return false;
    }
    return true;
}
}

std::wstring SongId(std::wstring uri) {
    // Windows file paths ignore case; URL paths can be case sensitive.
    const bool windows_path = (uri.size() > 1 && uri[1] == L':') ||
                              uri.compare(0, 2, L"\\\\") == 0;
    if (windows_path) {
        const auto length = static_cast<int>(uri.size());
        std::wstring folded(length, L'\0');
        if (LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, uri.data(), length,
                          folded.data(), length, nullptr, nullptr, 0) == length)
            return folded;
    }
    return uri;
}

SongEntry MakeSongEntry(std::wstring uri, std::wstring title, std::wstring artist) {
    title = TrimStyleText(std::move(title));
    artist = TrimStyleText(std::move(artist));
    if (title.empty()) {
        const auto separator = uri.find_last_of(L"/\\");
        title = separator == std::wstring::npos ? uri : uri.substr(separator + 1);
        if (title.empty()) title = uri;
    }
    return {SongId(std::move(uri)), artist.empty() ? title : title + L" \u2014 " + artist};
}

std::wstring TrimStyleText(std::wstring text) {
    for (auto& ch : text)
        if (ch < L' ') ch = L' ';
    const auto first = text.find_first_not_of(L' ');
    return first == std::wstring::npos ? std::wstring{} :
        text.substr(first, text.find_last_not_of(L' ') - first + 1);
}

const LyricTheme* SongStyles::Resolve(const std::wstring& song) const {
    const auto assignment = assignments.find(song);
    if (assignment != assignments.end()) {
        const auto theme = themes.find(assignment->second);
        if (theme != themes.end()) return &theme->second;
    }
    const auto fallback = themes.find(default_style);
    return fallback != themes.end() ? &fallback->second : nullptr;
}

namespace {
bool HasLineOverrides(const LyricSections& sections) {
    return std::any_of(sections.begin(), sections.end(), [](const auto& entry) {
        return !entry.second.reveal_effect.empty() || entry.second.reverse_style;
    });
}

void WriteSections(std::wostream& out, const LyricSections& sections, bool line_overrides) {
    out << sections.size() << ' ';
    for (const auto& [time, section] : sections) {
        out << time << ' ' << std::quoted(section.label) << ' '
            << std::quoted(section.display_effect) << ' ';
        if (line_overrides)
            out << std::quoted(section.reveal_effect) << ' ' << section.reverse_style << ' ';
    }
}

bool ReadSections(std::wistream& in, LyricSections& sections, bool line_overrides) {
    size_t count;
    if (!(in >> count) || count > kMaxLyricSections) return false;
    for (size_t i = 0; i < count; ++i) {
        int time;
        LyricSection section;
        if (!(in >> time >> std::quoted(section.label) >> std::quoted(section.display_effect)) ||
            time < 0 || section.label.size() > 120 || section.display_effect.size() > 80) return false;
        if (line_overrides && (!(in >> std::quoted(section.reveal_effect) >> section.reverse_style) ||
            section.reveal_effect.size() > 80)) return false;
        if (!sections.emplace(time, std::move(section)).second) return false;
    }
    return true;
}
}

std::wstring SongStyles::Encode() const {
    std::wostringstream out;
    out.imbue(std::locale::classic());
    const bool line_overrides = std::any_of(sections.begin(), sections.end(),
        [](const auto& entry) { return HasLineOverrides(entry.second); });
    out << (line_overrides ? L"SONG-STYLES-6 " : L"SONG-STYLES-3 ")
        << std::quoted(default_style) << ' ' << themes.size() << ' ';
    for (const auto& [name, theme] : themes) {
        out << std::quoted(name) << ' ';
        WriteTheme(out, theme);
    }
    out << assignments.size() << ' ';
    for (const auto& [song, name] : assignments)
        out << std::quoted(song) << ' ' << std::quoted(name) << ' ';
    out << sections.size() << ' ';
    for (const auto& [song, timeline] : sections) {
        out << std::quoted(song) << ' ';
        WriteSections(out, timeline, line_overrides);
    }
    return out.str();
}

bool SongStyles::Decode(const std::wstring& data) {
    std::wistringstream in(data);
    in.imbue(std::locale::classic());
    SongStyles saved;
    std::wstring version;
    int count;
    if (!(in >> version >> std::quoted(saved.default_style) >> count) ||
        (version != L"SONG-STYLES-6" && version != L"SONG-STYLES-3" && version != L"SONG-STYLES-2" &&
         version != L"SONG-STYLES-1" && version != L"ALBUM-STYLES-1") || count < 0 || count > kMaxEntries) return false;
    for (int i = 0; i < count; ++i) {
        std::wstring name;
        LyricTheme theme;
        if (!(in >> std::quoted(name)) || name.empty() || !ReadTheme(in, theme, version == L"SONG-STYLES-1" || version == L"ALBUM-STYLES-1")) return false;
        if (!saved.themes.emplace(std::move(name), std::move(theme)).second) return false;
    }
    if (!(in >> count) || count < 0 || count > kMaxEntries) return false;
    for (int i = 0; i < count; ++i) {
        std::wstring song, name;
        if (!(in >> std::quoted(song)) || song.empty()) return false;
        if (version == L"ALBUM-STYLES-1") {
            std::wstring legacy_artist;
            if (!(in >> std::quoted(legacy_artist) >> std::quoted(name))) return false;
        } else {
            if (!(in >> std::quoted(name))) return false;
            if (saved.themes.count(name)) saved.assignments.emplace(SongId(std::move(song)), std::move(name));
        }
    }
    if (version == L"SONG-STYLES-3" || version == L"SONG-STYLES-6") {
        if (!(in >> count) || count < 0 || count > kMaxEntries) return false;
        for (int i = 0; i < count; ++i) {
            std::wstring song;
            LyricSections timeline;
            if (!(in >> std::quoted(song)) || song.empty() || !ReadSections(in, timeline, version == L"SONG-STYLES-6") ||
                !saved.sections.emplace(SongId(std::move(song)), std::move(timeline)).second) return false;
        }
    }
    if (!(in >> std::ws).eof()) return false;
    *this = std::move(saved);
    return true;
}

namespace {
std::wstring EncodeStyle(const std::wstring& name, const LyricTheme& theme) {
    std::wostringstream out;
    out.imbue(std::locale::classic());
    out << L"AIMP-LYRIC-STYLE-2 " << std::quoted(name) << ' ';
    WriteTheme(out, theme);
    return out.str();
}

bool WriteStyleText(const wchar_t* path, const std::wstring& text, int max_bytes = kMaxShareBytes) {
    if (text.size() > static_cast<size_t>(max_bytes)) return false;
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (!bytes || bytes > max_bytes) return false;
    std::string utf8(bytes, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
        static_cast<int>(text.size()), utf8.data(), bytes, nullptr, nullptr)) return false;
    std::ofstream file(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    file.write(utf8.data(), bytes);
    file.close();
    return static_cast<bool>(file);
}

bool ReadStyleText(const wchar_t* path, std::wstring& text) {
    std::ifstream file(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size > kMaxShareBytes) return false;
    std::string utf8(static_cast<size_t>(size), '\0');
    if (!file.seekg(0).read(utf8.data(), static_cast<std::streamsize>(size))) return false;
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
        static_cast<int>(utf8.size()), nullptr, 0);
    if (!chars) return false;
    text.assign(chars, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
        static_cast<int>(utf8.size()), text.data(), chars)) return false;
    if (!text.empty() && text.front() == 0xfeff) text.erase(0, 1);
    return true;
}

bool DecodeStyle(const std::wstring& text, std::wstring& name, LyricTheme& theme) {
    std::wistringstream in(text);
    in.imbue(std::locale::classic());
    std::wstring version;
    if (!(in >> version >> std::quoted(name)) || (version != L"AIMP-LYRIC-STYLE-2" && version != L"AIMP-LYRIC-STYLE-1")) return false;
    name = TrimStyleText(std::move(name));
    return !name.empty() && name.size() <= 120 && ReadTheme(in, theme, version == L"AIMP-LYRIC-STYLE-1") && (in >> std::ws).eof();
}

}

std::wstring EncodeLyricSections(const LyricSections& sections) {
    std::wostringstream out;
    const bool line_overrides = HasLineOverrides(sections);
    out << (line_overrides ? L"AIMP-LYRIC-SECTIONS-2 " : L"AIMP-LYRIC-SECTIONS-1 ");
    WriteSections(out, sections, line_overrides);
    return out.str();
}

bool DecodeLyricSections(const std::wstring& text, LyricSections& sections) {
    std::wstring version;
    std::wistringstream in(text);
    LyricSections parsed;
    if (!(in >> version) || (version != L"AIMP-LYRIC-SECTIONS-1" && version != L"AIMP-LYRIC-SECTIONS-2") ||
        !ReadSections(in, parsed, version == L"AIMP-LYRIC-SECTIONS-2") || !(in >> std::ws).eof()) return false;
    sections = std::move(parsed);
    return true;
}

bool ExportLyricSections(const wchar_t* path, const LyricSections& sections) {
    return WriteStyleText(path, EncodeLyricSections(sections));
}

bool ImportLyricSections(const wchar_t* path, LyricSections& sections) {
    std::wstring text;
    return ReadStyleText(path, text) && DecodeLyricSections(text, sections);
}
bool ExportStyleReferenceText(const wchar_t* path, const std::wstring& text) {
    return WriteStyleText(path, L"\uFEFF" + text, (std::numeric_limits<int>::max)());
}

bool ExportSongStyle(const wchar_t* path, const std::wstring& name, const LyricTheme& theme) {
    std::wstring json;
    return EncodeStylePackageJson(EncodeStyle(name, theme), nullptr, json) && WriteStyleText(path, json);
}

bool ImportSongStyle(const wchar_t* path, std::wstring& name, LyricTheme& theme) {
    std::wstring text;
    if (!ReadStyleText(path, text)) return false;
    const auto start = text.find_first_not_of(L" \t\r\n");
    if (start != std::wstring::npos && text[start] == L'{') {
        std::wstring style;
        return DecodeStylePackageJson(text, style, nullptr) && DecodeStyle(style, name, theme);
    }
    return DecodeStyle(text, name, theme);
}

std::vector<std::wstring> MissingStyleEffects(const LyricTheme& theme, const EffectRegistry& registry) {
    std::vector<std::wstring> missing;
    if (registry.Display(theme.display_mode).info.id != theme.display_mode) missing.push_back(theme.display_mode);
    if (registry.Reveal(theme.glyph_reveal).info.id != theme.glyph_reveal) missing.push_back(theme.glyph_reveal);
    return missing;
}

bool ExportSongStyleBundle(const wchar_t* path, const std::wstring& name, const LyricTheme& theme,
                           const EffectPack& effects) {
    const auto encoded_effects = effects.Encode();
    std::wstring json;
    return EncodeStylePackageJson(EncodeStyle(name, theme), &encoded_effects, json) &&
        WriteStyleText(path, json);
}

bool ImportSongStyleBundle(const wchar_t* path, std::wstring& name, LyricTheme& theme, EffectPack& effects) {
    std::wstring text;
    if (!ReadStyleText(path, text)) return false;
    std::wistringstream in(text);
    std::wstring version;
    in >> version;
    EffectPack parsed;
    if (!version.empty() && version.front() == L'{') {
        std::wstring style, pack;
        if (!DecodeStylePackageJson(text, style, &pack) ||
            !DecodeStyle(style, name, theme) || !EffectPack::Parse(pack, parsed)) return false;
    } else if (version == L"AIMP-LYRIC-BUNDLE-1") {
        std::wstring style, pack;
        if (!(in >> std::quoted(style) >> std::quoted(pack)) || !(in >> std::ws).eof() ||
            !DecodeStyle(style, name, theme) || !EffectPack::Parse(pack, parsed)) return false;
    } else if (!DecodeStyle(text, name, theme)) {
        return false;
    }
    effects = std::move(parsed);
    return true;
}
