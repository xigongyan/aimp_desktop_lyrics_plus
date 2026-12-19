#include "song_section_tag.h"

#include <objbase.h>
#include <fileref.h>
#include <id3v2header.h>
#include <id3v2tag.h>
#include <mpegfile.h>
#include <textidentificationframe.h>
#include <tpropertymap.h>

#include <filesystem>

namespace {
const TagLib::String kSectionTag("AIMP_DESKTOP_LYRICS_PLUS_SECTIONS");
const TagLib::String kBundleTag("AIMP_DESKTOP_LYRICS_PLUS_BUNDLE_ID");
constexpr size_t kMaxTagCharacters = 256 * 1024;

bool IsSupportedFile(const std::filesystem::path& path) {
    auto extension = path.extension().wstring();
    if (!extension.empty()) CharLowerBuffW(extension.data(), static_cast<DWORD>(extension.size()));
    if (extension != L".mp3" && extension != L".flac" && extension != L".m4a" &&
        extension != L".ogg" && extension != L".opus") return false;
    std::error_code error;
    return path.is_absolute() && std::filesystem::is_regular_file(path, error);
}

struct TemporaryAudio {
    std::filesystem::path path;
    ~TemporaryAudio() { DeleteFileW(path.c_str()); }
};

bool SameFileVersion(const WIN32_FILE_ATTRIBUTE_DATA& a, const WIN32_FILE_ATTRIBUTE_DATA& b) {
    return a.nFileSizeHigh == b.nFileSizeHigh && a.nFileSizeLow == b.nFileSizeLow &&
           CompareFileTime(&a.ftLastWriteTime, &b.ftLastWriteTime) == 0;
}

SongSectionWriteResult FileWriteFailure() {
    const auto error = GetLastError();
    return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION
        ? SongSectionWriteResult::Busy : SongSectionWriteResult::Failed;
}

bool SaveTag(TagLib::FileRef& file, const TagLib::String& key, const TagLib::String& encoded, bool upgrade_id3,
                  bool& can_upgrade_id3) {
    const TagLib::StringList value(encoded);
    if (auto* mpeg = dynamic_cast<TagLib::MPEG::File*>(file.file())) {
        auto* tag = mpeg->ID3v2Tag(true);
        using Frame = TagLib::ID3v2::UserTextIdentificationFrame;
        while (auto* frame = Frame::find(tag, key)) tag->removeFrame(frame);
        if (!encoded.isEmpty()) tag->addFrame(new Frame(key, value, TagLib::String::UTF16));
        can_upgrade_id3 = tag->header()->majorVersion() == 3 && !upgrade_id3;
        const auto version = can_upgrade_id3 ? TagLib::ID3v2::v3 : TagLib::ID3v2::v4;
        return mpeg->save(TagLib::MPEG::File::ID3v2, TagLib::File::StripNone, version, TagLib::File::DoNotDuplicate);
    }
    auto properties = file.properties();
    if (encoded.isEmpty()) properties.erase(key);
    else properties.replace(key, value);
    return !file.setProperties(properties).contains(key) && file.save();
}
}

std::optional<LyricSections> ReadSongSectionTag(const std::wstring& song) {
    const std::filesystem::path path(song);
    if (!IsSupportedFile(path)) return std::nullopt;
    TagLib::FileRef file(path.c_str(), false);
    if (file.isNull()) return std::nullopt;
    const auto properties = file.properties();
    const auto found = properties.find(kSectionTag);
    if (found == properties.end() || found->second.size() != 1 ||
        found->second.front().size() > kMaxTagCharacters) return std::nullopt;
    LyricSections sections;
    if (!DecodeLyricSections(found->second.front().toWString(), sections)) return std::nullopt;
    return sections;
}

std::wstring ReadSongBundleTag(const std::wstring& song) {
    const std::filesystem::path path(song);
    if (!IsSupportedFile(path)) return {};
    TagLib::FileRef file(path.c_str(), false);
    if (file.isNull()) return {};
    const auto properties = file.properties();
    const auto found = properties.find(kBundleTag);
    if (found == properties.end() || found->second.size() != 1 || found->second.front().size() > 120)
        return {};
    const auto value = found->second.front().toWString();
    return value.find_first_not_of(L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._-") ==
        std::wstring::npos ? value : std::wstring{};
}

static SongSectionWriteResult WriteTag(const std::wstring& song, const TagLib::String& key,
                                       const std::wstring& encoded) {
    using Result = SongSectionWriteResult;
    const std::filesystem::path path(song);
    if (!IsSupportedFile(path)) return Result::Unsupported;
    if (encoded.size() > kMaxTagCharacters) return Result::Failed;
    WIN32_FILE_ATTRIBUTE_DATA original{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &original) ||
        (original.dwFileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_REPARSE_POINT))) return Result::Failed;

    const HANDLE replace_access = CreateFileW(path.c_str(), DELETE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (replace_access == INVALID_HANDLE_VALUE) return FileWriteFailure();
    CloseHandle(replace_access);

    GUID id{};
    wchar_t suffix[39]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, suffix, static_cast<int>(std::size(suffix))))
        return Result::Failed;
    auto temp_path = path.parent_path() / (std::wstring(L".aimp-lyrics-") + suffix + path.extension().wstring());
    const auto reservation = CreateFileW(temp_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                         FILE_ATTRIBUTE_NORMAL, nullptr);
    if (reservation == INVALID_HANDLE_VALUE) return FileWriteFailure();
    CloseHandle(reservation);
    TemporaryAudio temporary{std::move(temp_path)};
    bool verified = false;
    for (const bool upgrade_id3 : {false, true}) {
        if (!CopyFileW(path.c_str(), temporary.path.c_str(), FALSE)) return FileWriteFailure();
        TagLib::PropertyMap other_properties;
        bool can_upgrade_id3 = false;
        {
            TagLib::FileRef file(temporary.path.c_str(), false);
            if (file.isNull()) return Result::Failed;
            other_properties = file.properties();
            other_properties.erase(key);
            if (!SaveTag(file, key, TagLib::String(encoded), upgrade_id3, can_upgrade_id3)) return Result::Failed;
        }
        TagLib::FileRef file(temporary.path.c_str(), false);
        if (file.isNull()) return Result::Failed;
        auto properties = file.properties();
        const auto found = properties.find(key);
        if (encoded.empty() ? found != properties.end() :
            found == properties.end() || found->second.size() != 1 ||
            found->second.front().toWString() != encoded) return Result::Failed;
        properties.erase(key);
        verified = properties == other_properties;
        if (verified) break;
        // A v2.3 tag can already contain v2.4 frames. Retry on a fresh copy
        // so writing as v2.4 preserves fields the v2.3 renderer drops.
        if (!can_upgrade_id3) return Result::Failed;
    }
    if (!verified) return Result::Failed;
    WIN32_FILE_ATTRIBUTE_DATA current{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &current) ||
        !SameFileVersion(original, current)) return Result::Failed;
    return ReplaceFileW(path.c_str(), temporary.path.c_str(), nullptr, 0, nullptr, nullptr)
        ? Result::Saved : FileWriteFailure();
}

SongSectionWriteResult WriteSongSectionTag(const std::wstring& song, const LyricSections& sections) {
    return WriteTag(song, kSectionTag, EncodeLyricSections(sections));
}

SongSectionWriteResult WriteSongBundleTag(const std::wstring& song, const std::wstring& bundle) {
    return WriteTag(song, kBundleTag, bundle);
}
