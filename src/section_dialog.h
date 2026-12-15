#pragma once

#include "song_styles.h"

class AimpLyricPlugin;

void EditLyricSections(HWND owner, AimpLyricPlugin& plugin, const LyricsWindow& lyrics,
                       const SongEntry& song,
                       std::function<std::wstring(const wchar_t*, const wchar_t*)> translate);
