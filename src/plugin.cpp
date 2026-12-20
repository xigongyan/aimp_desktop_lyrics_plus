#include <algorithm>
#include <climits>
#include <sstream>
#include <cmath>
#include <wrl/client.h>
#include "apiMusicLibrary.h"
#include "apiPlaylists.h"
#include "plugin.h"
#include "options_frame.h"
#include "song_bundle_sync.h"

#include "apiMenu.h"
#include "lyrics_provider.h"

#include <commctrl.h>
#include <shellapi.h>

// ---------------------------------------------------------------------------
// IUnknown
// ---------------------------------------------------------------------------

HRESULT WINAPI AimpLyricPlugin::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown) {
        *ppv = static_cast<IAIMPPlugin*>(this);
    } else if (riid == IID_IAIMPExternalSettingsDialog) {
        *ppv = static_cast<IAIMPExternalSettingsDialog*>(this);
    } else if (riid == IID_IAIMPMessageHook) {
        *ppv = static_cast<IAIMPMessageHook*>(this);
    } else if (riid == IID_IAIMPExtensionPlaylistManagerListener) {
        *ppv = static_cast<IAIMPExtensionPlaylistManagerListener*>(this);
    } else if (riid == IID_IAIMPActionEvent) {
        *ppv = static_cast<IAIMPActionEvent*>(this);
    } else {
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

ULONG WINAPI AimpLyricPlugin::AddRef() {
    return (ULONG)InterlockedIncrement(&m_ref);
}

ULONG WINAPI AimpLyricPlugin::Release() {
    LONG r = InterlockedDecrement(&m_ref);
    if (r == 0) delete this;
    return (ULONG)r;
}

// ---------------------------------------------------------------------------
// IAIMPPlugin
// ---------------------------------------------------------------------------

TChar* WINAPI AimpLyricPlugin::InfoGet(int Index) {
    switch (Index) {
    case AIMP_PLUGIN_INFO_NAME:
        return (TChar*)L"AIMP Desktop Lyrics Plus";
    case AIMP_PLUGIN_INFO_AUTHOR:
        return (TChar*)L"xigongyan (original author: 0x114514BB)";
    case AIMP_PLUGIN_INFO_SHORT_DESCRIPTION:
        return (TChar*)L"[v2.1.2] Desktop lyrics overlay.";
    default:
        return nullptr;
    }
}

LongWord WINAPI AimpLyricPlugin::InfoGetCategories() {
    return AIMP_PLUGIN_CATEGORY_ADDONS;
}

// Forward declare make_str (defined in config section below)
static IAIMPString* make_str(IAIMPCore*, const wchar_t*);

HRESULT WINAPI AimpLyricPlugin::Initialize(IAIMPCore* Core) {
    if (!Core) return E_POINTER;

    Microsoft::WRL::ComPtr<IAIMPServicePlayer> player;
    if (FAILED(Core->QueryInterface(IID_IAIMPServicePlayer,
            reinterpret_cast<void**>(player.GetAddressOf()))) || !player)
        return E_NOINTERFACE;

    m_core = Core;
    m_core->AddRef();
    m_player = player.Detach();

    // Query services
    m_core->QueryInterface(IID_IAIMPServiceLyrics, (void**)&m_lyrics_svc);
    m_core->QueryInterface(IID_IAIMPServiceMessageDispatcher, (void**)&m_dispatcher);
    m_core->QueryInterface(IID_IAIMPServiceThreads, (void**)&m_threads);
    m_core->QueryInterface(IID_IAIMPServiceConfig, (void**)&m_config);
    m_core->QueryInterface(IID_IAIMPServiceMUI, (void**)&m_mui);
    m_core->QueryInterface(IID_IAIMPServiceActionManager, (void**)&m_action_mgr);
    m_core->QueryInterface(IID_IAIMPServiceOptionsDialog, (void**)&m_opt_svc);

    // Register message hook
    if (m_dispatcher) {
        m_dispatcher->Hook(this);
        m_hooked = true;
    }

    // Create lyrics window eagerly
    EnsureWindow();
    m_song_bundles = std::make_unique<SongBundleSync>(*this);
    m_song_bundles->LoadBindings(m_song_bundle_bindings);
    m_song_bundles->Start();
    m_playlist_extension_registered = SUCCEEDED(m_core->RegisterExtension(IID_IAIMPServicePlaylistManager,
        static_cast<IAIMPExtensionPlaylistManagerListener*>(this)));
    ApplySongStyle(PlayingSong().id, true);
    MaybeShowWin7PlatformUpdatePrompt();

    // Register options frame (appears inside AIMP Preferences). We keep a
    // pointer so the wrench icon can jump straight to this page.
    m_options_frame = new OptionsFrame(m_core, this, m_window);
    m_core->RegisterExtension(IID_IAIMPServiceOptionsDialog, m_options_frame);

    // Register an action with a default local hotkey (Ctrl+D) to toggle lyrics.
    if (m_action_mgr) {
        m_core->CreateObject(IID_IAIMPAction, (void**)&m_action);
        if (m_action) {
            std::wstring caption = Tr(L"MenuToggle", L"Desktop Lyrics");
            m_action->SetValueAsObject(AIMP_ACTION_PROPID_ID,
                make_str(m_core, L"aimp.desktop_lyric.toggle"));
            m_action->SetValueAsObject(AIMP_ACTION_PROPID_NAME,
                make_str(m_core, caption.c_str()));
            m_action->SetValueAsObject(AIMP_ACTION_PROPID_GROUPNAME,
                make_str(m_core, L"AIMP Desktop Lyrics Plus"));
            int hotkey = m_action_mgr->MakeHotkey(AIMP_ACTION_HOTKEY_MODIFIER_CTRL, L'D');
            m_action->SetValueAsInt32(AIMP_ACTION_PROPID_DEFAULTLOCALHOTKEY, hotkey);
            m_action->SetValueAsObject(AIMP_ACTION_PROPID_EVENT,
                static_cast<IAIMPActionEvent*>(this));
            m_core->RegisterExtension(IID_IAIMPServiceActionManager, m_action);
        }
    }

    // Register a checkable "Desktop Lyrics" item in the main player menu.
    IAIMPServiceMenuManager* menu_mgr = nullptr;
    if (SUCCEEDED(m_core->QueryInterface(IID_IAIMPServiceMenuManager, (void**)&menu_mgr))) {
        IAIMPMenuItem* parent = nullptr;
        if (SUCCEEDED(menu_mgr->GetBuiltIn(AIMP_MENUID_PLAYER_MAIN_FUNCTIONS, &parent))) {
            m_core->CreateObject(IID_IAIMPMenuItem, (void**)&m_menu_item);
            if (m_menu_item) {
                m_menu_item->SetValueAsObject(AIMP_MENUITEM_PROPID_ID,
                    make_str(m_core, L"aimp.desktop_lyric.toggle.menu"));
                UpdateMenuCaption();
                m_menu_item->SetValueAsInt32(AIMP_MENUITEM_PROPID_STYLE,
                    AIMP_MENUITEM_STYLE_CHECKBOX);
                m_menu_item->SetValueAsInt32(AIMP_MENUITEM_PROPID_CHECKED,
                    m_window && m_window->IsVisible() ? 1 : 0);
                m_menu_item->SetValueAsObject(AIMP_MENUITEM_PROPID_SHORTCUT,
                    make_str(m_core, L"Ctrl+D"));
                if (m_action)
                    m_menu_item->SetValueAsObject(AIMP_MENUITEM_PROPID_ACTION, m_action);
                else
                    m_menu_item->SetValueAsObject(AIMP_MENUITEM_PROPID_EVENT,
                        static_cast<IAIMPActionEvent*>(this));
                m_menu_item->SetValueAsObject(AIMP_MENUITEM_PROPID_PARENT, parent);
                m_core->RegisterExtension(IID_IAIMPServiceMenuManager, m_menu_item);
            }
            parent->Release();
        }
        menu_mgr->Release();
    }

    return S_OK;
}

HRESULT WINAPI AimpLyricPlugin::Finalize() {
    if (m_core && m_playlist_extension_registered) {
        m_core->UnregisterExtension(static_cast<IAIMPExtensionPlaylistManagerListener*>(this));
        m_playlist_extension_registered = false;
    }
    if (auto sync = std::move(m_song_bundles)) sync.reset();
    CancelLrcReload();
    if (m_hooked && m_dispatcher) {
        m_dispatcher->Unhook(this);
        m_hooked = false;
    }
    if (m_window) {
        m_window->Close();
        delete m_window;
        m_window = nullptr;
        m_window_created = false;
    }
    if (m_menu_item) { m_menu_item->Release(); m_menu_item = nullptr; }
    if (m_action)    { m_action->Release();    m_action    = nullptr; }
    if (m_action_mgr){ m_action_mgr->Release(); m_action_mgr = nullptr; }
    if (m_opt_svc)   { m_opt_svc->Release();   m_opt_svc   = nullptr; }
    if (m_mui)       { m_mui->Release();       m_mui       = nullptr; }
    if (m_threads)     { m_threads->Release();     m_threads     = nullptr; }
    if (m_config)      { m_config->Release();      m_config      = nullptr; }
    if (m_dispatcher)  { m_dispatcher->Release();  m_dispatcher  = nullptr; }
    if (m_lyrics_svc)  { m_lyrics_svc->Release();  m_lyrics_svc  = nullptr; }
    if (m_player)      { m_player->Release();      m_player      = nullptr; }
    if (m_core)        { m_core->Release();        m_core        = nullptr; }
    return S_OK;
}

void WINAPI AimpLyricPlugin::SystemNotification(int NotifyID, IUnknown* /*Data*/) {
    switch (NotifyID) {
    case AIMP_MSG_EVENT_LANGUAGE:
        UpdateMenuCaption();
        break;
    }
}

// ---------------------------------------------------------------------------
// IAIMPExternalSettingsDialog
// ---------------------------------------------------------------------------

void WINAPI AimpLyricPlugin::Show(HWND /*ParentWindow*/) {
    // The wrench icon in the plugin list jumps straight to our settings page.
    if (m_opt_svc && m_options_frame)
        m_opt_svc->FrameShow(m_options_frame, TRUE);
}

// ---------------------------------------------------------------------------
// Window helper
// ---------------------------------------------------------------------------

void AimpLyricPlugin::EnsureWindow() {
    if (m_window_created) return;
    m_window = new LyricsWindow();
    HDC screen = GetDC(nullptr);
    float scale = (float)GetDeviceCaps(screen, LOGPIXELSX) / 96.0f;
    ReleaseDC(nullptr, screen);
    if (!m_window->Create((int)(1125 * scale), (int)(120 * scale))) {
        delete m_window;
        m_window = nullptr;
        return;
    }
    m_window->OnLocalize = [this](const wchar_t* key, const wchar_t* fb) {
        return Tr(key, fb);
    };
    m_window->OnDockHost = [this]() {
        HWND host = nullptr;
        if (m_dispatcher)
            m_dispatcher->Send(AIMP_MSG_PROPERTY_HWND, AIMP_MPH_MAINFORM, &host);
        return host;
    };
    LoadAimpConfig(true);
    if (m_player && m_window)
        m_window->SetPlaying(m_player->GetState() == AIMP_PLAYER_STATE_PLAYING);
    m_window->OnSettingsChanged = [this]() { SaveAimpConfig(); };
    m_window->OnSettingsRequested = [this]() {
        // Right-click menu "Settings..." opens the plugin page in AIMP's
        // options dialog (same as the wrench icon).
        if (m_opt_svc && m_options_frame)
            m_opt_svc->FrameShow(m_options_frame, TRUE);
    };
    m_window->OnPlayerCommand = [this](PlayerCommand cmd) {
        if (!m_dispatcher) return;
        switch (cmd) {
        case PlayerCommand::PlayPause:
            m_dispatcher->Send(AIMP_MSG_CMD_PLAYPAUSE, 0, nullptr);
            break;
        case PlayerCommand::Stop:
            m_dispatcher->Send(AIMP_MSG_CMD_STOP, 0, nullptr);
            break;
        case PlayerCommand::Prev:
            m_dispatcher->Send(AIMP_MSG_CMD_PREV, 0, nullptr);
            break;
        case PlayerCommand::Next:
            m_dispatcher->Send(AIMP_MSG_CMD_NEXT, 0, nullptr);
            break;
        case PlayerCommand::ShowMainWindow: {
            HWND hwnd = nullptr;
            m_dispatcher->Send(AIMP_MSG_PROPERTY_HWND, AIMP_MPH_MAINFORM, &hwnd);
            if (hwnd) {
                ShowWindow(hwnd, SW_RESTORE);
                SetForegroundWindow(hwnd);
            }
            break;
        }
        }
    };
    m_window->OnVisibilityChanged = [this]() {
        if (m_window->IsDocked()) FetchLyrics();
        UpdateMenuChecked();
        SaveAimpConfig();   // remember Ctrl+D / menu / close toggles
    };
    m_window_created = true;
    if (m_window->IsVisible()) FetchLyrics();
}

void AimpLyricPlugin::MaybeShowWin7PlatformUpdatePrompt() {
    if (!m_window || !m_window->NeedsWin7PlatformUpdate() ||
        m_suppress_win7_platform_update_prompt ||
        m_win7_platform_update_prompt_shown)
        return;
    m_win7_platform_update_prompt_shown = true;

    HWND owner = nullptr;
    if (m_dispatcher)
        m_dispatcher->Send(AIMP_MSG_PROPERTY_HWND, AIMP_MPH_MAINFORM, &owner);

    const std::wstring title = Tr(
        L"PlatformUpdateTitle", L"Windows 7 Platform Update");
    const std::wstring instruction = Tr(
        L"PlatformUpdateInstruction", L"Direct2D 1.1 is not available");
    const std::wstring content = Tr(
        L"PlatformUpdateContent",
        L"Desktop Lyrics has switched to the Direct2D 1.0 compatibility "
        L"renderer. Install the Platform Update for Windows 7 SP1 "
        L"(KB2670838) to enable the modern renderer and future soft-shadow "
        L"and glow effects.");
    const std::wstring open_button = Tr(
        L"PlatformUpdateOpen", L"Open Microsoft support page");
    const std::wstring later_button = Tr(
        L"PlatformUpdateLater", L"Not now");
    const std::wstring suppress_text = Tr(
        L"PlatformUpdateDontShow", L"Don't show this again");

    const TASKDIALOG_BUTTON buttons[] = {
        {1001, open_button.c_str()},
        {IDCANCEL, later_button.c_str()},
    };
    TASKDIALOGCONFIG config = {};
    config.cbSize = sizeof(config);
    config.hwndParent = owner;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION |
                     TDF_POSITION_RELATIVE_TO_WINDOW |
                     TDF_SIZE_TO_CONTENT;
    config.pszWindowTitle = title.c_str();
    config.pszMainIcon = TD_WARNING_ICON;
    config.pszMainInstruction = instruction.c_str();
    config.pszContent = content.c_str();
    config.cButtons = ARRAYSIZE(buttons);
    config.pButtons = buttons;
    config.nDefaultButton = IDCANCEL;
    config.pszVerificationText = suppress_text.c_str();

    int selected_button = IDCANCEL;
    BOOL suppress = FALSE;
    const HRESULT hr = TaskDialogIndirect(&config, &selected_button, nullptr,
                                          &suppress);
    if (SUCCEEDED(hr) && suppress) {
        m_suppress_win7_platform_update_prompt = true;
        SaveAimpConfig();
    }
    if (SUCCEEDED(hr) && selected_button == 1001) {
        ShellExecuteW(owner, L"open",
            L"https://support.microsoft.com/topic/platform-update-for-windows-7-sp1-and-windows-server-2008-r2-sp1-d97da9ca-c15c-b21f-ebb0-838f7be8d9f6",
            nullptr, nullptr, SW_SHOWNORMAL);
    }
}

// ---------------------------------------------------------------------------
// IAIMPMessageHook
// ---------------------------------------------------------------------------

void WINAPI AimpLyricPlugin::CoreMessage(LongWord AMessage, int AParam1,
                                          void* AParam2, HRESULT* /*AResult*/) {
    switch (AMessage) {
    case AIMP_MSG_EVENT_STREAM_START:
    case AIMP_MSG_EVENT_PLAYING_FILE_INFO:
        if (m_window && m_window->IsVisible())
            FetchLyrics();
        else if (m_song_bundles)
            ApplySongStyle(PlayingSong().id);
        break;

    case AIMP_MSG_EVENT_PLAYER_UPDATE_POSITION_HR:
        if (m_window && m_window->IsVisible() && m_player) {
            double pos = 0;
            if (SUCCEEDED(m_player->GetPosition(&pos)))
                m_window->SetPosition((int)(pos * 1000.0));
        }
        CheckLrcReload();
        break;

    case AIMP_MSG_EVENT_PLAYER_STATE:
        if (m_window)
            m_window->SetPlaying(AParam1 == AIMP_PLAYER_STATE_PLAYING);
        break;

    case AIMP_MSG_EVENT_PROPERTY_VALUE:
        // Fires when the user changes the track position (progress bar drag):
        // AParam2 points to the new position in seconds. Re-anchor the pan
        // clock immediately; the sanity check in SetPosition is the backup.
        if (AParam1 == AIMP_MSG_PROPERTY_PLAYER_POSITION && AParam2 &&
            m_window && m_window->IsVisible()) {
            const float sec = *static_cast<const float*>(AParam2);
            m_window->SetPosition((int)(sec * 1000.0f), true);
        }
        break;

    case AIMP_MSG_EVENT_PLAYER_UPDATE_POSITION:   // ~1 Hz fallback clock
        CheckLrcReload();
        break;
    }
}

// ---------------------------------------------------------------------------
// AIMP Config persistence
// ---------------------------------------------------------------------------

static IAIMPString* make_str(IAIMPCore* core, const wchar_t* s) {
    IAIMPString* str = nullptr;
    if (SUCCEEDED(core->CreateObject(IID_IAIMPString, (void**)&str)))
        str->SetData((TChar*)s, (int)wcslen(s));
    return str;
}

std::wstring AimpLyricPlugin::Tr(const wchar_t* key, const wchar_t* fallback) {
    if (!m_mui) return fallback;
    std::wstring path = L"aimp.desktop.lyric\\";
    path += key;
    IAIMPString* p = make_str(m_core, path.c_str());
    IAIMPString* v = nullptr;
    std::wstring out;
    if (p && SUCCEEDED(m_mui->GetValue(p, &v)) && v) {
        out.assign(v->GetData(), v->GetLength());
        v->Release();
    }
    if (p) p->Release();
    return out.empty() ? std::wstring(fallback) : out;
}

void AimpLyricPlugin::UpdateMenuCaption() {
    std::wstring caption = Tr(L"MenuToggle", L"Desktop Lyrics");
    if (m_menu_item)
        m_menu_item->SetValueAsObject(AIMP_MENUITEM_PROPID_CAPTION,
                                      make_str(m_core, caption.c_str()));
    if (m_action)
        m_action->SetValueAsObject(AIMP_ACTION_PROPID_NAME,
                                   make_str(m_core, caption.c_str()));
}

void AimpLyricPlugin::UpdateMenuChecked() {
    if (m_menu_item)
        m_menu_item->SetValueAsInt32(AIMP_MENUITEM_PROPID_CHECKED,
            m_window && m_window->IsVisible() ? 1 : 0);
}

static std::wstring EffectConfigText(const std::wstring& value, bool encode) {
    std::wstring result;
    result.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i) {
        const auto ch = value[i];
        if (encode && ch == L'\\') result += L"\\\\";
        else if (encode && ch == L'\n') result += L"\\n";
        else if (!encode && ch == L'\\' && i + 1 < value.size())
            result += value[++i] == L'n' ? L'\n' : value[i];
        else result += ch;
    }
    return result;
}

