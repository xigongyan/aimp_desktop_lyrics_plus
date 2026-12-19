#pragma once

#include "lyrics_window.h"
#include <map>

struct SongEntry {
    std::wstring id;
    std::wstring label;
};

std::wstring SongId(std::wstring uri);
SongEntry MakeSongEntry(std::wstring uri, std::wstring title = {}, std::wstring artist = {});
std::wstring TrimStyleText(std::wstring text);

struct SongStyles {
    std::map<std::wstring, LyricTheme> themes;
    std::map<std::wstring, std::wstring> assignments;
    std::wstring default_style;
    std::map<std::wstring, LyricSections> sections;

    const LyricTheme* Resolve(const std::wstring& song) const;
    std::wstring Encode() const;
    bool Decode(const std::wstring& data);
};

inline constexpr size_t kMaxLyricSections = 512;
std::wstring EncodeLyricSections(const LyricSections& sections);
bool DecodeLyricSections(const std::wstring& text, LyricSections& sections);
bool ExportLyricSections(const wchar_t* path, const LyricSections& sections);
bool ImportLyricSections(const wchar_t* path, LyricSections& sections);

bool ExportStyleReferenceText(const wchar_t* path, const std::wstring& text);

bool ExportSongStyle(const wchar_t* path, const std::wstring& name, const LyricTheme& theme);

std::vector<std::wstring> MissingStyleEffects(const LyricTheme& theme, const EffectRegistry& registry);
bool ExportSongStyleBundle(const wchar_t* path, const std::wstring& name, const LyricTheme& theme,
                           const EffectPack& effects);
bool DecodeSongStyleBundle(const std::wstring& text, std::wstring& name, LyricTheme& theme, EffectPack& effects);
bool ImportSongStyleBundle(const wchar_t* path, std::wstring& name, LyricTheme& theme, EffectPack& effects);
