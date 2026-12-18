#pragma once

#include "lyrics_window.h"

namespace lyrics_render {

std::wstring to_wstr(const std::string& s);
std::string to_utf8(const std::wstring& w);
std::string read_str(const std::string& data, const std::string& key);
int read_int(const std::string& line, const std::string& key, int def);
void wline(std::string& out, const std::string& key, const std::string& val);

} // namespace lyrics_render