bool AimpLyricPlugin::SaveProfileValues(
    const std::vector<std::pair<const wchar_t*, std::wstring>>& values) {
    using Microsoft::WRL::ComPtr;
    if (!m_config) return false;
    struct Value {
        ComPtr<IAIMPString> key, next, previous;
    };
    std::vector<Value> pending;
    for (const auto& [path, text] : values) {
        auto& value = pending.emplace_back();
        value.key.Attach(make_str(m_core, path));
        value.next.Attach(make_str(m_core, text.c_str()));
        if (!value.key || !value.next) return false;
        m_config->GetValueAsString(value.key.Get(), value.previous.GetAddressOf());
    }

    size_t written = 0;
    for (const auto& value : pending) {
        if (FAILED(m_config->SetValueAsString(value.key.Get(), value.next.Get()))) break;
        ++written;
    }
    if (written == pending.size() && SUCCEEDED(m_config->FlushCache())) return true;

    while (written > 0) {
        const auto& value = pending[--written];
        if (value.previous) m_config->SetValueAsString(value.key.Get(), value.previous.Get());
        else m_config->Delete(value.key.Get());
    }
    m_config->FlushCache();
    return false;
}

bool AimpLyricPlugin::ImportEffects(const wchar_t* path, std::optional<EffectKind> kind,
                                  std::wstring& error) {
    if (!m_window) {
        error = L"AIMP configuration is unavailable.";
        return false;
    }
    EffectPack pack;
    if (!ReadEffectPackFile(path, pack, error)) return false;
    if (kind == EffectKind::Display) pack.reveals.clear();
    if (kind == EffectKind::Reveal) pack.displays.clear();
    if (pack.displays.empty() && pack.reveals.empty()) {
        error = L"This pack does not contain any effects for this import.";
        return false;
    }
    const auto& existing = m_window->GetEffects();
    auto registry = existing;
    if (!registry.Add(pack, &error)) return false;
    if (registry.Imported().displays.size() == existing.Imported().displays.size() &&
        registry.Imported().reveals.size() == existing.Imported().reveals.size())
        return true;
    if (ReplaceEffects(std::move(registry))) return true;
    error = L"AIMP could not save the imported effects.";
    return false;
}

