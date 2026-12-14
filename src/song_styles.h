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

    const LyricTheme* Resolve(const std::wstring& song) const;
    std::wstring Encode() const;
    bool Decode(const std::wstring& data);
};

bool ExportSongStyle(const wchar_t* path, const std::wstring& name, const LyricTheme& theme);
bool ImportSongStyle(const wchar_t* path, std::wstring& name, LyricTheme& theme);

std::vector<std::wstring> MissingStyleEffects(const LyricTheme& theme, const EffectRegistry& registry);
bool ExportSongStyleBundle(const wchar_t* path, const std::wstring& name, const LyricTheme& theme,
                           const EffectPack& effects);
bool ImportSongStyleBundle(const wchar_t* path, std::wstring& name, LyricTheme& theme, EffectPack& effects);
