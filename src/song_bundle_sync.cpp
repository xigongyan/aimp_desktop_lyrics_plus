#include "song_bundle_sync.h"
#include "options_frame.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <commctrl.h>
#include <iomanip>
#include <sstream>

namespace {
constexpr UINT_PTR kSongBundleTimer = 0x4C60;
constexpr UINT kRefreshSongStyle = WM_APP + 0x4C;
using namespace std::chrono_literals;

std::wstring PlaylistSong(IAIMPPlaylist* playlist, int index) {
    Microsoft::WRL::ComPtr<IAIMPPlaylistItem> item;
    Microsoft::WRL::ComPtr<IAIMPString> uri;
    if (FAILED(playlist->GetItem(index, IID_IAIMPPlaylistItem,
            reinterpret_cast<void**>(item.GetAddressOf()))) || !item ||
        FAILED(item->GetValueAsObject(AIMP_PLAYLISTITEM_PROPID_FILENAME, IID_IAIMPString,
            reinterpret_cast<void**>(uri.GetAddressOf()))) || !uri)
        return {};
    return SongId(std::wstring(uri->GetData(), uri->GetLength()));
}
}

struct SongBundleSync::PlaylistWatch : IAIMPPlaylistListener {
    explicit PlaylistWatch(IAIMPPlaylist* list, bool initial)
        : playlist(list), baseline(initial) {}
    HRESULT WINAPI QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != IID_IUnknown && id != IID_IAIMPPlaylistListener) return E_NOINTERFACE;
        *out = static_cast<IAIMPPlaylistListener*>(this);
        AddRef();
        return S_OK;
    }
    ULONG WINAPI AddRef() override { return InterlockedIncrement(&refs); }
    ULONG WINAPI Release() override {
        const auto remaining = InterlockedDecrement(&refs);
        if (!remaining) delete this;
        return remaining;
    }
    void WINAPI Activated() override {}
    void WINAPI Changed(LongWord flags) override {
        if (flags & AIMP_PLAYLIST_NOTIFY_CONTENT) dirty = true;
    }
    void WINAPI Removed() override { removed = true; }

    Microsoft::WRL::ComPtr<IAIMPPlaylist> playlist;
    LONG refs = 1;
    bool baseline;
    std::atomic_bool dirty{true};
    std::atomic_bool removed{false};
    std::set<std::wstring> known;
};

SongBundleSync::SongBundleSync(AimpLyricPlugin& plugin) : m_plugin(plugin) {}

SongBundleSync::~SongBundleSync() {
    if (m_host) {
        KillTimer(m_host, kSongBundleTimer);
        RemoveWindowSubclass(m_host, WindowProc, kSongBundleTimer);
    }
    for (const auto& watch : m_playlists)
        if (!watch->removed) watch->playlist->ListenerRemove(watch.Get());
    if (m_write) m_plugin.RestoreSongAfterTagSave(m_write->playback, false);
}

void SongBundleSync::Start() {
    if (!m_plugin.m_window) return;
    m_host = m_plugin.m_window->Hwnd();
    if (!m_host || !SetWindowSubclass(m_host, WindowProc, kSongBundleTimer,
            reinterpret_cast<DWORD_PTR>(this))) {
        m_host = nullptr;
        return;
    }
    m_owner_thread = GetCurrentThreadId();
    if (!SetTimer(m_host, kSongBundleTimer, 150, nullptr)) {
        RemoveWindowSubclass(m_host, WindowProc, kSongBundleTimer);
        m_host = nullptr;
        return;
    }
    Microsoft::WRL::ComPtr<IAIMPServicePlaylistManager> manager;
    m_plugin.m_core->QueryInterface(IID_IAIMPServicePlaylistManager,
        reinterpret_cast<void**>(manager.GetAddressOf()));
    if (!manager) return;
    for (int i = 0; i < manager->GetLoadedPlaylistCount(); ++i) {
        Microsoft::WRL::ComPtr<IAIMPPlaylist> playlist;
        if (SUCCEEDED(manager->GetLoadedPlaylist(i, playlist.GetAddressOf())) && playlist)
            Watch(playlist.Get(), true);
    }
}

void SongBundleSync::LoadBindings(const std::wstring& text) {
    std::wistringstream in(text);
    for (std::wstring id, name; in >> std::quoted(id) >> std::quoted(name);)
        m_bindings.insert_or_assign(id, name);
}