bool AimpLyricPlugin::ReplaceEffects(EffectRegistry effects) {
    if (!m_window || !SaveProfileValues({
            {L"Effects\\Imported", EffectConfigText(effects.Imported().Encode(), true)}}))
        return false;
    m_window->SetEffects(std::move(effects));
    return true;
}

bool AimpLyricPlugin::SetBundleCatalogUrl(std::wstring url) {
    if (url == m_bundle_catalog_url) return true;
    auto mirrors = m_bundle_catalog_mirrors;
    for (const auto* address : {&m_bundle_catalog_url, &url}) {
        if (address->empty() || (L" " + mirrors + L" ").find(L" " + *address + L" ") != std::wstring::npos)
            continue;
        if (!mirrors.empty()) mirrors += L' ';
        mirrors += *address;
    }
    if (!SaveProfileValues({{L"Bundles\\CatalogUrl", url}, {L"Bundles\\CatalogMirrors", mirrors}}))
        return false;
    m_bundle_catalog_mirrors = std::move(mirrors);
    m_bundle_catalog_url = std::move(url);
    if (m_song_bundles) m_song_bundles->SourceChanged();
    return true;
}

bool AimpLyricPlugin::SaveBundleCatalogMirror(const std::wstring& previous_url, const std::wstring& url,
                                                const bundle_online::MirrorProfile& profile,
                                                const bundle_online::Credentials& credentials) {
    using namespace bundle_online;
    if (!IsCatalogUrl(url) || url == DefaultCatalogUrl() || previous_url == DefaultCatalogUrl() ||
        (profile.webdav && !IsHttpsCatalogUrl(url))) return false;

    std::wistringstream in(m_bundle_catalog_mirrors);
    std::vector<std::wstring> mirrors;
    bool replaced = false;
    for (std::wstring address; in >> address;) {
        if (address == previous_url) {
            mirrors.push_back(url);
            replaced = true;
        } else if (address == url) {
            if (!previous_url.empty()) return false;
            replaced = true;
            mirrors.push_back(url);
        } else {
            mirrors.push_back(std::move(address));
        }
    }
    if (!replaced) mirrors.push_back(url);
    std::wostringstream addresses;
    for (size_t i = 0; i < mirrors.size(); ++i) {
        if (i) addresses << L' ';
        addresses << mirrors[i];
    }

    auto profiles = DecodeMirrorProfiles(m_bundle_catalog_profiles);
    if (!previous_url.empty() && previous_url != url) profiles.erase(previous_url);
    profiles[url] = profile;
    const auto encoded = EncodeMirrorProfiles(profiles);
    const auto old_credentials = ReadCredentials(url);
    const bool changed_credentials = old_credentials.username != credentials.username ||
                                     old_credentials.password != credentials.password;
    if (changed_credentials && !SaveCredentials(url, credentials)) return false;
    if (!SaveProfileValues({{L"Bundles\\CatalogUrl", url}, {L"Bundles\\CatalogMirrors", addresses.str()},
                            {L"Bundles\\CatalogProfiles", encoded}})) {
        if (changed_credentials) SaveCredentials(url, old_credentials);
        return false;
    }
    if (!previous_url.empty() && previous_url != url) RemoveCredentials(previous_url);
    const bool source_changed = m_bundle_catalog_url != url || changed_credentials;
    m_bundle_catalog_url = url;
    m_bundle_catalog_mirrors = addresses.str();
    m_bundle_catalog_profiles = encoded;
    if (m_song_bundles && source_changed) m_song_bundles->SourceChanged();
    return true;
}

bool AimpLyricPlugin::RemoveBundleCatalogMirror(const std::wstring& url) {
    if (url.empty() || url == bundle_online::DefaultCatalogUrl()) return false;
    std::wistringstream in(m_bundle_catalog_mirrors);
    std::wstring mirrors;
    for (std::wstring address; in >> address;) {
        if (address == url) continue;
        if (!mirrors.empty()) mirrors += L' ';
        mirrors += address;
    }
    const auto active = url == m_bundle_catalog_url ? std::wstring{} : m_bundle_catalog_url;
    const auto previous = bundle_online::ReadCredentials(url);
    if (!bundle_online::RemoveCredentials(url)) return false;
    auto profiles = bundle_online::DecodeMirrorProfiles(m_bundle_catalog_profiles);
    profiles.erase(url);
    const auto encoded = bundle_online::EncodeMirrorProfiles(profiles);
    if (!SaveProfileValues({{L"Bundles\\CatalogUrl", active}, {L"Bundles\\CatalogMirrors", mirrors},
                            {L"Bundles\\CatalogProfiles", encoded}})) {
        bundle_online::SaveCredentials(url, previous);
        return false;
    }
    m_bundle_catalog_url = active;
    m_bundle_catalog_mirrors = std::move(mirrors);
    m_bundle_catalog_profiles = encoded;
    if (m_song_bundles && active.empty()) m_song_bundles->SourceChanged();
    return true;
}

