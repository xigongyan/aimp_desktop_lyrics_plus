#pragma once

#include "song_styles.h"

std::optional<LyricSections> ReadSongSectionTag(const std::wstring& song);
std::wstring ReadSongBundleTag(const std::wstring& song);
enum class SongSectionWriteResult { Saved, Busy, Unsupported, Failed };
SongSectionWriteResult WriteSongSectionTag(const std::wstring& song, const LyricSections& sections);
SongSectionWriteResult WriteSongBundleTag(const std::wstring& song, const std::wstring& bundle);