void SongBundleSync::Watch(IAIMPPlaylist* playlist, bool baseline) {
    if (!playlist || std::any_of(m_playlists.begin(), m_playlists.end(),
        [playlist](const auto& watch) { return watch->playlist.Get() == playlist; })) return;
    Microsoft::WRL::ComPtr<PlaylistWatch> watch;
    watch.Attach(new PlaylistWatch(playlist, baseline));
    if (SUCCEEDED(playlist->ListenerAdd(watch.Get()))) {
        // Snapshot existing items before later content notifications arrive.
        if (baseline) {
            watch->dirty = false;
            ScanPlaylist(*watch.Get());
        }
        m_playlists.push_back(std::move(watch));
    }
}

void SongBundleSync::Unwatch(IAIMPPlaylist* playlist) {
    const auto found = std::find_if(m_playlists.begin(), m_playlists.end(),
        [playlist](const auto& watch) { return watch->playlist.Get() == playlist; });
    if (found == m_playlists.end()) return;
    if (!(*found)->removed) playlist->ListenerRemove(found->Get());
    m_playlists.erase(found);
}

void SongBundleSync::ScanPlaylist(PlaylistWatch& watch) {
    std::set<std::wstring> current;
    for (int i = 0, count = watch.playlist->GetItemCount(); i < count; ++i) {
        auto song = PlaylistSong(watch.playlist.Get(), i);
        if (song.empty()) continue;
        if (!watch.baseline && !watch.known.count(song) && m_queued_tags.insert(song).second)
            m_tag_queue.push_back(song);
        current.insert(std::move(song));
    }
    watch.known = std::move(current);
    watch.baseline = false;
}

std::wstring SongBundleSync::StyleForId(const std::wstring& id) const {
    if (id.empty()) return {};
    const auto& themes = m_plugin.m_song_styles.themes;
    const auto saved = m_bindings.find(id);
    if (saved != m_bindings.end() && themes.count(saved->second)) return saved->second;
    const auto& embedded = bundle_online::EmbeddedCatalog();
    const auto match = std::find_if(embedded.begin(), embedded.end(),
        [&](const auto& entry) { return entry.id == id && themes.count(entry.name); });
    return match == embedded.end() ? std::wstring{} : match->name;
}

std::wstring SongBundleSync::IdForStyle(const std::wstring& style) const {
    if (style.empty()) return {};
    for (const auto& [id, name] : m_bindings)
        if (name == style) return id;
    for (const auto& entry : bundle_online::EmbeddedCatalog())
        if (entry.name == style) return entry.id;
    for (const auto& entry : m_catalog)
        if (entry.name == style) return entry.id;
    return {};
}

std::wstring SongBundleSync::TaggedStyle(const std::wstring& song) const {
    const auto tag = m_tags.find(song);
    return tag == m_tags.end() ? std::wstring{} : StyleForId(tag->second);
}

void SongBundleSync::InspectSong(const std::wstring& song) {
    if (!song.empty() && !m_tags.count(song) && m_queued_tags.insert(song).second)
        m_tag_queue.push_back(song);
}

bool SongBundleSync::RememberInstalled(const bundle_online::Entry& entry) {
    if (!m_plugin.m_song_styles.themes.count(entry.name)) return false;
    auto bindings = m_bindings;
    bindings[entry.id] = entry.name;
    std::wostringstream encoded;
    for (const auto& [id, name] : bindings) encoded << std::quoted(id) << L' ' << std::quoted(name) << L' ';
    if (!m_plugin.SaveProfileValues({{L"Bundles\\SongBindings", encoded.str()}})) return false;
    m_plugin.m_song_bundle_bindings = encoded.str();
    m_bindings = std::move(bindings);
    return true;
}

bool SongBundleSync::PostRefreshIfOffThread(bool force) const {
    return m_host && m_owner_thread != GetCurrentThreadId() &&
        PostMessageW(m_host, kRefreshSongStyle, force, 0);
}

void SongBundleSync::CheckSong(const std::wstring& song, bool reread) {
    if (song.empty()) return;
    if (reread || !m_tags.count(song)) {
        if (m_queued_tags.insert(song).second) m_tag_queue.push_front(song);
    } else {
        QueueDownload(song);
    }
}