void AimpLyricPlugin::LoadAimpConfig(bool restore_position) {
    if (!m_config || !m_window) return;
    auto rd_str = [&](const wchar_t* key, const wchar_t* def) {
        Microsoft::WRL::ComPtr<IAIMPString> k, v;
        k.Attach(make_str(m_core, key));
        if (k && SUCCEEDED(m_config->GetValueAsString(k.Get(), v.GetAddressOf())) && v)
            return std::wstring(v->GetData(), v->GetLength());
        return std::wstring(def);
    };
    m_bundle_catalog_url = rd_str(L"Bundles\\CatalogUrl", L"");
    m_bundle_catalog_mirrors = rd_str(L"Bundles\\CatalogMirrors", L"");
    m_bundle_catalog_profiles = rd_str(L"Bundles\\CatalogProfiles", L"");
    m_auto_song_bundles = rd_str(L"Bundles\\AutoSongBundles", L"1") != L"0";
    m_song_bundle_bindings = rd_str(L"Bundles\\SongBindings", L"");
    auto rd_flt = [&](const wchar_t* key, float def) {
        IAIMPString* k = make_str(m_core, key);
        double v = def;
        m_config->GetValueAsFloat(k, &v);
        return (float)v;
    };
    auto rd_int = [&](const wchar_t* key, int def) {
        IAIMPString* k = make_str(m_core, key);
        INT64 v = def;
        m_config->GetValueAsInt64(k, &v);
        return (int)v;
    };
    auto rd_clr = [&](const wchar_t* key, D2D1_COLOR_F def, bool* present = nullptr) -> D2D1_COLOR_F {
        IAIMPString* k = make_str(m_core, key);
        IAIMPString* v = nullptr;
        if (SUCCEEDED(m_config->GetValueAsString(k, &v)) && v) {
            // Stored as "RRGGBB" - parse channels directly to avoid
            // COLORREF's BGR layout (GetRValue/GetBValue would swap R/B).
            if (v->GetLength() >= 6) {
                const wchar_t* h = v->GetData();
                auto hex2 = [&](int off) -> float {
                    long val = wcstol(std::wstring(h + off, 2).c_str(), nullptr, 16);
                    return (float)(val & 0xFF) / 255.0f;
                };
                if (present) *present = true;
                return {hex2(0), hex2(2), hex2(4), def.a};
            }
        }
        return def;
    };

    m_suppress_win7_platform_update_prompt =
        rd_int(L"Compatibility\\SuppressWin7PlatformUpdatePrompt", 0) != 0;

    LyricTheme t = m_base_theme;
    t.font_name         = rd_str(L"Lyrics\\FontName", L"\u5FAE\u8F6F\u96C5\u9ED1");
    t.font_face_label   = rd_str(L"Lyrics\\FontFaceLabel", L"");
    t.font_weight       = (DWRITE_FONT_WEIGHT)rd_int(L"Lyrics\\FontWeight", (int)DWRITE_FONT_WEIGHT_REGULAR);
    t.font_style = rd_int(L"Lyrics\\FontStyle", 0) == DWRITE_FONT_STYLE_ITALIC
        ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
    t.display_mode = rd_str(L"Lyrics\\DisplayEffect", L"");
    if (t.display_mode.empty()) t.display_mode = LegacyDisplayEffectId(rd_int(L"Lyrics\\DisplayMode", 0));
    t.unplayed_gradient_midpoint = std::clamp(rd_int(L"Lyrics\\UnplayedGradientMidpoint", 50), 1, 99);
    t.played_gradient_midpoint = std::clamp(rd_int(L"Lyrics\\PlayedGradientMidpoint", 50), 1, 99);
    t.glyph_reveal = rd_str(L"Lyrics\\GlyphEffect", L"");
    if (t.glyph_reveal.empty()) t.glyph_reveal = LegacyRevealEffectId(rd_int(L"Lyrics\\GlyphRevealStyle", 0));
    t.highlight_enabled = rd_int(L"Lyrics\\HighlightEnabled", 1) != 0;
    t.glow_enabled = rd_int(L"Lyrics\\GlowEnabled", 0) != 0;
    const auto read_glow = [&](const wchar_t* color_key, const wchar_t* radius_key) {
        LyricGlow glow;
        bool present = false;
        const auto color = rd_clr(color_key, {0, 0, 0, 1}, &present);
        if (present) glow.color = color;
        glow.radius = std::clamp(rd_int(radius_key, kDefaultGlowRadius), 0, kMaxGlowRadius);
        return glow;
    };
    t.base_glow = read_glow(L"Lyrics\\BaseGlowColor", L"Lyrics\\BaseGlowRadius");
    t.played_glow = read_glow(L"Lyrics\\PlayedGlowColor", L"Lyrics\\PlayedGlowRadius");
    t.font_size_current = rd_flt(L"Lyrics\\FontSizeCurrent", 38.4f);
    t.font_size_normal  = rd_flt(L"Lyrics\\FontSizeNormal", 32.0f);
    t.text_current      = rd_clr(L"Lyrics\\ColorCurrent", {0,1,1,1});
    t.text_next         = rd_clr(L"Lyrics\\ColorNext", {0.5019608f,1,1,1});
    t.text_current_end  = rd_clr(L"Lyrics\\ColorCurrentEnd", {1,0.5019608f,0.7529412f,1});
    t.text_next_end     = rd_clr(L"Lyrics\\ColorNextEnd", {1,0.6588235f,0.8274510f,1});
    t.outline           = rd_clr(L"Lyrics\\ColorOutline", {0,0,0,0.75f});
    t.outline_next      = rd_clr(L"Lyrics\\ColorOutlineNext", {0,0,0,0.75f});
    t.background_enabled = rd_int(L"Lyrics\\BackgroundEnabled", LyricTheme{}.background_enabled) != 0;
    t.background         = rd_clr(L"Lyrics\\BackgroundColor", {0,0,0,0.45f});
    t.custom_text_current     = rd_clr(L"Lyrics\\CustomColorCurrent", {0,1,1,1});
    t.custom_text_next        = rd_clr(L"Lyrics\\CustomColorNext", {0.5019608f,1,1,1});
    t.custom_text_current_end = rd_clr(L"Lyrics\\CustomColorCurrentEnd", {1,0.5019608f,0.7529412f,1});
    t.custom_text_next_end    = rd_clr(L"Lyrics\\CustomColorNextEnd", {1,0.6588235f,0.8274510f,1});
    t.color_scheme      = rd_int(L"Lyrics\\ColorScheme", kLyricCustomIndex);
    if (t.color_scheme >= 0 && t.color_scheme < kLyricPresetCount) {
        // Preset scheme: both lines share the same gradient colors.
        const LyricColorPreset& p = kLyricColorPresets[t.color_scheme];
        t.text_current      = p.color1;
        t.text_next         = p.color1;
        t.text_current_end  = p.color2;
        t.text_next_end     = p.color2;
    }
    // Opacity is stored separately (alpha is not part of the RRGGBB string).
    float opacity = rd_flt(L"Lyrics\\Opacity", 1.0f);
    if (opacity < 0.1f) opacity = 0.1f;
    if (opacity > 1.0f) opacity = 1.0f;
    t.text_current.a = opacity;
    t.outline.a      = opacity * 0.75f;
    float opacity_next = rd_flt(L"Lyrics\\OpacityNext", 1.0f);
    if (opacity_next < 0.1f) opacity_next = 0.1f;
    if (opacity_next > 1.0f) opacity_next = 1.0f;
    t.text_next.a    = opacity_next;
    t.outline_next.a = opacity_next * 0.75f;
    t.text_current_end.a = t.text_current.a;
    t.text_next_end.a    = t.text_next.a;
    float background_opacity = rd_flt(L"Lyrics\\BackgroundOpacity", 0.45f);
    if (background_opacity < 0.0f) background_opacity = 0.0f;
    if (background_opacity > 1.0f) background_opacity = 1.0f;
    t.background.a = background_opacity;

    if (restore_position) {
        const auto imported = rd_str(L"Effects\\Imported", L"");
        EffectPack pack;
        EffectRegistry registry;
        if (!imported.empty() && EffectPack::Parse(EffectConfigText(imported, false), pack) && registry.Add(pack))
            m_window->SetEffects(std::move(registry));
        auto styles = rd_str(L"SongStyles\\Data", L"");
        if (styles.empty()) styles = rd_str(L"AlbumStyles\\Data", L"");
        if (!styles.empty()) m_song_styles.Decode(styles);
    }
    m_base_theme = std::move(t);
    ApplySongStyle(PlayingSong().id, true);
    m_window->SetPinned(rd_int(L"Lyrics\\Pinned", 1) != 0);
    m_window->SetLocked(rd_int(L"Lyrics\\Locked", 0) != 0);
    m_window->SetShowTranslation(rd_int(L"Lyrics\\ShowTranslation", 0) != 0);
    if (restore_position) {
        const int x = rd_int(L"Lyrics\\WindowX", INT_MIN);
        const int y = rd_int(L"Lyrics\\WindowY", INT_MIN);
        int width, height;
        m_window->GetSize(width, height);
        if (x != INT_MIN && y != INT_MIN && x <= INT_MAX - width && y <= INT_MAX - height) {
            const RECT saved_rect{x, y, x + width, y + height};
            if (MonitorFromRect(&saved_rect, MONITOR_DEFAULTTONULL))
                m_window->MoveTo(x, y);
        }
    }
    if (restore_position) {
        // Store the user's floating preference independently of dock visibility.
        if (rd_int(L"Lyrics\\Visible", 1) != 0) m_window->Show();
        const int legacy_percent = std::clamp(rd_int(L"Lyrics\\DockFontPercent", 100), 75, 150);
        const int legacy_size = (30 * legacy_percent + 50) / 100;
        m_window->SetDockFontSize(rd_int(L"Lyrics\\DockFontSize", legacy_size));
        m_window->SetDocked(rd_int(L"Lyrics\\Docked", 0) != 0);
    }
}

