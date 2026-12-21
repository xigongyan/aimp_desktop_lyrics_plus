#include "song_styles.h"

#include <filesystem>
#include <iostream>

int main() {
    SongStyles styles;
    LyricTheme ocean;
    ocean.glyph_reveal = L"ink-spread";
    ocean.base_glow = {D2D1_COLOR_F{0.25f, 0.5f, 1.0f, 1.0f}, 12};
    ocean.played_glow.radius = 2;
    ocean.font_face_label = L"\u5e38\u89c4";
    ocean.background_enabled = true;
    LyricTheme concert;
    concert.display_mode = L"line-relay";
    styles.themes.emplace(L"\u6d41\u5149 \"Blue\"", ocean);
    styles.themes.emplace(L"Concert", concert);
    styles.default_style = L"Concert";
    const auto first_song = SongId(L"E:\\Music\\first.flac");
    const auto second_song = SongId(L"E:\\Music\\second.flac");
    styles.assignments.emplace(first_song, L"\u6d41\u5149 \"Blue\"");
    styles.sections[first_song].emplace(72100, LyricSection{L"Chorus", L"festival-fireworks"});
    styles.sections[first_song].emplace(108000, LyricSection{L"Verse", L""});

    SongStyles restored;
    if (!restored.Decode(styles.Encode()) || restored.Encode() != styles.Encode()) return 1;
    const auto& timeline = restored.sections.at(first_song);
    if (timeline.size() != 2 || timeline.at(72100).display_effect != L"festival-fireworks" ||
        !timeline.at(108000).display_effect.empty() || restored.sections.count(second_song)) return 24;
    if (FindLyricSection(timeline, 72099) || FindLyricSection(timeline, 72100) != &timeline.at(72100) ||
        FindLyricSection(timeline, 107999) != &timeline.at(72100) ||
        FindLyricSection(timeline, 108000) != &timeline.at(108000)) return 27;
    const auto section_file = std::filesystem::temp_directory_path() / L"aimp-lyric-test.aimplsections";
    LyricSections shared;
    if (!ExportLyricSections(section_file.c_str(), timeline) || !ImportLyricSections(section_file.c_str(), shared) ||
        shared.size() != timeline.size() || shared.at(72100).label != L"Chorus") return 25;
    std::filesystem::remove(section_file);
    auto with_line_options = styles;
    auto& marked = with_line_options.sections.at(first_song);
    marked.emplace(85000, LyricSection{L"One line", L"", L"soft-edge", true});
    SongStyles line_options;
    if (!line_options.Decode(with_line_options.Encode()) || line_options.Encode() != with_line_options.Encode() ||
        FindLyricSection(marked, 85000) != &marked.at(72100) ||
        FindLyricSection(marked, 108000) != &marked.at(108000)) return 28;
    if (!ExportLyricSections(section_file.c_str(), marked) || !ImportLyricSections(section_file.c_str(), shared) ||
        !shared.at(85000).reverse_style || shared.at(85000).reveal_effect != L"soft-edge") return 29;
    std::filesystem::remove(section_file);
    const auto* exact = restored.Resolve(SongId(L"e:\\music\\FIRST.FLAC"));
    const auto* other = restored.Resolve(second_song);
    if (!exact || exact->glyph_reveal != L"ink-spread" ||
        !other || other->display_mode != L"line-relay" ||
        restored.Resolve({}) != other) return 2;
    if (restored.Decode(L"SONG-STYLES-1 \"\" 1 \"truncated\"") ||
        restored.Encode() != styles.Encode()) return 3;
    restored.themes.erase(L"\u6d41\u5149 \"Blue\"");
    if (restored.Resolve(first_song) != other) return 4;
    restored.default_style.clear();
    if (restored.Resolve(second_song)) return 5;

    auto prior = styles;
    prior.sections.clear();
    auto legacy = prior.Encode();
    auto v2 = legacy.substr(0, legacy.size() - 2);
    v2.replace(0, std::wstring(L"SONG-STYLES-3").size(), L"SONG-STYLES-2");
    SongStyles v2_loaded;
    if (!v2_loaded.Decode(v2) || !v2_loaded.sections.empty() ||
        v2_loaded.assignments != styles.assignments) return 26;
    legacy.replace(0, std::wstring(L"SONG-STYLES-2").size(), L"ALBUM-STYLES-1");
    const auto relay = legacy.find(L"\"line-relay\" \"left-to-right\"");
    if (relay == std::wstring::npos) return 10;
    legacy.replace(relay, std::wstring(L"\"line-relay\" \"left-to-right\"").size(), L"4 0");
    const auto crossfade = legacy.find(L"\"crossfade\" \"ink-spread\"");
    if (crossfade == std::wstring::npos) return 11;
    legacy.replace(crossfade, std::wstring(L"\"crossfade\" \"ink-spread\"").size(), L"3 4");
    legacy.erase(legacy.rfind(L" 1 \"") + 1);
    legacy += L"1 \"Old Album\" \"Artist\" \"Concert\" ";
    SongStyles migrated;
    if (!migrated.Decode(legacy) || !migrated.assignments.empty() ||
        migrated.default_style != styles.default_style || migrated.themes.size() != 2) return 8;
    const auto cue1 = MakeSongEntry(L"E:\\Music\\disc.cue:1", L"Same title", L"Artist");
    const auto cue2 = MakeSongEntry(L"E:\\Music\\disc.cue:2", L"Same title", L"Artist");
    if (cue1.id == cue2.id || cue1.label != cue2.label ||
        SongId(L"https://host/Track") == SongId(L"https://host/track")) return 9;

    ocean.display_mode = L"example.slow-crossfade";
    ocean.glyph_reveal = L"example.downward";
    const auto file = std::filesystem::temp_directory_path() /
        (L"aimp-lyric-style-test-" + std::to_wstring(GetCurrentProcessId()) + L".aimplstyle");
    const std::wstring original_name = L"\u6d41\u5149 \"Blue\"";
    std::wstring imported_name;
    LyricTheme imported;
    EffectPack included;
    EffectRegistry clean;
    const bool standalone = ExportSongStyle(file.c_str(), original_name, ocean) &&
        ImportSongStyleBundle(file.c_str(), imported_name, imported, included);
    if (!standalone || imported_name != original_name || !included.displays.empty() ||
        !included.reveals.empty() || MissingStyleEffects(imported, clean).size() != 2) return 6;

    EffectPack available;
    if (!EffectPack::Parse(
            L"AIMP-LYRIC-EFFECTS-1\n"
            L"display example.slow-crossfade \"Slow\" - 420 single linear 0 0 1 0 0 1 0 0 0.46 0.86 0.65 "
            L"split1 0.5 35 75 200 280 74 -22 -5 -74 22 5\n"
            L"reveal example.downward \"Downward\" - radial 0 1 0.18 0 0.975 0.74 "
            L"script1 \"t\" ahead1 3 script1 \"t 0.5 *\"\n"
            L"reveal example.other \"Other\" - fade 1 0 0.18 0 0.975 0.74\n", available)) return 12;
    EffectRegistry source;
    if (!source.Add(available)) return 13;
    const bool round_trip = ExportSongStyleBundle(file.c_str(), original_name, ocean,
        source.Dependencies(ocean.display_mode, ocean.glyph_reveal)) &&
        ImportSongStyleBundle(file.c_str(), imported_name, imported, included);
    std::error_code cleanup_error;
    std::filesystem::remove(file, cleanup_error);
    if (!round_trip || imported_name != original_name || included.displays.size() != 1 ||
        included.reveals.size() != 1 || !clean.Add(included) ||
        !MissingStyleEffects(imported, clean).empty() ||
        !included.displays.front().split || included.displays.front().split->lower_rotation != 5 ||
        included.displays.front().split->fade_end_ms != 280 ||
        included.reveals.front().mask != RevealMask::Radial ||
        included.reveals.front().preview_distance != 3 ||
        included.reveals.front().preview_script.Evaluate(0.5f, 0.0f) != 0.25f) return 14;

    SongStyles exported;
    SongStyles original;
    exported.themes.emplace(imported_name, imported);
    original.themes.emplace(original_name, ocean);
    if (exported.Encode() != original.Encode()) return 7;
    std::cout << "Song matching, fallback, missing effects and style bundle sharing passed.\n";
}