void SongBundleSync::TagChanged(const std::wstring& song, const std::wstring& id) {
    if (m_queued_tags.count(song)) m_tag_writes.insert(song);
    m_tags.insert_or_assign(song, id);
    m_write_status.erase(song);
    QueueDownload(song);
}

void SongBundleSync::SourceChanged() {
    m_discard_download = m_download.valid();
    m_download_queue.clear();
    m_catalog.clear();
    m_catalog_expires = 0;
    m_source_retry_after = 0;
    m_failures.clear();
    m_automatic_retries.clear();
    QueueDownload(m_plugin.m_active_song);
    for (const auto& [song, id] : m_tags)
        if (!id.empty()) QueueDownload(song);
}

void SongBundleSync::Retry(const std::wstring& song) {
    m_catalog.clear();
    m_catalog_expires = 0;
    m_source_retry_after = 0;
    m_tags.erase(song);
    const auto id = ReadSongBundleTag(song);
    m_failures.erase(id);
    m_automatic_retries.erase(id);
    TagChanged(song, id);
}

void SongBundleSync::QueueDownload(const std::wstring& song) {
    if (!m_plugin.AutoSongBundles()) return;
    const auto tag = m_tags.find(song);
    if (tag == m_tags.end() || tag->second.empty() || !StyleForId(tag->second).empty()) return;
    const auto local = m_plugin.m_song_styles.assignments.find(song);
    if (local != m_plugin.m_song_styles.assignments.end() &&
        m_plugin.m_song_styles.themes.count(local->second)) return;
    const auto& id = tag->second;
    const auto failure = m_failures.find(id);
    if (failure != m_failures.end() && GetTickCount64() < failure->second.retry_after) return;
    if ((!m_discard_download && m_downloading == id) ||
        std::find(m_download_queue.begin(), m_download_queue.end(), id) != m_download_queue.end()) return;
    if (song == m_plugin.m_active_song) m_download_queue.push_front(id);
    else m_download_queue.push_back(id);
}

void SongBundleSync::StartDownload() {
    if (GetTickCount64() < m_source_retry_after) return;
    while (!m_download_queue.empty() && !m_download.valid() && m_plugin.AutoSongBundles()) {
        auto id = std::move(m_download_queue.front());
        m_download_queue.pop_front();
        if (!StyleForId(id).empty()) continue;
        m_downloading = id;
        m_discard_download = false;
        m_request_source = m_plugin.GetBundleCatalogUrl();
        auto catalog = GetTickCount64() < m_catalog_expires ? m_catalog : std::vector<bundle_online::Entry>{};
        m_download = std::async(std::launch::async, [id = std::move(id), source = m_request_source,
                                                     catalog = std::move(catalog)]() mutable {
            Download result;
            result.id = std::move(id);
            if (catalog.empty()) {
                result.catalog = bundle_online::LoadCatalog(source);
                catalog = result.catalog;
            }
            if (catalog.empty()) {
                result.result = Download::Result::CatalogUnavailable;
                return result;
            }
            const auto entry = std::find_if(catalog.begin(), catalog.end(),
                [&](const auto& item) { return item.id == result.id; });
            if (entry == catalog.end()) {
                result.result = Download::Result::NotListed;
                return result;
            }
            const auto bytes = bundle_online::DownloadBundle(*entry);
            if (!bytes.empty() && DecodeSongStyleBundle(bundle_online::DecodeBundleText(bytes),
                    result.name, result.theme, result.effects) && result.name == entry->name)
                result.result = Download::Result::Ready;
            return result;
        });
        UpdateSettings();
    }
}

bool SongBundleSync::Install(const Download& download) {
    if (!StyleForId(download.id).empty()) return true;
    auto styles = m_plugin.m_song_styles;
    if (styles.themes.count(download.name)) return false;
    auto effects = m_plugin.m_window->GetEffects();
    if (!effects.Add(download.effects) || !MissingStyleEffects(download.theme, effects).empty()) return false;
    Microsoft::WRL::ComPtr<IDWriteFactory> factory;
    Microsoft::WRL::ComPtr<IDWriteFontCollection> fonts;
    if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(factory.GetAddressOf()))) &&
        SUCCEEDED(factory->GetSystemFontCollection(fonts.GetAddressOf(), TRUE))) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(fonts->FindFamilyName(download.theme.font_name.c_str(), &index, &exists)) && !exists) {
            m_write_status[download.id] = m_plugin.Tr(L"SongBundleMissingFont",
                L"Bundle installed. Required font: ") + download.theme.font_name;
        }
    }
    // Profile and installed-style data are committed together.
    styles.themes.emplace(download.name, download.theme);
    auto bindings = m_bindings;
    bindings[download.id] = download.name;
    std::wostringstream encoded;
    for (const auto& [id, name] : bindings) encoded << std::quoted(id) << L' ' << std::quoted(name) << L' ';
    if (!m_plugin.StoreInstalledSongBundle(styles, effects, encoded.str())) return false;
    m_bindings = std::move(bindings);
    m_plugin.m_song_styles = std::move(styles);
    m_plugin.m_window->SetEffects(std::move(effects));
    return true;
}