void AimpLyricPlugin::SaveAimpConfig() {
    if (!m_config || !m_window) return;
    const auto& t = m_base_theme;
    auto wr_str = [&](const wchar_t* key, const std::wstring& val) {
        IAIMPString* k = make_str(m_core, key);
        IAIMPString* v = make_str(m_core, val.c_str());
        m_config->SetValueAsString(k, v);
    };
    auto wr_flt = [&](const wchar_t* key, float val) {
        IAIMPString* k = make_str(m_core, key);
        m_config->SetValueAsFloat(k, val);
    };
    auto wr_int = [&](const wchar_t* key, int val) {
        IAIMPString* k = make_str(m_core, key);
        m_config->SetValueAsInt64(k, val);
    };
    auto wr_clr = [&](const wchar_t* key, D2D1_COLOR_F c) {
        wchar_t buf[16];
        swprintf(buf, 16, L"%02X%02X%02X",
                 static_cast<unsigned>(std::lround(c.r * 255)),
                 static_cast<unsigned>(std::lround(c.g * 255)),
                 static_cast<unsigned>(std::lround(c.b * 255)));
        wr_str(key, buf);
    };

    wr_str(L"Lyrics\\FontName",       t.font_name);
    wr_str(L"Lyrics\\FontFaceLabel", t.font_face_label);
    wr_int(L"Lyrics\\FontWeight",     (int)t.font_weight);
    wr_int(L"Lyrics\\FontStyle", static_cast<int>(t.font_style));
    wr_str(L"Lyrics\\DisplayEffect", t.display_mode);
    wr_int(L"Lyrics\\UnplayedGradientMidpoint", t.unplayed_gradient_midpoint);
    wr_int(L"Lyrics\\PlayedGradientMidpoint", t.played_gradient_midpoint);
    wr_str(L"Lyrics\\GlyphEffect", t.glyph_reveal);
    wr_int(L"Lyrics\\HighlightEnabled", t.highlight_enabled);
    wr_int(L"Lyrics\\GlowEnabled", t.glow_enabled);
    const auto write_glow = [&](const wchar_t* color_key, const wchar_t* radius_key,
                                const LyricGlow& glow) {
        if (glow.color) wr_clr(color_key, *glow.color);
        else wr_str(color_key, L"");
        wr_int(radius_key, glow.radius);
    };
    write_glow(L"Lyrics\\BaseGlowColor", L"Lyrics\\BaseGlowRadius", t.base_glow);
    write_glow(L"Lyrics\\PlayedGlowColor", L"Lyrics\\PlayedGlowRadius", t.played_glow);
    wr_flt(L"Lyrics\\FontSizeCurrent", t.font_size_current);
    wr_flt(L"Lyrics\\FontSizeNormal",  t.font_size_normal);
    wr_clr(L"Lyrics\\ColorCurrent",   t.text_current);
    wr_clr(L"Lyrics\\ColorNext",      t.text_next);
    wr_clr(L"Lyrics\\ColorCurrentEnd", t.text_current_end);
    wr_clr(L"Lyrics\\ColorNextEnd",    t.text_next_end);
    wr_clr(L"Lyrics\\ColorOutline",   t.outline);
    wr_clr(L"Lyrics\\ColorOutlineNext", t.outline_next);
    wr_int(L"Lyrics\\BackgroundEnabled", t.background_enabled ? 1 : 0);
    wr_clr(L"Lyrics\\BackgroundColor", t.background);
    wr_flt(L"Lyrics\\BackgroundOpacity", t.background.a);
    wr_int(L"Lyrics\\ColorScheme",     t.color_scheme);
    // Keep a separate copy of the custom palette so presets can't destroy it.
    if (t.color_scheme == kLyricCustomIndex) {
        wr_clr(L"Lyrics\\CustomColorCurrent",     t.text_current);
        wr_clr(L"Lyrics\\CustomColorNext",        t.text_next);
        wr_clr(L"Lyrics\\CustomColorCurrentEnd",  t.text_current_end);
        wr_clr(L"Lyrics\\CustomColorNextEnd",     t.text_next_end);
    }
    wr_flt(L"Lyrics\\Opacity",        t.text_current.a);
    wr_flt(L"Lyrics\\OpacityNext",    t.text_next.a);
    wr_int(L"Lyrics\\Visible",        m_window->IsFloatingVisible() ? 1 : 0);
    int x, y;
    if (m_window->GetPos(x, y)) {
        wr_int(L"Lyrics\\WindowX", x);
        wr_int(L"Lyrics\\WindowY", y);
    }
    wr_int(L"Lyrics\\Docked", m_window->IsDocked() ? 1 : 0);
    wr_int(L"Lyrics\\DockFontSize", m_window->DockFontSize());
    wr_int(L"Lyrics\\Pinned",         m_window->IsPinned() ? 1 : 0);
    wr_int(L"Lyrics\\Locked",         m_window->IsLocked() ? 1 : 0);
    wr_int(L"Lyrics\\ShowTranslation", m_window->IsShowTranslation() ? 1 : 0);
    wr_int(L"Compatibility\\SuppressWin7PlatformUpdatePrompt",
           m_suppress_win7_platform_update_prompt ? 1 : 0);
    m_config->FlushCache();
}

// ---------------------------------------------------------------------------
// Lyrics fetching
// ---------------------------------------------------------------------------

static std::wstring read_aimp_str(IAIMPPropertyList* pl, int prop_id) {
    IAIMPString* s = nullptr;
    if (SUCCEEDED(pl->GetValueAsObject(prop_id, IID_IAIMPString, (void**)&s)) && s) {
        std::wstring r(s->GetData(), s->GetLength());
        s->Release();
        return r;
    }
    return L"";
}

static SongEntry SongFromFile(IAIMPFileInfo* file, IAIMPPlaylistItem* item = nullptr) {
    auto uri = item ? read_aimp_str(item, AIMP_PLAYLISTITEM_PROPID_FILENAME) : std::wstring{};
    if (uri.empty() && file) uri = read_aimp_str(file, AIMP_FILEINFO_PROPID_FILENAME);
    return MakeSongEntry(std::move(uri),
        file ? read_aimp_str(file, AIMP_FILEINFO_PROPID_TITLE) : std::wstring{},
        file ? read_aimp_str(file, AIMP_FILEINFO_PROPID_ARTIST) : std::wstring{});
}

SongEntry AimpLyricPlugin::PlayingSong(IAIMPFileInfo* info) const {
    using Microsoft::WRL::ComPtr;
    if (!m_player) return {};
    ComPtr<IAIMPPlaylistItem> item;
    m_player->GetPlaylistItem(item.GetAddressOf());
    ComPtr<IAIMPFileInfo> file;
    if (!info) {
        m_player->GetInfo(file.GetAddressOf());
        info = file.Get();
    }
    return SongFromFile(info, item.Get());
}

void WINAPI AimpLyricPlugin::PlaylistAdded(IAIMPPlaylist* playlist) {
    if (m_song_bundles) m_song_bundles->Watch(playlist, false);
}

void WINAPI AimpLyricPlugin::PlaylistRemoved(IAIMPPlaylist* playlist) {
    if (m_song_bundles) m_song_bundles->Unwatch(playlist);
}

std::wstring AimpLyricPlugin::ResolveSongStyleName(const std::wstring& song) const {
    const auto local = m_song_styles.assignments.find(song);
    if (local != m_song_styles.assignments.end() && m_song_styles.themes.count(local->second))
        return local->second;
    return AutomaticSongStyleName(song);
}

std::wstring AimpLyricPlugin::AutomaticSongStyleName(const std::wstring& song) const {
    const auto tagged = TaggedStyleName(song);
    if (!tagged.empty()) return tagged;
    return m_song_styles.themes.count(m_song_styles.default_style) ? m_song_styles.default_style : std::wstring{};
}

std::wstring AimpLyricPlugin::TaggedStyleName(const std::wstring& song) const {
    return m_song_bundles ? m_song_bundles->TaggedStyle(song) : std::wstring{};
}

std::wstring AimpLyricPlugin::SongBundleIdForStyle(const std::wstring& name) const {
    return m_song_bundles ? m_song_bundles->IdForStyle(name) : std::wstring{};
}

bool AimpLyricPlugin::HasFailedSongBundle(const std::wstring& song) const {
    return m_song_bundles && m_song_bundles->HasFailedBundle(song);
}

std::wstring AimpLyricPlugin::SongBundleStatus(const std::wstring& song) {
    if (!m_song_bundles || song.empty()) return {};
    return m_song_bundles->Status(song);
}

void AimpLyricPlugin::InspectSongBundle(const std::wstring& song) {
    if (m_song_bundles) m_song_bundles->InspectSong(song);
}

void AimpLyricPlugin::RememberInstalledSongBundle(const bundle_online::Entry& entry) {
    if (m_song_bundles && m_song_bundles->RememberInstalled(entry))
        ApplySongStyle(PlayingSong().id, true);
}

void AimpLyricPlugin::RetrySongBundle(const std::wstring& song) {
    if (m_song_bundles) m_song_bundles->Retry(song);
}

