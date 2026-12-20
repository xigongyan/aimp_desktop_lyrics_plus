#include "options_frame.h"
#include "online_bundle_browser.h"
#include "online_bundle_catalog.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <commctrl.h>
#include <fstream>
#include <future>
#include <objbase.h>
#include <sstream>

namespace {
constexpr size_t kPageSize = 5;
constexpr UINT_PTR kBrowserSubclass = 1;
constexpr UINT_PTR kBrowserTimer = 1;
constexpr UINT kRedrawMirrorList = WM_APP + 0x4D;
constexpr int kMirrorVisibleRows = 8;
enum ControlId { BundleList = 300, PreviousPage, NextPage, Install = 304, AddMirrorButton, ResetMirror, MirrorUrl, RemoveMirror, EditMirror };
using namespace std::chrono_literals;
}

struct OnlineBundleBrowser::State {
    HWND host;
    Translate tr;
    BundleAction action;
    std::function<void()> clear;
    std::wstring mirror;
    SaveMirror save_mirror;
    StoreMirror store_mirror;
    bundle_online::MirrorProfiles mirror_profiles;
    SaveMirror remove_mirror;
    HWND source = nullptr;
    HWND source_tip = nullptr;
    std::wstring source_tip_text;
    HWND add_mirror_button = nullptr;
    HWND remove_mirror_button = nullptr;
    HWND edit_mirror_button = nullptr;
    HWND reset_mirror = nullptr;
    HWND list = nullptr;
    HWND page_label = nullptr;
    HWND status_label = nullptr;
    std::array<HWND, 3> buttons{};
    std::vector<bundle_online::Entry> entries;
    size_t page = 0;
    bool active = false;
    bool install = false;
    std::future<std::vector<bundle_online::Entry>> catalog;
    std::future<std::string> download;
    bundle_online::Entry pending;
    std::filesystem::path directory;
    std::filesystem::path cached;
    std::string cached_hash;

