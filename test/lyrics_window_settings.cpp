#include "lyrics_window_settings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

std::wstring to_wstr(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string to_utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::string read_str(const std::string& data, const std::string& key) {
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

int read_int(const std::string& line, const std::string& key, int def) {
    auto s = read_str(line, key);
    return s.empty() ? def : std::atoi(s.c_str());
}

void wline(std::string& out, const std::string& key, const std::string& val) {
    out += key + " " + val + "\n";
}

} // namespace

bool StandaloneLyricsSettings::Save(const LyricsWindow& window, const std::wstring& path) {
    std::string out;
    wline(out, "font_name",         to_utf8(window.m_theme.font_name));
    wline(out, "font_face_label", to_utf8(window.m_theme.font_face_label));
    wline(out, "font_weight",       std::to_string((int)window.m_theme.font_weight));
    wline(out, "font_style", std::to_string(static_cast<int>(window.m_theme.font_style)));
    wline(out, "display_effect", to_utf8(window.m_theme.display_mode));
    wline(out, "unplayed_gradient_midpoint", std::to_string(window.m_theme.unplayed_gradient_midpoint));
    wline(out, "played_gradient_midpoint", std::to_string(window.m_theme.played_gradient_midpoint));
    wline(out, "glyph_effect", to_utf8(window.m_theme.glyph_reveal));
    wline(out, "highlight_enabled", std::to_string(window.m_theme.highlight_enabled));
    wline(out, "glow_enabled", std::to_string(window.m_theme.glow_enabled));
    wline(out, "font_size_current", std::to_string((int)(window.m_theme.font_size_current * 10)));
    wline(out, "font_size_normal",  std::to_string((int)(window.m_theme.font_size_normal * 10)));
    auto c2h = [](D2D1_COLOR_F c) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%02X%02X%02X",
                 static_cast<unsigned>(std::lround(c.r * 255)),
                 static_cast<unsigned>(std::lround(c.g * 255)),
                 static_cast<unsigned>(std::lround(c.b * 255)));
        return std::string(buf);
    };
    wline(out, "base_glow_radius", std::to_string(window.m_theme.base_glow.radius));
    wline(out, "played_glow_radius", std::to_string(window.m_theme.played_glow.radius));
    if (window.m_theme.base_glow.color) wline(out, "base_glow_color", c2h(*window.m_theme.base_glow.color));
    if (window.m_theme.played_glow.color) wline(out, "played_glow_color", c2h(*window.m_theme.played_glow.color));
    wline(out, "color_current", c2h(window.m_theme.text_current));
    wline(out, "color_next",    c2h(window.m_theme.text_next));
    wline(out, "color_outline", c2h(window.m_theme.outline));
    wline(out, "color_outline_next", c2h(window.m_theme.outline_next));
    wline(out, "color_current_end", c2h(window.m_theme.text_current_end));
    wline(out, "color_next_end",    c2h(window.m_theme.text_next_end));
    wline(out, "background_enabled", std::to_string(window.m_theme.background_enabled ? 1 : 0));
    wline(out, "background_color",   c2h(window.m_theme.background));
    wline(out, "background_opacity", std::to_string((int)(window.m_theme.background.a * 100)));
    wline(out, "opacity",       std::to_string((int)(window.m_theme.text_current.a * 100)));
    wline(out, "opacity_next",  std::to_string((int)(window.m_theme.text_next.a * 100)));
    wline(out, "pinned",        std::to_string(window.m_pinned ? 1 : 0));
    wline(out, "locked",        std::to_string(window.m_locked ? 1 : 0));
    wline(out, "show_translation", std::to_string(window.m_show_translation ? 1 : 0));

    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    WriteFile(h, out.c_str(), (DWORD)out.size(), &written, nullptr);
    CloseHandle(h);
    return true;
}