bool AimpLyricPlugin::SetAutoSongBundles(bool enabled) {
    if (enabled == m_auto_song_bundles) return true;
    if (!SaveProfileValues({{L"Bundles\\AutoSongBundles", enabled ? L"1" : L"0"}})) return false;
    m_auto_song_bundles = enabled;
    if (m_song_bundles) m_song_bundles->SourceChanged();
    return true;
}

bool AimpLyricPlugin::StoreInstalledSongBundle(const SongStyles& styles, const EffectRegistry& effects,
                                               const std::wstring& bindings) {
    if (!SaveProfileValues({{L"SongStyles\\Data", styles.Encode()},
            {L"Effects\\Imported", EffectConfigText(effects.Imported().Encode(), true)},
            {L"Bundles\\SongBindings", bindings}})) return false;
    m_song_bundle_bindings = bindings;
    return true;
}

SongSectionWriteResult AimpLyricPlugin::SaveSongBundle(const std::wstring& song, const std::wstring& id) {
    const auto result = WriteSongBundleTag(song, id);
    if (result == SongSectionWriteResult::Saved && m_song_bundles) {
        m_song_bundles->TagChanged(song, id);
        if (m_active_song == song) ApplySongStyle(song, true);
    }
    return result;
}

bool AimpLyricPlugin::WriteSongBundleWhenReleased(const std::wstring& song, const std::wstring& id) {
    return m_song_bundles && m_song_bundles->WriteWhenReleased(song, id);
}

void AimpLyricPlugin::ApplySongStyle(const std::wstring& song, bool force) {
    if (!m_window || (!force && song == m_active_song)) return;
    if (m_song_bundles && m_song_bundles->PostRefreshIfOffThread(force)) return;
    const bool changed_song = m_active_song != song;
    m_active_song = song;
    if (m_song_bundles) m_song_bundles->CheckSong(song, changed_song);
    const auto theme = m_song_styles.themes.find(ResolveSongStyleName(song));
    m_window->SetSections(ReadSongSectionTag(song).value_or(LyricSections{}));
    m_window->SetTheme(theme == m_song_styles.themes.end() ? m_base_theme : theme->second);
}

LyricSections AimpLyricPlugin::LoadSongSectionsForEdit(const std::wstring& song) const {
    if (auto embedded = ReadSongSectionTag(song)) return std::move(*embedded);
    const auto legacy = m_song_styles.sections.find(song);
    return legacy == m_song_styles.sections.end() ? LyricSections{} : legacy->second;
}

SongSectionWriteResult AimpLyricPlugin::SaveSongSections(const std::wstring& song, const LyricSections& sections) {
    const auto result = WriteSongSectionTag(song, sections);
    if (result == SongSectionWriteResult::Saved && m_window && m_active_song == song)
        m_window->SetSections(sections);
    return result;
}

bool AimpLyricPlugin::IsSongInUse(const std::wstring& song) const {
    return m_player && m_player->GetState() != AIMP_PLAYER_STATE_STOPPED && PlayingSong().id == song;
}

std::optional<SectionSavePlayback> AimpLyricPlugin::StopSongForTagSave(const std::wstring& song) {
    if (!IsSongInUse(song)) return std::nullopt;
    SectionSavePlayback playback;
    playback.song = song;
    playback.paused = m_player->GetState() == AIMP_PLAYER_STATE_PAUSED;
    m_player->GetPlaylistItem(playback.item.GetAddressOf());
    if (FAILED(m_player->GetPosition(&playback.position)) || FAILED(m_player->Stop()))
        return std::nullopt;
    return playback;
}

bool AimpLyricPlugin::RestoreSongAfterTagSave(const SectionSavePlayback& playback, bool pause_after_save) {
    using Microsoft::WRL::ComPtr;
    if (!m_player) return false;
    if (m_player->GetState() != AIMP_PLAYER_STATE_STOPPED) return true;
    const auto current_song = PlayingSong().id;
    if (!current_song.empty() && current_song != playback.song) return true;

    ComPtr<IAIMPString> uri;
    if (!playback.item) {
        uri.Attach(make_str(m_core, playback.song.c_str()));
        if (!uri) return false;
    }
    const bool pause = pause_after_save || playback.paused;
    const LongWord flags = pause ? AIMP_SERVICE_PLAYER_FLAGS_PLAY_SUSPENDED : 0;
    ComPtr<IAIMPServicePlayer2> player;
    if (FAILED(m_player->QueryInterface(IID_IAIMPServicePlayer2,
            reinterpret_cast<void**>(player.GetAddressOf()))) && m_core)
        m_core->QueryInterface(IID_IAIMPServicePlayer2, reinterpret_cast<void**>(player.GetAddressOf()));
    if (player) {
        const auto offset = static_cast<float>(playback.position);
        return SUCCEEDED(playback.item ? player->Play2(playback.item.Get(), offset, flags)
            : player->Play4(uri.Get(), offset, flags | AIMP_SERVICE_PLAYER_FLAGS_PLAY_WITHOUT_ADDING_TO_PLAYLIST));
    }

    const auto result = playback.item ? m_player->Play2(playback.item.Get())
        : m_player->Play4(uri.Get(), AIMP_SERVICE_PLAYER_FLAGS_PLAY_WITHOUT_ADDING_TO_PLAYLIST);
    if (FAILED(result)) return false;
    const bool seeked = SUCCEEDED(m_player->SetPosition(playback.position));
    const bool restored_state = !pause || SUCCEEDED(m_player->Pause());
    return seeked && restored_state;
}

int AimpLyricPlugin::CurrentSectionCue(const std::wstring& song, std::wstring* lyric) {
    double position;
    if (!m_window || !m_player || song.empty() || PlayingSong().id != song ||
        FAILED(m_player->GetPosition(&position))) return -1;
    return m_window->LyricCueAt(static_cast<int>(position * 1000.0), lyric);
}

bool AimpLyricPlugin::PreviewSection(const std::wstring& song, int lyric_ms, const LyricSections& draft) {
    if (!m_window || !m_player || song.empty() || PlayingSong().id != song) return false;
    const int start = m_window->PlaybackTimeForCue(lyric_ms, true);
    m_window->SetSections(draft);
    return SUCCEEDED(m_player->SetPosition(start / 1000.0));
}

void AimpLyricPlugin::RestoreSectionPreview(const std::wstring& song) {
    if (!m_window || m_active_song != song) return;
    m_window->SetSections(ReadSongSectionTag(song).value_or(LyricSections{}));
}

std::wstring AimpLyricPlugin::ActiveStyleName() const {
    return ResolveSongStyleName(m_active_song);
}

void AimpLyricPlugin::SetBaseTheme(const LyricTheme& theme) {
    m_base_theme = theme;
    ApplySongStyle(PlayingSong().id, true);
}

bool AimpLyricPlugin::AssignSongStyle(const std::wstring& song, const std::wstring& name) {
    auto styles = m_song_styles;
    if (name.empty()) styles.assignments.erase(song);
    else styles.assignments.insert_or_assign(song, name);
    if (!SaveProfileValues({{L"SongStyles\\Data", styles.Encode()}})) return false;
    m_song_styles = std::move(styles);
    if (m_active_song == song) ApplySongStyle(song, true);
    return true;
}

bool AimpLyricPlugin::ReplaceSongStyles(SongStyles styles, const EffectRegistry* effects) {
    std::vector<std::pair<const wchar_t*, std::wstring>> values{{L"SongStyles\\Data", styles.Encode()}};
    if (effects) values.emplace_back(L"Effects\\Imported", EffectConfigText(effects->Imported().Encode(), true));
    if (!SaveProfileValues(values)) return false;
    m_song_styles = std::move(styles);
    if (effects && m_window) m_window->SetEffects(*effects);
    ApplySongStyle(PlayingSong().id, true);
    return true;
}