    State(HWND parent, Translate translate, BundleAction callback, std::function<void()> clear_callback,
          std::wstring mirror_url, SaveMirror save, const std::wstring& mirrors,
          StoreMirror save_profile, SaveMirror remove, bundle_online::MirrorProfiles profiles)
        : host(parent), tr(std::move(translate)), action(std::move(callback)), clear(std::move(clear_callback)),
          mirror(std::move(mirror_url)), save_mirror(std::move(save)),
          store_mirror(std::move(save_profile)), mirror_profiles(std::move(profiles)), remove_mirror(std::move(remove)) {
        if (!host) return;
        if (!SetWindowSubclass(host, WindowProc, kBrowserSubclass, reinterpret_cast<DWORD_PTR>(this))) {
            host = nullptr;
            return;
        }
        source = Add(L"COMBOBOX", MirrorUrl, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS, 0, 180);
        SendMessageW(source, CB_SETMINVISIBLE, kMirrorVisibleRows, 0);
        AddMirror(bundle_online::DefaultCatalogUrl());
        std::wistringstream saved(mirrors);
        for (std::wstring url; saved >> url;)
            if (bundle_online::IsCatalogUrl(url)) AddMirror(url);
        if (!mirror.empty()) AddMirror(mirror);
        source_tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
            WS_POPUP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
            host, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (source_tip && source) {
            auto tip = MirrorTip();
            tip.lpszText = const_cast<wchar_t*>(L"");
            SendMessageW(source_tip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tip));
        }
        ShowMirror();
        add_mirror_button = Add(L"BUTTON", AddMirrorButton, WS_TABSTOP | BS_PUSHBUTTON);
        edit_mirror_button = Add(L"BUTTON", EditMirror, WS_TABSTOP | BS_PUSHBUTTON);
        remove_mirror_button = Add(L"BUTTON", RemoveMirror, WS_TABSTOP | BS_PUSHBUTTON);
        reset_mirror = Add(L"BUTTON", ResetMirror, WS_TABSTOP | BS_PUSHBUTTON);
        list = Add(L"LISTBOX", BundleList, WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, WS_EX_CLIENTEDGE);
        constexpr int button_ids[] = {PreviousPage, NextPage, Install};
        for (size_t i = 0; i < buttons.size(); ++i)
            buttons[i] = Add(L"BUTTON", button_ids[i], WS_TABSTOP | BS_PUSHBUTTON);
        page_label = Add(L"STATIC", 0, SS_CENTER | SS_CENTERIMAGE);
        status_label = Add(L"STATIC", 0, SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS);
        Localize();
        Resize();
        UpdateButtons();
    }

    ~State() {
        if (IsWindow(source_tip)) DestroyWindow(source_tip);
        if (host) {
            KillTimer(host, kBrowserTimer);
            RemoveWindowSubclass(host, WindowProc, kBrowserSubclass);
        }
        std::error_code error;
        if (!cached.empty()) std::filesystem::remove(cached, error);
        if (!directory.empty()) std::filesystem::remove(directory, error);
    }

    HWND Add(const wchar_t* type, int id, DWORD style, DWORD ex = 0, int height = 0) {
        HWND child = CreateWindowExW(ex, type, L"", WS_CHILD | WS_VISIBLE | style,
                                      0, 0, 0, height, host, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                      GetModuleHandleW(nullptr), nullptr);
        if (child) {
            const auto font = SendMessageW(host, WM_GETFONT, 0, 0);
            const auto fallback = reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT));
            SendMessageW(child, WM_SETFONT, font ? font : fallback, FALSE);
        }
        return child;
    }

    bool Busy() const { return catalog.valid() || download.valid(); }

    void Localize() {
        SetWindowTextW(add_mirror_button, tr(L"BundleMirrorAddShort", L"Add").c_str());
        SetWindowTextW(edit_mirror_button, tr(L"EditSavedStyle", L"Edit").c_str());
        SetWindowTextW(remove_mirror_button, tr(L"BundleMirrorRemoveShort", L"Delete").c_str());
        SetWindowTextW(reset_mirror, tr(L"OnlineBundleResetMirror", L"Restore Default").c_str());
        InvalidateRect(source, nullptr, TRUE);
        const std::wstring labels[] = {
            tr(L"OnlineBundlePrevious", L"Previous"), tr(L"OnlineBundleNext", L"Next"),
            tr(L"OnlineBundleInstall", L"Install")
        };
        for (size_t i = 0; i < buttons.size(); ++i) SetWindowTextW(buttons[i], labels[i].c_str());
    }

    void Resize() {
        if (!host) return;
        RECT bounds{};
        GetClientRect(host, &bounds);
        const auto dc = GetDC(host);
        const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
        if (dc) ReleaseDC(host, dc);
        const auto px = [dpi](int size) { return MulDiv(size, dpi, 96); };
        const int button_h = px(23);
        const int status_h = px(17);
        const int y = std::max<LONG>(0, bounds.bottom - button_h - status_h - px(7));
        const int width = std::max<LONG>(0, bounds.right);
        const int button_w = std::min(px(83), width / 5);
        const int pad = px(4);
        const int action_w = std::min(px(66), width / 5);
        const int reset_w = std::min(px(104), width / 3);
        const int edit_w = std::max(0, width - 3 * action_w - reset_w - 4 * pad);
        const int list_y = button_h + pad;
        MoveWindow(source, 0, 0, edit_w, px(180), TRUE);
        MoveWindow(add_mirror_button, edit_w + pad, 0, action_w, button_h, TRUE);
        MoveWindow(edit_mirror_button, edit_w + action_w + 2 * pad, 0, action_w, button_h, TRUE);
        MoveWindow(remove_mirror_button, edit_w + 2 * action_w + 3 * pad, 0, action_w, button_h, TRUE);
        MoveWindow(reset_mirror, width - reset_w, 0, reset_w, button_h, TRUE);
        MoveWindow(list, 0, list_y, width, std::max(0, y - list_y), TRUE);
        MoveWindow(buttons[0], 0, y + pad, button_w, button_h, TRUE);
        MoveWindow(page_label, button_w, y + pad, button_w, button_h, TRUE);
        MoveWindow(buttons[1], button_w * 2, y + pad, button_w, button_h, TRUE);
        MoveWindow(buttons[2], width - button_w, y + pad, button_w, button_h, TRUE);
        MoveWindow(status_label, 0, y + pad + button_h, width, status_h, TRUE);
    }

    size_t PageCount() const { return (entries.size() + kPageSize - 1) / kPageSize; }

    void Status(const wchar_t* key, const wchar_t* fallback) {
        SetWindowTextW(status_label, tr(key, fallback).c_str());
    }

    void UpdateButtons() {
        EnableWindow(source, !Busy());
        EnableWindow(add_mirror_button, !Busy() && static_cast<bool>(store_mirror));
        EnableWindow(edit_mirror_button, !Busy() && !mirror.empty() && static_cast<bool>(store_mirror));
        EnableWindow(remove_mirror_button, !Busy() && !mirror.empty() && static_cast<bool>(remove_mirror));
        EnableWindow(reset_mirror, !Busy());
        const bool selection = SendMessageW(list, LB_GETCURSEL, 0, 0) != LB_ERR;
        EnableWindow(buttons[0], !Busy() && page > 0);
        EnableWindow(buttons[1], !Busy() && page + 1 < PageCount());
        EnableWindow(buttons[2], !Busy() && selection);
        EnableWindow(list, !Busy());
    }

    void ShowPage() {
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        const auto begin = page * kPageSize;
        for (size_t i = begin; i < std::min(begin + kPageSize, entries.size()); ++i)
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(entries[i].name.c_str()));
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        RedrawWindow(list, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
        const auto text = std::to_wstring(entries.empty() ? 0 : page + 1) + L" / " + std::to_wstring(PageCount());
        SetWindowTextW(page_label, text.c_str());
        UpdateButtons();
    }

    void SetActive(bool value) {
        active = value;
        if (!host || !active || !entries.empty() || Busy()) return;
        StartCatalog();
    }

    LRESULT FindMirror(const std::wstring& url) const {
        const auto count = SendMessageW(source, CB_GETCOUNT, 0, 0);
        for (LRESULT i = 0; i < count; ++i) {
            if (ReadMirror(i) == url) return i;
        }
        return CB_ERR;
    }

    std::wstring ReadMirror(LRESULT index) const {
        const auto length = SendMessageW(source, CB_GETLBTEXTLEN, index, 0);
        if (length == CB_ERR) return {};
        std::wstring url(static_cast<size_t>(length) + 1, L'\0');
        SendMessageW(source, CB_GETLBTEXT, index, reinterpret_cast<LPARAM>(url.data()));
        url.resize(static_cast<size_t>(length));
        return url;
    }

    HFONT ControlFont(HWND control) const {
        const auto font = reinterpret_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0));
        return font ? font : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    }

    void MeasureMirrorItem(MEASUREITEMSTRUCT& item) const {
        const auto dc = GetDC(host);
        if (!dc) return;
        const auto previous = SelectObject(dc, ControlFont(host));
        TEXTMETRICW metrics{};
        if (GetTextMetricsW(dc, &metrics))
            item.itemHeight = metrics.tmHeight + MulDiv(4, GetDeviceCaps(dc, LOGPIXELSY), 96);
        SelectObject(dc, previous);
        ReleaseDC(host, dc);
    }

    void DrawMirrorItem(const DRAWITEMSTRUCT& item) const {
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const int background = selected ? COLOR_HIGHLIGHT : COLOR_WINDOW;
        const int foreground = selected ? COLOR_HIGHLIGHTTEXT :
            ((item.itemState & ODS_DISABLED) ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT);

        FillRect(item.hDC, &item.rcItem, GetSysColorBrush(background));
        if (item.itemID == static_cast<UINT>(-1)) return;

        const auto text = MirrorLabel(ReadMirror(item.itemID));
        const auto saved = SaveDC(item.hDC);
        SelectObject(item.hDC, ControlFont(item.hwndItem));
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC, GetSysColor(foreground));
        RECT bounds = item.rcItem;
        bounds.left += MulDiv(3, GetDeviceCaps(item.hDC, LOGPIXELSX), 96);
        DrawTextW(item.hDC, text.c_str(), static_cast<int>(text.size()), &bounds,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT))
            DrawFocusRect(item.hDC, &item.rcItem);
        RestoreDC(item.hDC, saved);
    }

    void AddMirror(const std::wstring& url) {
        if (FindMirror(url) == CB_ERR)
            SendMessageW(source, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(url.c_str()));
    }

    TOOLINFOW MirrorTip() const {
        TOOLINFOW tip{sizeof(tip)};
        tip.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        tip.hwnd = host;
        tip.uId = reinterpret_cast<UINT_PTR>(source);
        return tip;
    }

    std::wstring MirrorLabel(const std::wstring& url) const {
        if (url == bundle_online::DefaultCatalogUrl()) return tr(L"BundleOfficialMirror", L"Official mirror");
        const auto profile = mirror_profiles.find(url);
        if (profile != mirror_profiles.end() && !profile->second.name.empty()) return profile->second.name;
        const auto separator = url.find(L"://");
        if (separator == std::wstring::npos) return url;
        const auto start = separator + 3;
        return url.substr(start, url.find(L'?', start) - start);
    }

    void ShowMirror() {
        const std::wstring url = mirror.empty() ? bundle_online::DefaultCatalogUrl() : mirror;
        const auto index = FindMirror(url);
        if (index == CB_ERR) SetWindowTextW(source, url.c_str());
        else SendMessageW(source, CB_SETCURSEL, index, 0);
        if (source_tip) {
            source_tip_text = url;
            auto tip = MirrorTip();
            tip.lpszText = source_tip_text.data();
            SendMessageW(source_tip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tip));
        }
    }

    void SelectMirror() {
        const auto index = SendMessageW(source, CB_GETCURSEL, 0, 0);
        if (index != CB_ERR) ChangeMirror(ReadMirror(index));
    }

    void OpenMirrorEditor(bool editing) {
        if (!active || Busy() || !store_mirror || (editing && mirror.empty())) return;
        const auto previous = editing ? mirror : std::wstring{};
        const auto found = mirror_profiles.find(previous);
        const auto initial = found == mirror_profiles.end() ? bundle_online::MirrorProfile{} : found->second;
        EditMirrorDialog(GetAncestor(host, GA_ROOT), tr,
            [this](const std::wstring& previous_url, const std::wstring& url,
                   const bundle_online::MirrorProfile& profile, const bundle_online::Credentials& credentials) {
                const auto old_credentials = bundle_online::ReadCredentials(url);
                if (!store_mirror(previous_url, url, profile, credentials)) return false;
                if (!previous_url.empty() && previous_url != url) {
                    const auto index = FindMirror(previous_url);
                    if (index != CB_ERR) SendMessageW(source, CB_DELETESTRING, index, 0);
                    mirror_profiles.erase(previous_url);
                }
                mirror_profiles[url] = profile;
                AddMirror(url);
                if (url != mirror || old_credentials.username != credentials.username ||
                    old_credentials.password != credentials.password) {
                    ReloadMirror(url);
                } else {
                    ShowMirror();
                    InvalidateRect(source, nullptr, TRUE);
                }
                return true;
            }, previous, initial);
    }

    void DeleteMirror() {
        if (!active || Busy() || mirror.empty() || !remove_mirror) return;
        const auto index = FindMirror(mirror);
        if (!remove_mirror(mirror)) {
            Status(L"OnlineBundleSaveMirrorFailed", L"Could not save the catalog URL.");
            return;
        }
        if (index != CB_ERR) SendMessageW(source, CB_DELETESTRING, index, 0);
        mirror_profiles.erase(mirror);
        ReloadMirror({});
    }

    void ConfirmResetMirror() {
        if (!active || Busy()) return;
        const auto title = tr(L"OnlineBundleResetMirror", L"Restore Default");
        const auto message = tr(L"OnlineBundleConfirmResetMirror",
            L"Switch to the official mirror? Your saved addresses will be kept.");
        if (MessageBoxW(GetAncestor(host, GA_ROOT), message.c_str(), title.c_str(),
                        MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES)
            ChangeMirror({});
    }

    void ChangeMirror(std::wstring url) {
        if (!active || Busy()) return;
        if (url == bundle_online::DefaultCatalogUrl()) url.clear();
        if (url != mirror && save_mirror && !save_mirror(url)) {
            Status(L"OnlineBundleSaveMirrorFailed", L"Could not save the catalog URL.");
            ShowMirror();
            return;
        }
        ReloadMirror(std::move(url));
    }

    void ReloadMirror(std::wstring url) {
        mirror = std::move(url);
        ShowMirror();
        entries.clear();
        page = 0;
        clear();
        ShowPage();
        StartCatalog();
    }

    void StartCatalog() {
        Status(L"OnlineBundleLoading", L"Loading catalog...");
        catalog = std::async(std::launch::async, bundle_online::LoadCatalog, mirror);
        SetTimer(host, kBrowserTimer, 50, nullptr);
        UpdateButtons();
    }

    void BeginDownload(bool for_install) {
        if (Busy()) return;
        const auto index = SendMessageW(list, LB_GETCURSEL, 0, 0);
        if (index == LB_ERR) return;
        const auto selected = page * kPageSize + static_cast<size_t>(index);
        if (selected >= entries.size()) return;
        const auto& entry = entries[selected];
        if (!cached.empty() && cached_hash == entry.hash) {
            const auto callback = action;
            const auto path = cached;
            callback(path, for_install);
            return;
        }
        pending = entry;
        install = for_install;
        Status(L"OnlineBundleDownloading", L"Downloading and verifying bundle...");
        download = std::async(std::launch::async, bundle_online::DownloadBundle, pending, mirror);
        SetTimer(host, kBrowserTimer, 50, nullptr);
        UpdateButtons();
    }

    bool Save(const std::string& bytes) {
        std::error_code error;
        if (directory.empty()) {
            GUID id{};
            wchar_t name[40]{};
            if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, static_cast<int>(std::size(name)))) return false;
            const auto temp = std::filesystem::temp_directory_path(error);
            if (error) return false;
            const auto candidate = temp / (std::wstring(L"aimp-lyric-") + name);
            if (!std::filesystem::create_directory(candidate, error) || error) return false;
            directory = candidate;
        }
        if (!cached.empty()) {
            std::filesystem::remove(cached, error);
            if (error) return false;
        }
        cached = directory / pending.filename;
        cached_hash.clear();
        std::ofstream file(cached, std::ios::binary | std::ios::trunc);
        file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        file.close();
        if (!file) return false;
        cached_hash = pending.hash;
        return true;
    }

    void Poll() {
        if (catalog.valid() && catalog.wait_for(0ms) == std::future_status::ready) {
            entries = catalog.get();
            ShowPage();
            if (entries.empty()) Status(L"OnlineBundleCatalogFailed", L"Could not read the catalog.");
            else SetWindowTextW(status_label, L"");
        }
        if (download.valid() && download.wait_for(0ms) == std::future_status::ready) {
            const auto result = download.get();
            if (result.empty() || !Save(result)) {
                Status(L"OnlineBundleDownloadFailed", L"Download or verification failed.");
                if (!install) SendMessageW(list, LB_SETCURSEL, -1, 0);
            } else {
                SetWindowTextW(status_label, L"");
                if (active) {
                    KillTimer(host, kBrowserTimer);
                    UpdateButtons();
                    const auto callback = action;
                    const auto path = cached;
                    callback(path, install);
                    return;
                }
            }
            UpdateButtons();
        }
        if (!Busy()) KillTimer(host, kBrowserTimer);
    }

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                       UINT_PTR subclass, DWORD_PTR context) {
        auto& state = *reinterpret_cast<State*>(context);
        if (message == WM_NCDESTROY) {
            KillTimer(window, kBrowserTimer);
            state.host = nullptr;
            RemoveWindowSubclass(window, WindowProc, subclass);
        } else if (message == WM_MEASUREITEM && wp == MirrorUrl && lp) {
            state.MeasureMirrorItem(*reinterpret_cast<MEASUREITEMSTRUCT*>(lp));
            return TRUE;
        } else if (message == WM_DRAWITEM && wp == MirrorUrl && lp) {
            state.DrawMirrorItem(*reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
            return TRUE;
        } else if (message == WM_CTLCOLORLISTBOX && reinterpret_cast<HWND>(lp) == state.list) {
            const auto dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
            SetBkColor(dc, GetSysColor(COLOR_WINDOW));
            SetBkMode(dc, OPAQUE);
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
        } else if (message == kRedrawMirrorList) {
            // The drop-down list is positioned and shown after CBN_DROPDOWN.
            COMBOBOXINFO combo{sizeof(combo)};
            if (SendMessageW(state.source, CB_GETDROPPEDSTATE, 0, 0) &&
                GetComboBoxInfo(state.source, &combo))
                RedrawWindow(combo.hwndList, nullptr, nullptr,
                             RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW);
            return 0;
        } else if (message == WM_SIZE) {
            state.Resize();
        } else if (message == WM_TIMER && wp == kBrowserTimer) {
            state.Poll();
            return 0;
        } else if (message == WM_COMMAND) {
            const auto id = LOWORD(wp);
            if (id == MirrorUrl && HIWORD(wp) == CBN_DROPDOWN) {
                PostMessageW(window, kRedrawMirrorList, 0, 0);
                return 0;
            }
            if (id == MirrorUrl && HIWORD(wp) == CBN_SELENDOK) {
                state.SelectMirror();
                return 0;
            }
            if (HIWORD(wp) == BN_CLICKED) {
                if (id == AddMirrorButton) { state.OpenMirrorEditor(false); return 0; }
                if (id == EditMirror) { state.OpenMirrorEditor(true); return 0; }
                if (id == RemoveMirror) { state.DeleteMirror(); return 0; }
                if (id == ResetMirror) { state.ConfirmResetMirror(); return 0; }
            }
            if ((id == BundleList && HIWORD(wp) == LBN_SELCHANGE) || id == Install) {
                state.UpdateButtons();
                state.BeginDownload(id == Install);
                return 0;
            } else if (!state.Busy() && ((id == PreviousPage && state.page > 0) ||
                                       (id == NextPage && state.page + 1 < state.PageCount()))) {
                if (id == PreviousPage) --state.page;
                else ++state.page;
                state.clear();
                state.ShowPage();
            }
        }
        return DefSubclassProc(window, message, wp, lp);
    }
};

OnlineBundleBrowser::OnlineBundleBrowser(HWND host, Translate tr, BundleAction action,
                                         std::function<void()> clear, std::wstring mirror, SaveMirror save,
                                         std::wstring mirrors, StoreMirror save_profile, SaveMirror remove,
                                         bundle_online::MirrorProfiles profiles)
    : m_state(std::make_unique<State>(host, std::move(tr), std::move(action), std::move(clear),
                                      std::move(mirror), std::move(save), mirrors, std::move(save_profile), std::move(remove), std::move(profiles))) {}

OnlineBundleBrowser::~OnlineBundleBrowser() = default;

void OnlineBundleBrowser::SetActive(bool active) { m_state->SetActive(active); }
void OnlineBundleBrowser::Localize() { m_state->Localize(); }

std::optional<bundle_online::Entry> OnlineBundleBrowser::SelectedEntry() const {
    const auto row = SendMessageW(m_state->list, LB_GETCURSEL, 0, 0);
    if (row == LB_ERR) return std::nullopt;
    const auto index = m_state->page * kPageSize + static_cast<size_t>(row);
    if (index >= m_state->entries.size()) return std::nullopt;
    return m_state->entries[index];
}
