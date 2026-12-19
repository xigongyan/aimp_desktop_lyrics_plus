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
enum ControlId { BundleList = 300, PreviousPage, NextPage, Install = 304, ApplyMirror, ResetMirror, MirrorUrl };
using namespace std::chrono_literals;
}

struct OnlineBundleBrowser::State {
    HWND host;
    Translate tr;
    BundleAction action;
    std::function<void()> clear;
    std::wstring mirror;
    SaveMirror save_mirror;
    HWND source = nullptr;
    HWND apply_mirror = nullptr;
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
          std::wstring mirror_url, SaveMirror save, const std::wstring& mirrors)
        : host(parent), tr(std::move(translate)), action(std::move(callback)), clear(std::move(clear_callback)),
          mirror(std::move(mirror_url)), save_mirror(std::move(save)) {
        if (!host) return;
        if (!SetWindowSubclass(host, WindowProc, kBrowserSubclass, reinterpret_cast<DWORD_PTR>(this))) {
            host = nullptr;
            return;
        }
        source = Add(L"COMBOBOX", MirrorUrl, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL);
        SendMessageW(source, CB_LIMITTEXT, 2048, 0);
        AddMirror(bundle_online::DefaultCatalogUrl());
        std::wistringstream saved(mirrors);
        for (std::wstring url; saved >> url;)
            if (bundle_online::IsCatalogUrl(url)) AddMirror(url);
        if (!mirror.empty()) AddMirror(mirror);
        ShowMirror();
        apply_mirror = Add(L"BUTTON", ApplyMirror, WS_TABSTOP | BS_PUSHBUTTON);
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
        if (host) {
            KillTimer(host, kBrowserTimer);
            RemoveWindowSubclass(host, WindowProc, kBrowserSubclass);
        }
        std::error_code error;
        if (!cached.empty()) std::filesystem::remove(cached, error);
        if (!directory.empty()) std::filesystem::remove(directory, error);
    }

    HWND Add(const wchar_t* type, int id, DWORD style, DWORD ex = 0) {
        HWND child = CreateWindowExW(ex, type, L"", WS_CHILD | WS_VISIBLE | style,
                                      0, 0, 0, 0, host, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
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
        SetWindowTextW(apply_mirror, tr(L"OnlineBundleApplyMirror", L"Apply").c_str());
        SetWindowTextW(reset_mirror, tr(L"OnlineBundleResetMirror", L"Restore Default").c_str());
        const auto cue = tr(L"OnlineBundleMirrorUrl", L"Catalog URL");
        SendMessageW(source, CB_SETCUEBANNER, 0, reinterpret_cast<LPARAM>(cue.c_str()));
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
        const int width = std::max<LONG>(0, bounds.right - px(12));
        const int button_w = std::min(px(83), width / 5);
        const int pad = px(4);
        const int apply_w = std::min(px(58), width / 5);
        const int reset_w = std::min(px(104), width / 3);
        const int edit_w = std::max(0, width - apply_w - reset_w - 2 * pad);
        const int list_y = button_h + pad;
        MoveWindow(source, px(6), 0, edit_w, px(180), TRUE);
        MoveWindow(apply_mirror, px(6) + edit_w + pad, 0, apply_w, button_h, TRUE);
        MoveWindow(reset_mirror, px(6) + edit_w + apply_w + 2 * pad, 0, reset_w, button_h, TRUE);
        MoveWindow(list, px(6), list_y, width, std::max(0, y - list_y), TRUE);
        MoveWindow(buttons[0], px(6), y + pad, button_w, button_h, TRUE);
        MoveWindow(page_label, px(6) + button_w, y + pad, button_w, button_h, TRUE);
        MoveWindow(buttons[1], px(6) + button_w * 2, y + pad, button_w, button_h, TRUE);
        MoveWindow(buttons[2], px(6) + button_w * 3 + pad, y + pad, button_w, button_h, TRUE);
        MoveWindow(status_label, px(6), y + pad + button_h, width, status_h, TRUE);
    }

    size_t PageCount() const { return (entries.size() + kPageSize - 1) / kPageSize; }

    void Status(const wchar_t* key, const wchar_t* fallback) {
        SetWindowTextW(status_label, tr(key, fallback).c_str());
    }

    void UpdateButtons() {
        EnableWindow(source, !Busy());
        EnableWindow(apply_mirror, !Busy());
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

    void AddMirror(const std::wstring& url) {
        if (FindMirror(url) == CB_ERR)
            SendMessageW(source, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(url.c_str()));
    }

    void ShowMirror() {
        const std::wstring url = mirror.empty() ? bundle_online::DefaultCatalogUrl() : mirror;
        const auto index = FindMirror(url);
        if (index == CB_ERR) SetWindowTextW(source, url.c_str());
        else SendMessageW(source, CB_SETCURSEL, index, 0);
    }

    void ChangeMirror(bool restore, bool from_list = false) {
        if (!active || Busy()) return;
        std::wstring url;
        if (from_list) {
            const auto index = SendMessageW(source, CB_GETCURSEL, 0, 0);
            if (index == CB_ERR) return;
            url = ReadMirror(index);
        } else if (!restore) {
            const int len = GetWindowTextLengthW(source);
            url.resize(static_cast<size_t>(len) + 1);
            url.resize(GetWindowTextW(source, url.data(), len + 1));
            const auto first = url.find_first_not_of(L" \r\n\t");
            if (first == std::wstring::npos) url.clear();
            else url = url.substr(first, url.find_last_not_of(L" \r\n\t") - first + 1);
        }
        if (url == bundle_online::DefaultCatalogUrl()) url.clear();
        if (!url.empty() && !bundle_online::IsCatalogUrl(url)) {
            Status(L"OnlineBundleInvalidMirror", L"Enter a valid HTTPS catalog URL.");
            return;
        }
        if (url != mirror && save_mirror && !save_mirror(url)) {
            Status(L"OnlineBundleSaveMirrorFailed", L"Could not save the catalog URL.");
            if (from_list) ShowMirror();
            return;
        }
        mirror = std::move(url);
        if (!mirror.empty()) AddMirror(mirror);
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
        download = std::async(std::launch::async, bundle_online::DownloadBundle, pending);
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
        } else if (message == WM_CTLCOLORLISTBOX && reinterpret_cast<HWND>(lp) == state.list) {
            const auto dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
            SetBkColor(dc, GetSysColor(COLOR_WINDOW));
            SetBkMode(dc, OPAQUE);
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
        } else if (message == WM_SIZE) {
            state.Resize();
        } else if (message == WM_TIMER && wp == kBrowserTimer) {
            state.Poll();
            return 0;
        } else if (message == WM_COMMAND) {
            const auto id = LOWORD(wp);
            if (id == MirrorUrl && HIWORD(wp) == CBN_SELENDOK) {
                state.ChangeMirror(false, true);
                return 0;
            }
            if ((id == ApplyMirror || id == ResetMirror) && HIWORD(wp) == BN_CLICKED) {
                state.ChangeMirror(id == ResetMirror);
                return 0;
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
                                         std::wstring mirrors)
    : m_state(std::make_unique<State>(host, std::move(tr), std::move(action), std::move(clear),
                                      std::move(mirror), std::move(save), mirrors)) {}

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