std::vector<SongEntry> AimpLyricPlugin::ListSongs(bool qualify_duplicate_labels) const {
    using Microsoft::WRL::ComPtr;
    std::map<std::wstring, SongEntry> songs;
    const auto add = [&](SongEntry song) {
        if (!song.id.empty()) songs.try_emplace(song.id, std::move(song));
    };
    const auto result = [&] {
        for (const auto& assignment : m_song_styles.assignments)
            if (!songs.count(assignment.first)) add(MakeSongEntry(assignment.first));
        for (const auto& section : m_song_styles.sections)
            if (!songs.count(section.first)) add(MakeSongEntry(section.first));
        std::vector<SongEntry> sorted;
        sorted.reserve(songs.size());
        for (auto& entry : songs) sorted.push_back(std::move(entry.second));
        std::stable_sort(sorted.begin(), sorted.end(), [](const SongEntry& a, const SongEntry& b) {
            return CompareStringOrdinal(a.label.c_str(), -1, b.label.c_str(), -1, TRUE) == CSTR_LESS_THAN;
        });
        for (size_t start = 0; qualify_duplicate_labels && start < sorted.size();) {
            size_t end = start + 1;
            while (end < sorted.size() && CompareStringOrdinal(sorted[start].label.c_str(), -1,
                    sorted[end].label.c_str(), -1, TRUE) == CSTR_EQUAL)
                ++end;
            if (end - start > 1)
                for (size_t i = start; i < end; ++i) sorted[i].label += L" (" + sorted[i].id + L")";
            start = end;
        }
        return sorted;
    };
    add(PlayingSong());

    ComPtr<IAIMPServicePlaylistManager> playlists;
    m_core->QueryInterface(IID_IAIMPServicePlaylistManager,
        reinterpret_cast<void**>(playlists.GetAddressOf()));
    if (playlists) {
        for (int i = 0, count = playlists->GetLoadedPlaylistCount(); i < count; ++i) {
            ComPtr<IAIMPPlaylist> playlist;
            if (FAILED(playlists->GetLoadedPlaylist(i, playlist.GetAddressOf())) || !playlist) continue;
            for (int j = 0, items = playlist->GetItemCount(); j < items; ++j) {
                ComPtr<IAIMPPlaylistItem> item;
                ComPtr<IAIMPFileInfo> file;
                if (FAILED(playlist->GetItem(j, IID_IAIMPPlaylistItem,
                        reinterpret_cast<void**>(item.GetAddressOf()))) || !item)
                    continue;
                item->GetValueAsObject(AIMP_PLAYLISTITEM_PROPID_FILEINFO, IID_IAIMPFileInfo,
                    reinterpret_cast<void**>(file.GetAddressOf()));
                add(SongFromFile(file.Get(), item.Get()));
            }
        }
    }

    ComPtr<IAIMPServiceMusicLibrary> library;
    ComPtr<IAIMPObjectList> fields;
    m_core->QueryInterface(IID_IAIMPServiceMusicLibrary, reinterpret_cast<void**>(library.GetAddressOf()));
    if (!library || FAILED(m_core->CreateObject(IID_IAIMPObjectList,
            reinterpret_cast<void**>(fields.GetAddressOf()))) || !fields)
        return result();
    for (const auto* field : {AIMPML_RESERVED_FIELD_FILENAME,
                              AIMPML_LOCALDATASTORAGE_FIELD_TITLE, AIMPML_LOCALDATASTORAGE_FIELD_ARTIST}) {
        ComPtr<IAIMPString> name;
        name.Attach(make_str(m_core, field));
        if (!name || FAILED(fields->Add(name.Get()))) return result();
    }
    const auto add_rows = [&](IUnknown* data) {
        ComPtr<IAIMPMLDataProviderSelection> rows;
        if (!data || FAILED(data->QueryInterface(IID_IAIMPMLDataProviderSelection,
                reinterpret_cast<void**>(rows.GetAddressOf()))) || !rows)
            return false;
        bool has_rows = false;
        while (rows->NextRow()) {
            const auto field = [&](int index) {
                int length = 0;
                const auto* value = rows->GetValueAsString(index, &length);
                return value && length > 0 ? std::wstring(value, length) : std::wstring{};
            };
            add(MakeSongEntry(field(0), field(1), field(2)));
            has_rows = true;
        }
        return has_rows;
    };
    for (int i = 0, count = library->GetStorageCount(); i < count; ++i) {
        ComPtr<IAIMPMLDataProvider2> paged;
        if (SUCCEEDED(library->GetStorage(i, IID_IAIMPMLDataProvider2,
                reinterpret_cast<void**>(paged.GetAddressOf()))) && paged) {
            ComPtr<IUnknown> page;
            bool loaded = false;
            do {
                ComPtr<IUnknown> data;
                if (FAILED(paged->GetData(fields.Get(), nullptr, nullptr,
                        page.GetAddressOf(), data.GetAddressOf()))) break;
                loaded = true;
                if (!add_rows(data.Get())) break;
            } while (page);
            if (loaded) continue;
        }

        ComPtr<IAIMPMLDataProvider> provider;
        ComPtr<IUnknown> data;
        if (SUCCEEDED(library->GetStorage(i, IID_IAIMPMLDataProvider,
                reinterpret_cast<void**>(provider.GetAddressOf()))) && provider &&
            SUCCEEDED(provider->GetData(fields.Get(), nullptr, data.GetAddressOf())))
            add_rows(data.Get());
    }
    return result();
}


// Splits unsynced text into lines, spaced 3 seconds apart.
static LyricData split_plain_text(const std::wstring& content) {
    LyricData data;
    std::wstring line;
    int t = 0;
    for (size_t i = 0; i <= content.size(); ++i) {
        if (i == content.size() || content[i] == L'\n') {
            // Trim each line: lyrics from external sources (e.g. AIMP's
            // service for CUE tracks) often carry trailing spaces that would
            // otherwise be rendered as-is.
            size_t b = 0, e = line.size();
            while (b < e && (line[b] == L' ' || line[b] == L'\t' || line[b] == L'\r')) ++b;
            while (e > b && (line[e - 1] == L' ' || line[e - 1] == L'\t' ||
                             line[e - 1] == L'\r')) --e;
            line = line.substr(b, e - b);
            if (!line.empty()) { data.lines.push_back({t, line}); t += 3000; }
            line.clear();
        } else if (content[i] != L'\r') {
            line += content[i];
        }
    }
    return data;
}

// Returns true if the content supplied usable lyrics and was applied.
static bool parse_and_apply(const std::wstring& content, int type, LyricsWindow* win) {
    if (!win || content.empty()) return false;

    LyricData data;
    ParseLRC(content, data);

    // Synced lyrics are only usable when they contain real timestamp tags.
    if (data.timed_lines > 0) {
        win->SetLyrics(data);
        return true;
    }
    // Unsynced/unknown text - show as plain lines.
    if (type != AIMP_LYRICS_TYPE_SYNCED) {
        data = split_plain_text(content);
        if (!data.lines.empty()) {
            win->SetLyrics(data);
            return true;
        }
    }
    return false;
}

// Returns 0 = no usable embedded lyrics, 1 = synced lyrics applied,
// 2 = embedded plain text available (used only if no synced source exists).
static int embedded_lyrics_state(const std::wstring& content, LyricsWindow* win,
                                 LyricData* out_plain) {
    if (!win || content.empty()) return 0;
    LyricData data;
    if (ParseLRC(content, data) && data.timed_lines > 0 && !data.lines.empty()) {
        win->SetLyrics(data);
        return 1;
    }
    *out_plain = split_plain_text(content);
    return out_plain->lines.empty() ? 0 : 2;
}

static int count_translations(const LyricData& d) {
    int n = 0;
    for (const auto& l : d.lines)
        if (!l.translation.empty()) ++n;
    return n;
}

// Debug-only log (append-only, %TEMP%\aimp_lyric_debug.log); compiled out
// of release builds so the shipped plugin never writes user data to disk.
#ifdef NDEBUG
static void LogLyric(const std::wstring&) {}
#else
static std::string dbg_utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(),
                                nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n,
                        nullptr, nullptr);
    return s;
}

static void LogLyric(const std::wstring& msg) {
    wchar_t tmp[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, tmp)) return;
    const std::wstring path = std::wstring(tmp) + L"aimp_lyric_debug.log";
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t head[64];
    swprintf(head, 64, L"[%02u:%02u:%02u] ", st.wHour, st.wMinute, st.wSecond);
    const std::string out = dbg_utf8(head) + dbg_utf8(msg) + "\r\n";
    DWORD w = 0;
    WriteFile(h, out.c_str(), (DWORD)out.size(), &w, nullptr);
    CloseHandle(h);
}
#endif

void AimpLyricPlugin::SyncLyricsPosition() {
    double position = 0;
    if (m_window && m_player && SUCCEEDED(m_player->GetPosition(&position)))
        m_window->SetPosition(static_cast<int>(position * 1000.0), true);
}

void CALLBACK AimpLyricPlugin::OnLyricsReceived(IAIMPLyrics* Lyrics, void* UserData) {
    auto* self = static_cast<AimpLyricPlugin*>(UserData);
    if (!self || !self->m_window) return;

    bool applied = false;
    if (Lyrics) {
        IAIMPString* text = nullptr;
        int type = AIMP_LYRICS_TYPE_UNKNOWN;
        Lyrics->GetValueAsObject(AIMP_LYRICS_PROPID_TEXT, IID_IAIMPString, (void**)&text);
        Lyrics->GetValueAsInt32(AIMP_LYRICS_PROPID_TYPE, &type);
        if (text) {
            std::wstring content(text->GetData(), text->GetLength());
            text->Release();
            applied = parse_and_apply(content, type, self->m_window);
            LogLyric(L"service: callback type=" + std::to_wstring(type) +
                     L" chars=" + std::to_wstring(content.size()) +
                     L" applied=" + std::to_wstring(applied ? 1 : 0));
        }
    }

    if (applied) {
        self->SyncLyricsPosition();
        return;
    }
    // A timed local LRC can still arrive while the service request is pending.
    {
        IAIMPFileInfo* fi = nullptr;
        if (self->m_player && SUCCEEDED(self->m_player->GetInfo(&fi)) && fi) {
            const bool loaded = self->TryLoadLocalLrc(fi);
            fi->Release();
            if (loaded) {
                self->SyncLyricsPosition();
                return;
            }
        }
        self->m_window->SetLyrics(LyricData{});
    }
}

