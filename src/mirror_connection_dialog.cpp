#include "mirror_connection_dialog.h"

#include <algorithm>
#include <chrono>
#include <future>

namespace {
enum { Kind = 100, Address, User, Password, Test, Status, Name };
constexpr UINT_PTR kTestTimer = 1;

struct ConnectionDialog {
    const MirrorTranslate& tr;
    const StoreMirror& save;
    const std::wstring& previous_url;
    const bundle_online::MirrorProfile& initial;
    HWND hwnd = nullptr;
    std::future<bundle_online::ConnectionTest> pending;
    std::wstring verified_url;
    bundle_online::Credentials credentials;
    bundle_online::Credentials initial_credentials;

    HWND Add(const wchar_t* klass, const std::wstring& text, DWORD style, int id,
             int x, int y, int w, int h) const {
        RECT rc{x, y, x + w, y + h};
        MapDialogRect(hwnd, &rc);
        const auto control = CreateWindowExW(0, klass, text.c_str(), WS_CHILD | WS_VISIBLE | style,
            rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        return control;
    }

    HWND Control(int id) const { return GetDlgItem(hwnd, id); }

    void Init() {
        const bool editing = !previous_url.empty();
        if (editing) initial_credentials = bundle_online::ReadCredentials(previous_url);
        SetWindowTextW(hwnd, (editing ? tr(L"MirrorEdit", L"Edit Address") : tr(L"MirrorAdd", L"Add Address")).c_str());
        constexpr int label_x = 8;
        constexpr int field_x = 76;
        constexpr int field_width = 198;
        constexpr int field_height = 12;
        constexpr int first_row = 8;
        constexpr int row_step = 17;
        constexpr DWORD edit_style = WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL;
        const auto field_label = [&](const wchar_t* key, const wchar_t* fallback, int y) {
            Add(L"STATIC", tr(key, fallback), SS_CENTERIMAGE | SS_NOPREFIX, -1,
                label_x, y, field_x - label_x - 6, field_height);
        };
        field_label(L"MirrorName", L"Display name", first_row);
        Add(L"EDIT", initial.name, edit_style, Name, field_x, first_row, field_width, field_height);
        SendDlgItemMessageW(hwnd, Name, EM_SETLIMITTEXT, 80, 0);

        const auto kind_y = first_row + row_step;
        field_label(L"MirrorType", L"Connection type", kind_y);
        const auto kind = Add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, Kind,
                              field_x, kind_y, field_width, 65);
        for (const auto& type : {tr(L"MirrorPublic", L"HTTP / HTTPS"), std::wstring(L"WebDAV")})
            SendMessageW(kind, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(type.c_str()));
        SendMessageW(kind, CB_SETCURSEL, initial.webdav || !initial_credentials.username.empty(), 0);

        const auto address_y = first_row + 2 * row_step;
        field_label(L"OnlineBundleMirrorUrl", L"Catalog URL", address_y);
        Add(L"EDIT", editing ? previous_url : L"https://", edit_style,
            Address, field_x, address_y, field_width, field_height);
        const auto user_y = first_row + 3 * row_step;
        field_label(L"MirrorUsername", L"Username", user_y);
        Add(L"EDIT", initial_credentials.username, edit_style,
            User, field_x, user_y, field_width, field_height);
        const auto password_y = first_row + 4 * row_step;
        field_label(L"MirrorPassword", L"Password", password_y);
        Add(L"EDIT", initial_credentials.password, edit_style | ES_PASSWORD,
            Password, field_x, password_y, field_width, field_height);
        SendDlgItemMessageW(hwnd, Address, EM_SETLIMITTEXT, 2048, 0);
        SendDlgItemMessageW(hwnd, User, EM_SETLIMITTEXT, 256, 0);
        SendDlgItemMessageW(hwnd, Password, EM_SETLIMITTEXT, 512, 0);
        MatchFieldHeights(kind, field_height);

        Add(L"STATIC", L"", SS_NOPREFIX, Status, label_x, 94, 266, 23);
        Add(L"BUTTON", tr(L"MirrorTest", L"Test Connection"), WS_TABSTOP | BS_DEFPUSHBUTTON,
            Test, label_x, 124, 79, 14);
        Add(L"BUTTON", editing ? tr(L"MirrorSave", L"Save Changes") : tr(L"MirrorAdd", L"Add Address"),
            WS_TABSTOP, IDOK, 142, 124, 69, 14);
        Add(L"BUTTON", tr(L"SectionCancel", L"Cancel"), WS_TABSTOP, IDCANCEL, 217, 124, 57, 14);
        if (editing) {
            verified_url = previous_url;
            credentials = initial_credentials;
            StatusText(L"MirrorEditHint", L"Changing the address or credentials requires another connection test.");
        } else {
            StatusText(L"MirrorTestHint", L"Enter a catalog or directory URL and test the connection.");
        }
        UpdateButtons();
    }