void SongBundleSync::FinishDownload(Download result) {
    if (m_discard_download || !m_plugin.AutoSongBundles() ||
        m_request_source != m_plugin.GetBundleCatalogUrl()) return;
    const auto now = GetTickCount64();
    if (!result.catalog.empty()) {
        m_catalog = std::move(result.catalog);
        m_catalog_expires = now + 5 * 60 * 1000;
    }
    const auto song = m_plugin.m_active_song;
    const auto before = m_plugin.ResolveSongStyleName(song);
    if (result.result == Download::Result::Ready && !Install(result))
        result.result = Download::Result::Failed;
    if (result.result != Download::Result::Ready) {
        if (result.result == Download::Result::CatalogUnavailable)
            m_source_retry_after = now + 60000;
        const auto retry = result.result == Download::Result::NotListed
            ? std::max(m_catalog_expires, now + 60000) : now + 60000;
        m_failures[result.id] = {result.result, retry};
    } else {
        m_failures.erase(result.id);
        m_automatic_retries.erase(result.id);
        if (before != m_plugin.ResolveSongStyleName(song)) {
            m_deferred_song = song;
            m_deferred_cue = m_plugin.CurrentSectionCue(song, nullptr);
            ApplyDeferred();
        }
    }
    UpdateSettings();
}

void SongBundleSync::ApplyDeferred() {
    if (m_deferred_song.empty()) return;
    if (m_deferred_song != m_plugin.m_active_song) {
        m_deferred_song.clear();
        return;
    }
    const int cue = m_plugin.CurrentSectionCue(m_deferred_song, nullptr);
    if (m_deferred_cue >= 0 && cue == m_deferred_cue && m_plugin.m_window->IsVisible() &&
        m_plugin.m_player && m_plugin.m_player->GetState() == AIMP_PLAYER_STATE_PLAYING) return;
    const auto song = std::move(m_deferred_song);
    m_deferred_song.clear();
    const auto theme = m_plugin.m_song_styles.themes.find(m_plugin.ResolveSongStyleName(song));
    m_plugin.m_window->SetTheme(theme == m_plugin.m_song_styles.themes.end()
        ? m_plugin.m_base_theme : theme->second);
}

bool SongBundleSync::WriteWhenReleased(const std::wstring& song, const std::wstring& id) {
    if (m_write || !m_host) return false;
    auto playback = m_plugin.StopSongForTagSave(song);
    if (!playback) return false;
    m_write = Write{std::move(*playback), id};
    return true;
}

void SongBundleSync::RetryWrite() {
    if (!m_write) return;
    const auto& song = m_write->playback.song;
    const auto result = m_plugin.SaveSongBundle(song, m_write->id);
    if (result == SongSectionWriteResult::Busy && --m_write->attempts > 0) return;
    const bool restored = m_plugin.RestoreSongAfterTagSave(m_write->playback, false);
    m_write_status[song] = result != SongSectionWriteResult::Saved
        ? m_plugin.Tr(L"SongBundleWriteFailed", L"Could not write the bundle ID to the song.")
        : !restored ? m_plugin.Tr(L"SectionTagResumeFailed", L"Could not restore playback.") : std::wstring{};
    m_write.reset();
    UpdateSettings();
}

bool SongBundleSync::HasFailedBundle(const std::wstring& song) const {
    const auto tag = m_tags.find(song);
    if (tag == m_tags.end() || tag->second.empty()) return false;
    const auto& id = tag->second;
    return id != m_downloading && m_failures.count(id) && StyleForId(id).empty();
}

