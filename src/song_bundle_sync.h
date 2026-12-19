#pragma once

#include "online_bundle_catalog.h"
#include "plugin.h"

#include <deque>
#include <future>
#include <set>

class SongBundleSync {
public:
    explicit SongBundleSync(AimpLyricPlugin& plugin);
    ~SongBundleSync();
    void Start();
    void Watch(IAIMPPlaylist* playlist, bool baseline);
    void Unwatch(IAIMPPlaylist* playlist);
    void CheckSong(const std::wstring& song, bool reread);
    bool PostRefreshIfOffThread(bool force) const;
    void InspectSong(const std::wstring& song);
    bool RememberInstalled(const bundle_online::Entry& entry);
    void TagChanged(const std::wstring& song, const std::wstring& id);
    void SourceChanged();
    void Retry(const std::wstring& song);
    std::wstring StyleForId(const std::wstring& id) const;
    std::wstring IdForStyle(const std::wstring& style) const;
    std::wstring TaggedStyle(const std::wstring& song) const;
    bool HasFailedBundle(const std::wstring& song) const;
    std::wstring Status(const std::wstring& song) const;
    bool WriteWhenReleased(const std::wstring& song, const std::wstring& id);
    void LoadBindings(const std::wstring& text);

private:
    struct PlaylistWatch;
    struct Download {
        enum class Result { CatalogUnavailable, NotListed, Failed, Ready };
        Result result = Result::Failed;
        std::wstring id, name;
        LyricTheme theme;
        EffectPack effects;
        std::vector<bundle_online::Entry> catalog;
    };
    struct Failure {
        Download::Result result;
        ULONGLONG retry_after;
    };
    struct Write {
        SectionSavePlayback playback;
        std::wstring id;
        unsigned attempts = 10;
    };

    static LRESULT CALLBACK WindowProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void Poll();
    void ScanPlaylist(PlaylistWatch& watch);
    void QueueDownload(const std::wstring& song);
    void StartDownload();
    void FinishDownload(Download result);
    void ApplyDeferred();
    void RetryWrite();
    bool Install(const Download& download);
    void UpdateSettings();

    AimpLyricPlugin& m_plugin;
    HWND m_host = nullptr;
    DWORD m_owner_thread = 0;
    std::vector<Microsoft::WRL::ComPtr<PlaylistWatch>> m_playlists;
    std::deque<std::wstring> m_tag_queue;
    std::set<std::wstring> m_queued_tags;
    std::set<std::wstring> m_tag_writes;
    std::set<std::wstring> m_automatic_retries;
    using Tags = std::vector<std::pair<std::wstring, std::wstring>>;
    std::future<Tags> m_tag_task;
    std::map<std::wstring, std::wstring> m_tags;
    std::map<std::wstring, std::wstring> m_bindings;
    std::map<std::wstring, Failure> m_failures;
    std::deque<std::wstring> m_download_queue;
    std::future<Download> m_download;
    std::wstring m_downloading, m_request_source;
    bool m_discard_download = false;
    std::vector<bundle_online::Entry> m_catalog;
    ULONGLONG m_catalog_expires = 0;
    ULONGLONG m_source_retry_after = 0;
    std::wstring m_deferred_song;
    int m_deferred_cue = -1;
    std::optional<Write> m_write;
    std::map<std::wstring, std::wstring> m_write_status;
};
