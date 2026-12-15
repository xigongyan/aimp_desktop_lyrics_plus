#include <filesystem>
#include <fstream>
#include "lyrics_provider.h"
#include "simple_chardet.h"

#include <algorithm>
#include <cstdlib>
#include <climits>
#include <iterator>
#include <locale>
#include <sstream>
#include <windows.h>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static bool all_digits(const std::wstring& s) {
    if (s.empty()) return false;
    for (wchar_t c : s)
        if (c < L'0' || c > L'9') return false;
    return true;
}

static int parse_timestamp(const std::wstring& inner) {
    const auto colon = inner.find(L':');
    if (colon == std::wstring::npos) return -1;
    const auto dot = inner.find(L'.', colon + 1);
    const auto minutes = inner.substr(0, colon);
    const auto seconds = inner.substr(colon + 1, dot == std::wstring::npos
        ? std::wstring::npos : dot - colon - 1);
    if (!all_digits(minutes) || !all_digits(seconds)) return -1;

    int fraction_ms = 0;
    if (dot != std::wstring::npos) {
        const auto fraction = inner.substr(dot + 1);
        if (!all_digits(fraction)) return -1;
        fraction_ms = std::stoi((fraction + L"000").substr(0, 3));
    }
    const int64_t ms = (std::wcstol(minutes.c_str(), nullptr, 10) * int64_t{60}
        + std::wcstol(seconds.c_str(), nullptr, 10)) * 1000 + fraction_ms;
    return ms <= INT_MAX ? static_cast<int>(ms) : -1;
}

static std::wstring trim(const std::wstring& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == L' ' || s[b] == L'\t' || s[b] == L'\r')) ++b;
    while (e > b && (s[e-1] == L' ' || s[e-1] == L'\t' || s[e-1] == L'\r')) --e;
    return s.substr(b, e - b);
}

// Keep inline timestamps as UTF-16 text ranges while removing the tags.
static LyricLine parse_word_tags(const std::wstring& text, int line_ms) {
    LyricLine line;
    line.time_ms = line_ms;
    line.text.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        if (text[i] == L'<') {
            const auto close = text.find_first_of(L"<>", i + 1);
            if (close != std::wstring::npos && text[close] == L'>') {
                const int timestamp = parse_timestamp(text.substr(i + 1, close - i - 1));
                if (timestamp >= 0) {
                    if (line.words.empty() && !line.text.empty())
                        line.words.push_back({0, 0, static_cast<uint32_t>(line.text.size())});
                    const int offset = timestamp - line_ms;
                    if (!line.words.empty()) line.words.back().end_offset_ms = offset;
                    line.words.push_back({offset, static_cast<uint32_t>(line.text.size()), 0});
                    i = close + 1;
                    continue;
                }
            }
        }
        line.text += text[i++];
        if (!line.words.empty()) ++line.words.back().length;
    }
    line.words.erase(std::remove_if(line.words.begin(), line.words.end(),
        [](const LyricWord& word) { return word.length == 0; }), line.words.end());
    return line;
}

