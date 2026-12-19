#pragma once

#include "lyrics_window.h"

class StandaloneLyricsSettings {
public:
    static bool Save(const LyricsWindow& window, const std::wstring& path);
    static bool Load(LyricsWindow& window, const std::wstring& path);
};