bool StandaloneLyricsSettings::Load(LyricsWindow& window, const std::wstring& path) {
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

    window.m_theme.font_name         = to_wstr(read_str(raw, "font_name"));
    window.m_theme.font_face_label = to_wstr(read_str(raw, "font_face_label"));
    window.m_theme.font_weight       = (DWRITE_FONT_WEIGHT)read_int(raw, "font_weight", (int)DWRITE_FONT_WEIGHT_REGULAR);
    window.m_theme.font_style = read_int(raw, "font_style", 0) == DWRITE_FONT_STYLE_ITALIC
        ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
    window.m_theme.display_mode = to_wstr(read_str(raw, "display_effect"));
    if (window.m_theme.display_mode.empty()) window.m_theme.display_mode = LegacyDisplayEffectId(read_int(raw, "display_mode", 0));
    window.m_theme.unplayed_gradient_midpoint = std::clamp(read_int(raw, "unplayed_gradient_midpoint", 50), 1, 99);
    window.m_theme.played_gradient_midpoint = std::clamp(read_int(raw, "played_gradient_midpoint", 50), 1, 99);
    window.m_theme.glyph_reveal = to_wstr(read_str(raw, "glyph_effect"));
    if (window.m_theme.glyph_reveal.empty()) window.m_theme.glyph_reveal = LegacyRevealEffectId(read_int(raw, "glyph_reveal", 0));
    window.SelectDisplayEffect(window.DisplayTime());
    window.m_reveal_effect = window.m_effects.Reveal(window.m_theme.glyph_reveal);
    window.m_theme.highlight_enabled = read_int(raw, "highlight_enabled", 1) != 0;
    window.m_theme.glow_enabled = read_int(raw, "glow_enabled", 0) != 0;
    const auto read_glow = [&](const char* color_key, const char* radius_key) {
        LyricGlow glow;
        const auto hex = read_str(raw, color_key);
        if (hex.size() == 6) glow.color = h2c(hex);
        glow.radius = std::clamp(read_int(raw, radius_key, kDefaultGlowRadius), 0, kMaxGlowRadius);
        return glow;
    };
    window.m_theme.base_glow = read_glow("base_glow_color", "base_glow_radius");
    window.m_theme.played_glow = read_glow("played_glow_color", "played_glow_radius");
    window.m_theme.font_size_current = read_int(raw, "font_size_current", 384) / 10.0f;
    window.m_theme.font_size_normal  = read_int(raw, "font_size_normal", 320) / 10.0f;
    window.m_theme.text_current      = h2c(read_str(raw, "color_current"));
    window.m_theme.text_next         = h2c(read_str(raw, "color_next"));
    window.m_theme.outline           = h2c(read_str(raw, "color_outline"));
    window.m_theme.outline_next      = h2c(read_str(raw, "color_outline_next"));
    window.m_theme.text_current_end  = h2c(read_str(raw, "color_current_end"));
    window.m_theme.text_next_end     = h2c(read_str(raw, "color_next_end"));
    window.m_theme.background_enabled = read_int(raw, "background_enabled", 0) != 0;
    const std::string background_hex = read_str(raw, "background_color");
    window.m_theme.background         = background_hex.empty()
        ? D2D1_COLOR_F{0, 0, 0, 1} : h2c(background_hex);
    float background_opacity  = read_int(raw, "background_opacity", 45) / 100.0f;
    if (background_opacity < 0.0f) background_opacity = 0.0f;
    if (background_opacity > 1.0f) background_opacity = 1.0f;
    window.m_theme.background.a      = background_opacity;
    float opacity             = read_int(raw, "opacity", 100) / 100.0f;
    if (opacity < 0.1f) opacity = 0.1f;
    if (opacity > 1.0f) opacity = 1.0f;
    window.m_theme.text_current.a    = opacity;
    window.m_theme.outline.a         = opacity * 0.75f;
    float opacity_next        = read_int(raw, "opacity_next", 100) / 100.0f;
    if (opacity_next < 0.1f) opacity_next = 0.1f;
    if (opacity_next > 1.0f) opacity_next = 1.0f;
    window.m_theme.text_next.a       = opacity_next;
    window.m_theme.outline_next.a    = opacity_next * 0.75f;
    window.m_theme.text_current_end.a = window.m_theme.text_current.a;
    window.m_theme.text_next_end.a    = window.m_theme.text_next.a;
    window.m_pinned                  = read_int(raw, "pinned", 1) != 0;
    const bool locked         = read_int(raw, "locked", 0) != 0;
    window.m_show_translation        = read_int(raw, "show_translation", 0) != 0;

    if (window.m_theme.font_name.empty()) window.m_theme.font_name = L"\u5FAE\u8F6F\u96C5\u9ED1";
    if (window.m_dw_factory) window.CreateFonts();
    window.RebuildGradientBrushes();
    // Apply pinned state
    LONG_PTR ex = GetWindowLongPtr(window.m_hwnd, GWL_EXSTYLE);
    if (window.m_pinned) ex |= WS_EX_TOPMOST; else ex &= ~WS_EX_TOPMOST;
    SetWindowLongPtr(window.m_hwnd, GWL_EXSTYLE, ex);
    ::SetWindowPos(window.m_hwnd, window.m_pinned ? HWND_TOPMOST : HWND_NOTOPMOST,
                   0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    window.SetLocked(locked);
    return true;
}