static bool parse_meta(const std::wstring& line, LyricData& out) {
    if (line.size() < 4 || line[0] != L'[') return false;
    auto close = line.find(L']', 1);
    if (close == std::wstring::npos) return false;
    auto inner = line.substr(1, close - 1);
    auto colon = inner.find(L':');
    if (colon == std::wstring::npos) return false;
    auto key   = inner.substr(0, colon + 1);
    auto value = trim(inner.substr(colon + 1));

    if (key == L"ti:") {
        out.title = value;
        return true;
    }
    if (key == L"ar:") {
        out.artist = value;
        return true;
    }
    if (key == L"offset:") {
        out.offset_ms = std::wcstol(value.c_str(), nullptr, 10);
        return true;
    }
    // Unknown [key:value] tags (e.g. [al:...], [by:...]) are metadata too -
    // consume them so they never render as lyric lines.
    return true;
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

bool ParseLRC(const std::wstring& content, LyricData& out) {
    out = LyricData{};
    std::wistringstream iss(content);
    std::wstring line;
    std::vector<LyricLine> raw;
    std::vector<LyricLine> untimed;

    while (std::getline(iss, line)) {
        line = trim(line);
        if (line.empty()) continue;

        // Collect all timestamps on this line
        std::vector<int> stamps;
        size_t pos = 0;
        while (pos < line.size() && line[pos] == L'[') {
            auto close = line.find(L']', pos);
            if (close == std::wstring::npos) break;
            const int t = parse_timestamp(line.substr(pos + 1, close - pos - 1));
            if (t >= 0) {
                stamps.push_back(t);
                pos = close + 1;
            } else {
                break; // not a timestamp
            }
        }

        if (!stamps.empty()) {
            auto parsed = parse_word_tags(trim(line.substr(pos)), stamps.front());
            if (!trim(parsed.text).empty()) {
                for (int timestamp : stamps) {
                    parsed.time_ms = timestamp;
                    raw.push_back(parsed);
                    ++out.timed_lines;
                }
            }
        } else if (!parse_meta(line, out)) {
            auto parsed = parse_word_tags(line, 0);
            parsed.words.clear();
            parsed.has_timestamp = false;
            untimed.push_back(std::move(parsed));
        }
    }

    std::stable_sort(raw.begin(), raw.end(),
        [](const LyricLine& a, const LyricLine& b) { return a.time_ms < b.time_ms; });

    // The first timed entry is the original and the second is its translation.
    std::vector<LyricLine> merged;
    merged.reserve(raw.size() + untimed.size());
    for (auto& line : raw) {
        if (!merged.empty() && merged.back().time_ms == line.time_ms) {
            if (merged.back().translation.empty() && merged.back().text != line.text) {
                merged.back().translation = std::move(line.text);
                merged.back().translation_words = std::move(line.words);
            }
        } else {
            merged.push_back(std::move(line));
        }
    }
    merged.insert(merged.begin(), std::make_move_iterator(untimed.begin()),
                  std::make_move_iterator(untimed.end()));

    out.lines = std::move(merged);
    return !out.lines.empty();
}

// ---------------------------------------------------------------------------
// Encoding detection / decoding (simple_chardet)
// ---------------------------------------------------------------------------

static std::wstring mb_to_wide(UINT cp, const char* p, int n) {
    if (n <= 0) return {};
    int wlen = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, p, n, nullptr, 0);
    if (wlen <= 0)
        wlen = MultiByteToWideChar(cp, 0, p, n, nullptr, 0);  // lenient fallback
    if (wlen <= 0) return {};
    std::wstring out(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(cp, 0, p, n, &out[0], wlen);
    return out;
}

static std::wstring decode_utf16(const char* p, size_t n, bool big_endian) {
    const auto* b = reinterpret_cast<const unsigned char*>(p);
    size_t off = 0;
    // The detector only reports UTF-16 when a BOM is present.
    if (n >= 2 && ((b[0] == 0xFF && b[1] == 0xFE) ||
                   (b[0] == 0xFE && b[1] == 0xFF)))
        off = 2;
    std::wstring out;
    out.reserve((n - off) / 2);
    for (size_t i = off; i + 1 < n; i += 2) {
        wchar_t c = big_endian
            ? static_cast<wchar_t>((b[i] << 8) | b[i + 1])
            : static_cast<wchar_t>(b[i] | (b[i + 1] << 8));
        out.push_back(c);
    }
    return out;
}

// Converts raw LRC file bytes to wide text, detecting the encoding with
// simple_chardet (UTF-8 / GBK / Shift_JIS, plus ASCII and BOM'd UTF-16).
static std::wstring decode_lyrics_bytes(const std::string& raw) {
    using simple_chardet::Encoding;
    const simple_chardet::Result r = simple_chardet::Detect(raw);
    const char* p = raw.data();
    const size_t n = raw.size();

    switch (r.encoding) {
        case Encoding::UTF8_BOM:
            if (n >= 3 && static_cast<unsigned char>(p[0]) == 0xEF &&
                static_cast<unsigned char>(p[1]) == 0xBB &&
                static_cast<unsigned char>(p[2]) == 0xBF)
                return mb_to_wide(CP_UTF8, p + 3, static_cast<int>(n - 3));
            return mb_to_wide(CP_UTF8, p, static_cast<int>(n));
        case Encoding::UTF8:
        case Encoding::ASCII:
            return mb_to_wide(CP_UTF8, p, static_cast<int>(n));
        case Encoding::GBK:
            return mb_to_wide(936, p, static_cast<int>(n));
        case Encoding::ShiftJIS:
            return mb_to_wide(932, p, static_cast<int>(n));
        case Encoding::UTF16_LE:
            return decode_utf16(p, n, false);
        case Encoding::UTF16_BE:
            return decode_utf16(p, n, true);
        default:
            // Unknown: lenient UTF-8 fallback. Same intent as the old
            // codecvt path, except invalid input no longer throws.
            return mb_to_wide(CP_UTF8, p, static_cast<int>(n));
    }
}

bool ParseLRC(const std::string& content, LyricData& out) {
    return ParseLRC(decode_lyrics_bytes(content), out);
}

bool ReadTimedLrcFile(const wchar_t* path, LyricData& out) {
    std::ifstream file(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size >= 512 * 1024) return false;
    std::string bytes(static_cast<size_t>(size), '\0');
    if (!file.seekg(0).read(bytes.data(), static_cast<std::streamsize>(size))) return false;
    LyricData lyrics;
    if (!ParseLRC(bytes, lyrics) || lyrics.timed_lines <= 0 || lyrics.lines.empty()) return false;
    out = std::move(lyrics);
    return true;
}

int FindLineIndex(const LyricData& data, int current_ms) {
    if (data.lines.empty()) return -1;
    // Binary search for the last line with time_ms <= current_ms
    auto it = std::upper_bound(data.lines.begin(), data.lines.end(), current_ms,
        [](int val, const LyricLine& ln) { return val < ln.time_ms; });
    if (it == data.lines.begin()) return -1;
    return static_cast<int>(it - data.lines.begin()) - 1;
}
