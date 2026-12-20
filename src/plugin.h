#pragma once

#define NOMINMAX
#include <windows.h>
#include <unknwn.h>
#include <wrl/client.h>

#include "apiActions.h"
#include "apiCore.h"
#include "apiFileManager.h"
#include "apiGUI.h"
#include "apiLyrics.h"
#include "apiMenu.h"
#include "apiMessages.h"
#include "apiMUI.h"
#include "apiOptions.h"
#include "apiPlayer.h"
#include "apiPlugin.h"
#include "apiThreading.h"

#include "song_section_tag.h"
#include "apiPlaylists.h"
#include <memory>

class OptionsFrame;
class SongBundleSync;
namespace bundle_online { struct Entry; struct Credentials; struct MirrorProfile; }

struct SectionSavePlayback {
    std::wstring song;
    Microsoft::WRL::ComPtr<IAIMPPlaylistItem> item;
    double position = 0;
    bool paused = false;
};

class AimpLyricPlugin : public IAIMPPlugin,
                        public IAIMPExternalSettingsDialog,
                        public IAIMPMessageHook,
                        public IAIMPActionEvent,
                        public IAIMPExtensionPlaylistManagerListener {
public:
    // IUnknown
    HRESULT WINAPI QueryInterface(REFIID riid, void** ppv) override;
    ULONG   WINAPI AddRef() override;
    ULONG   WINAPI Release() override;

    // IAIMPPlugin
    TChar*   WINAPI InfoGet(int Index) override;
    LongWord WINAPI InfoGetCategories() override;
    HRESULT  WINAPI Initialize(IAIMPCore* Core) override;
    HRESULT  WINAPI Finalize() override;
    void     WINAPI SystemNotification(int NotifyID, IUnknown* Data) override;

    // IAIMPExternalSettingsDialog
    void WINAPI Show(HWND ParentWindow) override;

    // IAIMPMessageHook
    void WINAPI CoreMessage(LongWord AMessage, int AParam1, void* AParam2, HRESULT* AResult) override;

    // IAIMPActionEvent
    void WINAPI OnExecute(IUnknown* Data) override;

    // Re-reads all settings from the AIMP config into the lyrics window.
    // Public so the options frame can refresh itself when opened.
    void LoadAimpConfig(bool restore_position = false);

    const SongStyles& GetSongStyles() const { return m_song_styles; }
    const std::wstring& GetBundleCatalogUrl() const { return m_bundle_catalog_url; }
    const std::wstring& GetBundleCatalogMirrors() const { return m_bundle_catalog_mirrors; }
    bool SetBundleCatalogUrl(std::wstring url);
    const std::wstring& GetBundleCatalogProfiles() const { return m_bundle_catalog_profiles; }
    bool SaveBundleCatalogMirror(const std::wstring& previous_url, const std::wstring& url,
                                 const bundle_online::MirrorProfile& profile,
                                 const bundle_online::Credentials& credentials);
    bool RemoveBundleCatalogMirror(const std::wstring& url);
    std::wstring SongBundleIdForStyle(const std::wstring& name) const;
    SongSectionWriteResult SaveSongBundle(const std::wstring& song, const std::wstring& id);
    std::wstring AutomaticSongStyleName(const std::wstring& song) const;
    bool HasFailedSongBundle(const std::wstring& song) const;
    std::wstring SongBundleStatus(const std::wstring& song);
    void InspectSongBundle(const std::wstring& song);
    void RememberInstalledSongBundle(const bundle_online::Entry& entry);
    void RetrySongBundle(const std::wstring& song);
    bool WriteSongBundleWhenReleased(const std::wstring& song, const std::wstring& id);
    bool AutoSongBundles() const { return m_auto_song_bundles; }
    bool SetAutoSongBundles(bool enabled);
    void WINAPI PlaylistActivated(IAIMPPlaylist*) override {}
    void WINAPI PlaylistAdded(IAIMPPlaylist* playlist) override;
    void WINAPI PlaylistRemoved(IAIMPPlaylist* playlist) override;
    const LyricTheme& GetBaseTheme() const { return m_base_theme; }
    std::wstring ActiveStyleName() const;
    void SetBaseTheme(const LyricTheme& theme);
    bool AssignSongStyle(const std::wstring& song, const std::wstring& name);
    bool ReplaceSongStyles(SongStyles styles, const EffectRegistry* effects = nullptr);
    std::vector<SongEntry> ListSongs(bool qualify_duplicate_labels = true) const;
    LyricData LoadSectionLyrics(const std::wstring& song);
    LyricSections LoadSongSectionsForEdit(const std::wstring& song) const;
    SongSectionWriteResult SaveSongSections(const std::wstring& song, const LyricSections& sections);
    bool IsSongInUse(const std::wstring& song) const;
    std::optional<SectionSavePlayback> StopSongForTagSave(const std::wstring& song);
    bool RestoreSongAfterTagSave(const SectionSavePlayback& playback, bool pause_after_save);
    int CurrentSectionCue(const std::wstring& song, std::wstring* lyric);
    bool PreviewSection(const std::wstring& song, int lyric_ms, const LyricSections& draft);
    void RestoreSectionPreview(const std::wstring& song);
    bool ReplaceEffects(EffectRegistry effects);
    bool ImportEffects(const wchar_t* path, std::optional<EffectKind> kind, std::wstring& error);

private:
    ~AimpLyricPlugin();

    friend class SongBundleSync;
    bool StoreInstalledSongBundle(const SongStyles& styles, const EffectRegistry& effects,
                                  const std::wstring& bindings);
    std::wstring TaggedStyleName(const std::wstring& song) const;
    std::wstring ResolveSongStyleName(const std::wstring& song) const;
    SongEntry PlayingSong(IAIMPFileInfo* info = nullptr) const;
    void ApplySongStyle(const std::wstring& song, bool force = false);

    void EnsureWindow();
    void FetchLyrics();
    void SyncLyricsPosition();
    // Local .lrc retry: an external plugin may drop a same-named file within
    // a few seconds of playback start, so re-check it at growing intervals.
    bool TryLoadLocalLrc(IAIMPFileInfo* fi);
    void ScheduleLrcReload();
    void CancelLrcReload();
    void CheckLrcReload();
    void SaveAimpConfig();
    bool SaveProfileValues(const std::vector<std::pair<const wchar_t*, std::wstring>>& values);
    void MaybeShowWin7PlatformUpdatePrompt();
    // Reads a translated string from the merged localization.
    std::wstring Tr(const wchar_t* key, const wchar_t* fallback);
    void UpdateMenuCaption();
    void UpdateMenuChecked();
    static void CALLBACK OnLyricsReceived(IAIMPLyrics* Lyrics, void* UserData);

    LONG       m_ref = 1;
    IAIMPCore* m_core = nullptr;

    // AIMP services
    IAIMPServicePlayer*            m_player  = nullptr;
    IAIMPServiceLyrics*            m_lyrics_svc = nullptr;
    IAIMPServiceMessageDispatcher* m_dispatcher = nullptr;
    IAIMPServiceThreads*           m_threads = nullptr;
    std::wstring m_bundle_catalog_url;
    std::wstring m_bundle_catalog_mirrors;
    std::wstring m_bundle_catalog_profiles;
    IAIMPServiceConfig*            m_config  = nullptr;
    IAIMPServiceMUI*               m_mui     = nullptr;
    IAIMPServiceActionManager*     m_action_mgr = nullptr;
    IAIMPServiceOptionsDialog*     m_opt_svc  = nullptr;
    IAIMPAction*                   m_action   = nullptr;
    IAIMPMenuItem*                 m_menu_item = nullptr;
    OptionsFrame*                  m_options_frame = nullptr;

    std::unique_ptr<SongBundleSync> m_song_bundles;
    bool m_auto_song_bundles = true;
    bool m_playlist_extension_registered = false;
    std::wstring m_song_bundle_bindings;
    SongStyles m_song_styles;
    LyricTheme m_base_theme;
    std::wstring m_active_song;
    LyricsWindow* m_window = nullptr;
    bool          m_window_created = false;
    bool          m_hooked = false;
    bool          m_menu_checked = false;
    bool          m_suppress_win7_platform_update_prompt = false;
    bool          m_win7_platform_update_prompt_shown = false;
    // Late .lrc retry state (driven from CoreMessage position updates).
    bool       m_lrc_reload_pending = false;
    int        m_lrc_reload_step    = 0;
    ULONGLONG  m_lrc_reload_start_tick = 0;
};