std::wstring SongBundleSync::Status(const std::wstring& song) const {
    if (m_write && m_write->playback.song == song)
        return m_plugin.Tr(L"SongBundleWriting", L"Writing to song...");
    const auto write = m_write_status.find(song);
    if (write != m_write_status.end() && !write->second.empty()) return write->second;
    const auto tag = m_tags.find(song);
    if (tag == m_tags.end() || tag->second.empty()) return {};
    const auto& id = tag->second;
    const auto note = m_write_status.find(id);
    const auto manual = m_plugin.m_song_styles.assignments.find(song);
    if (manual != m_plugin.m_song_styles.assignments.end() &&
        m_plugin.m_song_styles.themes.count(manual->second) && manual->second != StyleForId(id))
        return m_plugin.Tr(L"SongBundleOverride", L"Using the style assigned on this device.");
    const auto style = StyleForId(id);
    if (!style.empty())
        return note == m_write_status.end() ?
            m_plugin.Tr(L"SongBundleTagged", L"Song bundle: ") + style : note->second;
    if (m_downloading == id)
        return m_plugin.Tr(L"SongBundleDownloading", L"Downloading the song's bundle...");
    const auto failure = m_failures.find(id);
    if (failure != m_failures.end()) {
        if (failure->second.result == Download::Result::NotListed)
            return m_plugin.Tr(L"SongBundleNotListed", L"Bundle not found in the catalog. Using the default style.");
        if (failure->second.result == Download::Result::CatalogUnavailable)
            return m_plugin.Tr(L"SongBundleSourceUnavailable", L"Could not access the online catalog. Using the default style.");
        return m_plugin.Tr(L"SongBundleDownloadFailed", L"Bundle download or installation failed. Using the default style.");
    }
    return m_plugin.Tr(L"SongBundleUsingDefault", L"Song bundle unavailable. Using the default style.");
}

void SongBundleSync::UpdateSettings() {
    if (m_plugin.m_options_frame) m_plugin.m_options_frame->RefreshSongBundleControls();
}

void SongBundleSync::Poll() {
    RetryWrite();
    ApplyDeferred();
    for (auto& playlist : m_playlists)
        if (!playlist->removed && playlist->dirty.exchange(false)) ScanPlaylist(*playlist.Get());
    if (m_tag_task.valid() && m_tag_task.wait_for(0ms) == std::future_status::ready) {
        const auto current = m_plugin.m_active_song;
        const auto before = m_plugin.ResolveSongStyleName(current);
        for (auto& [song, id] : m_tag_task.get()) {
            m_queued_tags.erase(song);
            if (!m_tag_writes.erase(song)) TagChanged(song, id);
        }
        if (before != m_plugin.ResolveSongStyleName(current))
            m_plugin.ApplySongStyle(current, true);
        UpdateSettings();
    }
    if (!m_tag_task.valid() && !m_tag_queue.empty()) {
        std::vector<std::wstring> batch;
        while (!m_tag_queue.empty() && batch.size() < 32) {
            batch.push_back(std::move(m_tag_queue.front()));
            m_tag_queue.pop_front();
        }
        m_tag_task = std::async(std::launch::async, [batch = std::move(batch)] {
            Tags tags;
            for (const auto& song : batch) tags.emplace_back(song, ReadSongBundleTag(song));
            return tags;
        });
    }
    if (m_download.valid() && m_download.wait_for(0ms) == std::future_status::ready) {
        m_downloading.clear();
        FinishDownload(m_download.get());
    }
    if (!m_download.valid()) {
        const auto tag = m_tags.find(m_plugin.m_active_song);
        if (m_plugin.AutoSongBundles() && tag != m_tags.end()) {
            const auto failure = m_failures.find(tag->second);
            if (failure != m_failures.end() && failure->second.result != Download::Result::NotListed &&
                GetTickCount64() >= failure->second.retry_after &&
                m_automatic_retries.insert(tag->second).second)
                QueueDownload(tag->first);
        }
        StartDownload();
    }
}

LRESULT CALLBACK SongBundleSync::WindowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                             UINT_PTR id, DWORD_PTR data) {
    auto& self = *reinterpret_cast<SongBundleSync*>(data);
    if (msg == kRefreshSongStyle) {
        self.m_plugin.ApplySongStyle(self.m_plugin.PlayingSong().id, wp != 0);
        return 0;
    }
    if (msg == WM_TIMER && wp == kSongBundleTimer) {
        self.Poll();
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        self.m_host = nullptr;
        RemoveWindowSubclass(hwnd, WindowProc, id);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}