    void MatchFieldHeights(HWND combo, int height_dlu) const {
        RECT target{0, 0, 0, height_dlu};
        MapDialogRect(hwnd, &target);
        RECT closed{};
        GetWindowRect(combo, &closed);
        const auto selection = SendMessageW(combo, CB_GETITEMHEIGHT, static_cast<WPARAM>(-1), 0);
        if (selection != CB_ERR) {
            const int chrome = static_cast<int>(closed.bottom - closed.top - selection);
            const int fitted = (std::max)(static_cast<int>(selection), static_cast<int>(target.bottom) - chrome);
            SendMessageW(combo, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), fitted);
            GetWindowRect(combo, &closed);
        }
        const auto height = closed.bottom > closed.top ? closed.bottom - closed.top : target.bottom;
        for (const int id : {Name, Address, User, Password}) {
            const auto edit = Control(id);
            RECT bounds{};
            if (GetWindowRect(edit, &bounds))
                SetWindowPos(edit, nullptr, 0, 0, bounds.right - bounds.left, height,
                             SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    void StatusText(const wchar_t* key, const wchar_t* fallback) const {
        SetWindowTextW(Control(Status), tr(key, fallback).c_str());
    }

    bool UseWebDav() const { return SendMessageW(Control(Kind), CB_GETCURSEL, 0, 0) == 1; }

    void UpdateButtons() const {
        const bool idle = !pending.valid();
        EnableWindow(Control(Kind), idle);
        EnableWindow(Control(Address), idle);
        EnableWindow(Control(Name), idle);
        EnableWindow(Control(User), idle && UseWebDav());
        EnableWindow(Control(Password), idle && UseWebDav());
        EnableWindow(Control(Test), idle);
        EnableWindow(Control(IDOK), idle && !verified_url.empty());
        EnableWindow(Control(IDCANCEL), idle);
    }

    std::wstring Read(int id) const {
        const auto control = Control(id);
        const int length = GetWindowTextLengthW(control);
        std::wstring text(static_cast<size_t>(length) + 1, L'\0');
        text.resize(GetWindowTextW(control, text.data(), length + 1));
        return text;
    }

    void BeginTest() {
        if (pending.valid()) return;
        verified_url.clear();
        auto address = Read(Address);
        const auto first = address.find_first_not_of(L" \t\r\n");
        if (first == std::wstring::npos) address.clear();
        else address = address.substr(first, address.find_last_not_of(L" \t\r\n") - first + 1);
        if (UseWebDav() && (address.size() < 8 ||
            CompareStringOrdinal(address.data(), 8, L"https://", 8, TRUE) != CSTR_EQUAL)) {
            StatusText(L"MirrorWebDavHttps", L"Enter an HTTPS address for WebDAV.");
            UpdateButtons();
            return;
        }
        credentials = UseWebDav() ? bundle_online::Credentials{Read(User), Read(Password)} :
                                   bundle_online::Credentials{};
        if (credentials.username.empty() && !credentials.password.empty()) {
            StatusText(L"MirrorUsernameRequired", L"Enter a username to use a password.");
            UpdateButtons();
            return;
        }
        if (!SetTimer(hwnd, kTestTimer, 50, nullptr)) {
            StatusText(L"MirrorTestNetwork", L"Could not test the connection.");
            UpdateButtons();
            return;
        }
        pending = std::async(std::launch::async, bundle_online::TestConnection, address, credentials);
        StatusText(L"MirrorTesting", L"Testing connection...");
        UpdateButtons();
    }

    void Poll() {
        using namespace std::chrono_literals;
        if (!pending.valid() || pending.wait_for(0ms) != std::future_status::ready) return;
        KillTimer(hwnd, kTestTimer);
        auto result = pending.get();
        using Result = bundle_online::ConnectionStatus;
        switch (result.status) {
        case Result::Ready:
            verified_url = std::move(result.url);
            SetWindowTextW(Control(Status), (tr(L"MirrorTestReady", L"Connected. Catalog URL: ") + verified_url).c_str());
            break;
        case Result::InvalidAddress:
            StatusText(L"OnlineBundleInvalidMirror", L"Enter a valid HTTP or HTTPS catalog URL.");
            break;
        case Result::Authentication:
            StatusText(L"MirrorTestAuth", L"Access denied. Check the WebDAV username, password and permissions.");
            break;
        case Result::InvalidCatalog:
            StatusText(L"MirrorTestCatalog", L"The server responded, but the catalog is invalid or empty.");
            break;
        case Result::Network:
            StatusText(L"MirrorTestNetwork", L"Could not reach the catalog. Check the URL, HTTP status and certificate for HTTPS.");
            break;
        }
        UpdateButtons();
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
        if (message == WM_INITDIALOG) {
            auto* state = reinterpret_cast<ConnectionDialog*>(lp);
            SetWindowLongPtrW(hwnd, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
            state->hwnd = hwnd;
            state->Init();
            return TRUE;
        }
        auto* state = reinterpret_cast<ConnectionDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!state) return FALSE;
        if (message == WM_TIMER && wp == kTestTimer) {
            state->Poll();
            return TRUE;
        }
        if (message == WM_CLOSE && state->pending.valid()) return TRUE;
        if (message != WM_COMMAND) return FALSE;
        const auto id = LOWORD(wp);
        const auto notification = HIWORD(wp);
        if (id == IDCANCEL && !state->pending.valid()) {
            EndDialog(hwnd, IDCANCEL);
        } else if (id == Test) {
            state->BeginTest();
        } else if (id == IDOK && !state->pending.valid() && !state->verified_url.empty()) {
            auto name = state->Read(Name);
            const auto first = name.find_first_not_of(L" \t");
            if (first == std::wstring::npos) name.clear();
            else name = name.substr(first, name.find_last_not_of(L" \t") - first + 1);
            const bundle_online::MirrorProfile profile{std::move(name), state->UseWebDav()};
            if (state->save(state->previous_url, state->verified_url, profile, state->credentials))
                EndDialog(hwnd, IDOK);
            else
                state->StatusText(L"OnlineBundleSaveMirrorFailed", L"Could not save the catalog URL.");
        } else if ((id == Kind && notification == CBN_SELCHANGE) ||
            ((id == Address || id == User || id == Password) && notification == EN_CHANGE)) {
            state->verified_url.clear();
            state->StatusText(L"MirrorTestHint", L"Enter a catalog or directory URL and test the connection.");
            state->UpdateButtons();
        }
        return TRUE;
    }
};
}

void EditMirrorDialog(HWND owner, const MirrorTranslate& translate, const StoreMirror& save,
                      const std::wstring& previous_url, const bundle_online::MirrorProfile& initial) {
    struct alignas(DWORD) {
        DLGTEMPLATE dialog;
        WORD menu, window_class, title;
    } layout{};
    layout.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_CENTER | DS_MODALFRAME;
    layout.dialog.cx = 282;
    layout.dialog.cy = 146;
    ConnectionDialog dialog{translate, save, previous_url, initial};
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &layout.dialog, owner,
                            ConnectionDialog::Proc, reinterpret_cast<LPARAM>(&dialog));
}