void AimpLyricPlugin::FetchLyrics() {
    if (!m_player || !m_window) return;
    CancelLrcReload();

    IAIMPFileInfo* fi = nullptr;
    if (FAILED(m_player->GetInfo(&fi)) || !fi) {
        ApplySongStyle({});
        // Cannot get the current track - clear stale lyrics immediately.
        m_window->SetLyrics(LyricData{});
        return;
    }

    ApplySongStyle(PlayingSong(fi).id);
    // Clear the previous track while looking up lyrics for the new one.
    if (m_window) m_window->SetLyrics(LyricData{});

    // 1) Local .lrc has the highest priority (same path, .lrc extension, or
    // "Artist - Title.lrc"). It may not exist yet if an external plugin is
    // still downloading it, so failure starts a short background retry
    // schedule (see CheckLrcReload).
    if (TryLoadLocalLrc(fi)) {
        fi->Release();
        SyncLyricsPosition();
        return;
    }

    // 2) Embedded lyrics (AIMP_FILEINFO_PROPID_LYRICS = 21). Synced lyrics
    // win immediately; plain text is demoted to a fallback below.
    std::wstring embedded_text;
    LyricData embedded_plain;
    {
        IAIMPString* embedded = nullptr;
        if (SUCCEEDED(fi->GetValueAsObject(21, IID_IAIMPString, (void**)&embedded)) && embedded) {
            embedded_text.assign(embedded->GetData(), embedded->GetLength());
            embedded->Release();
        }
    }
    const int emb_state = embedded_lyrics_state(embedded_text, m_window, &embedded_plain);
    if (emb_state == 1) {
        LogLyric(L"embedded: applied (synced)");
        fi->Release();
        SyncLyricsPosition();
        ScheduleLrcReload();   // a late local .lrc still has priority
        return;
    }
    LogLyric(L"embedded: " + std::to_wstring(embedded_text.size()) +
             L" chars, not synced (kept as fallback)");

    // 3) Fallback: untimed embedded plain text (before the online service).
    if (emb_state == 2) {
        m_window->SetLyrics(embedded_plain);
        LogLyric(L"embedded: plain-text fallback applied, lines=" +
                 std::to_wstring(embedded_plain.lines.size()));
        fi->Release();
        SyncLyricsPosition();
        ScheduleLrcReload();
        return;
    }

    // 4) Fallback: AIMP lyrics service
    if (m_lyrics_svc) {
        const HRESULT hr = m_lyrics_svc->Get(fi, 0, OnLyricsReceived, this, nullptr);
        LogLyric(L"service: requested, hr=" + std::to_wstring((long)hr));
    }

    fi->Release();
    ScheduleLrcReload();
}

// Attempts to load a timed .lrc for the current track and apply it.
// Search order: same-name as the audio file first (e.g. "Disc 1.lrc" for
// "Disc 1.flac"), then the entry/track name built from metadata
// ("Artist - Title.lrc"). Returns true when usable timed lyrics were applied.
static bool ReadLocalLrc(const std::wstring& audio_path, const std::wstring& artist,
                         const std::wstring& title, LyricData& data) {
    if (audio_path.empty() || audio_path.find(L"://") != std::wstring::npos) return false;
    std::vector<std::wstring> candidates;
    auto dot = audio_path.rfind(L'.');
    if (dot != std::wstring::npos)
        candidates.push_back(audio_path.substr(0, dot) + L".lrc");

    if (!artist.empty() && !title.empty()) {
        // Same directory as the audio file; entry name formatted like the
        // track metadata ("Artist - Title.lrc").
        auto slash = audio_path.find_last_of(L"\\/");
        std::wstring dir = slash == std::wstring::npos ? L"" : audio_path.substr(0, slash + 1);
        std::wstring base;
        base.reserve(artist.size() + title.size() + 3);
        base += artist;
        base += L" - ";
        base += title;
        for (auto& ch : base) {
            if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' ||
                ch == L'?' || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|')
                ch = L'_';
        }
        candidates.push_back(dir + base + L".lrc");
    }

    for (const auto& lrc_path : candidates) {
        if (ReadTimedLrcFile(lrc_path.c_str(), data)) {
            LogLyric(L"local-lrc: " + lrc_path + L" loaded, timed=" +
                     std::to_wstring(data.timed_lines) + L" lines=" +
                     std::to_wstring(data.lines.size()) + L" trans=" +
                     std::to_wstring(count_translations(data)));
            return true;
        }
        LogLyric(L"local-lrc: no usable lyrics: " + lrc_path);
    }
    return false;
}

bool AimpLyricPlugin::TryLoadLocalLrc(IAIMPFileInfo* fi) {
    if (!fi || !m_window) return false;
    LyricData data;
    if (!ReadLocalLrc(read_aimp_str(fi, AIMP_FILEINFO_PROPID_FILENAME),
                      read_aimp_str(fi, AIMP_FILEINFO_PROPID_ARTIST),
                      read_aimp_str(fi, AIMP_FILEINFO_PROPID_TITLE), data)) return false;
    m_window->SetLyrics(data);
    return true;
}

LyricData AimpLyricPlugin::LoadSectionLyrics(const std::wstring& song) {
    using Microsoft::WRL::ComPtr;
    LyricData data;
    if (song.empty()) return data;
    ComPtr<IAIMPFileInfo> info;
    if (m_player && PlayingSong().id == song) {
        if (m_window && m_active_song == song) {
            data = m_window->CopyLyrics();
            if (data.timed_lines > 0) return data;
        }
        m_player->GetInfo(info.GetAddressOf());
    } else if (song.find(L"://") == std::wstring::npos) {
        ComPtr<IAIMPServiceFileInfo> files;
        ComPtr<IAIMPString> uri;
        uri.Attach(make_str(m_core, song.c_str()));
        if (uri && SUCCEEDED(m_core->QueryInterface(IID_IAIMPServiceFileInfo,
                reinterpret_cast<void**>(files.GetAddressOf()))) &&
            SUCCEEDED(m_core->CreateObject(IID_IAIMPFileInfo, reinterpret_cast<void**>(info.GetAddressOf()))))
            files->GetFileInfoFromFileURI(uri.Get(), 0, info.Get());
    }

    const auto audio_path = info ? read_aimp_str(info.Get(), AIMP_FILEINFO_PROPID_FILENAME) : L"";
    if (ReadLocalLrc(audio_path.empty() ? song : audio_path,
                     info ? read_aimp_str(info.Get(), AIMP_FILEINFO_PROPID_ARTIST) : L"",
                     info ? read_aimp_str(info.Get(), AIMP_FILEINFO_PROPID_TITLE) : L"", data)) return data;

    if (info && ParseLRC(read_aimp_str(info.Get(), AIMP_FILEINFO_PROPID_LYRICS), data) &&
        data.timed_lines > 0) return data;
    return {};
}

// Starts the late-.lrc retry schedule (5 attempts at growing delays).
void AimpLyricPlugin::ScheduleLrcReload() {
    if (!m_window || !m_window->IsVisible()) return;
    m_lrc_reload_pending = true;
    m_lrc_reload_step    = 0;
    m_lrc_reload_start_tick = GetTickCount64();
}

void AimpLyricPlugin::CancelLrcReload() {
    m_lrc_reload_pending = false;
    m_lrc_reload_step    = 0;
}

// Called from CoreMessage position updates; retries the local .lrc at the
// requested intervals: 250, 500, 750, 2000, 5000 ms (5 attempts total).
void AimpLyricPlugin::CheckLrcReload() {
    if (!m_lrc_reload_pending || !m_window || !m_player) return;
    static const ULONGLONG kDelays[5] = {250, 500, 750, 2000, 5000};
    ULONGLONG target = 0;
    for (int i = 0; i <= m_lrc_reload_step; ++i) target += kDelays[i];
    if (GetTickCount64() - m_lrc_reload_start_tick < target) return;

    IAIMPFileInfo* fi = nullptr;
    bool applied = false;
    if (SUCCEEDED(m_player->GetInfo(&fi)) && fi) {
        applied = TryLoadLocalLrc(fi);
        fi->Release();
    }
    if (applied) {
        CancelLrcReload();
        return;
    }
    if (++m_lrc_reload_step >= 5)
        CancelLrcReload();
}

// ---------------------------------------------------------------------------
// IAIMPActionEvent
// ---------------------------------------------------------------------------

void WINAPI AimpLyricPlugin::OnExecute(IUnknown* /*Data*/) {
    EnsureWindow();
    if (!m_window) return;

    if (m_window->IsVisible()) {
        m_window->Hide();
    } else {
        FetchLyrics();
        m_window->Show();
    }
    UpdateMenuChecked();
}

// ---------------------------------------------------------------------------
// Destructor
// ---------------------------------------------------------------------------

AimpLyricPlugin::~AimpLyricPlugin() {
    Finalize();
}

// ---------------------------------------------------------------------------
// Export
// ---------------------------------------------------------------------------

extern "C" __declspec(dllexport)
HRESULT WINAPI AIMPPluginGetHeader(IAIMPPlugin** Header) {
    if (!Header) return E_POINTER;
    *Header = nullptr;

    // AIMP's standalone tools share the player's plugin directory.
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        const auto* separator = wcsrchr(path, L'\\');
        const auto* executable = separator ? separator + 1 : path;
        if (_wcsicmp(executable, L"AIMPate.exe") == 0 || _wcsicmp(executable, L"AIMPac.exe") == 0)
            return E_NOINTERFACE;
    }

    *Header = new AimpLyricPlugin();
    return *Header ? S_OK : E_OUTOFMEMORY;
}
