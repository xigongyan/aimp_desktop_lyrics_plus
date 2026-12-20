#define NOMINMAX
#include "font_dialog.h"

#include <algorithm>
#include <string_view>
#include <tuple>
#include <vector>

namespace {

enum ControlId { SearchId = 101, FamilyListId, PreviewId, StyleListId, SearchFrameId };
constexpr int kWidth = 408;
constexpr int kHeight = 410;
constexpr int kMargin = 14;
constexpr int kContentWidth = kWidth - 2 * kMargin;
constexpr int kFooterTop = 369;
constexpr int kFooterHeight = 26;
constexpr int kFontRowHeight = 30;

struct FontStyle {
    LONG weight;
    bool italic;
    std::wstring label;
};

bool SameName(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()),
        b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

int CALLBACK CollectFamilies(const LOGFONTW* font, const TEXTMETRICW*, DWORD, LPARAM data) {
    if (font->lfFaceName[0] && font->lfFaceName[0] != L'@')
        reinterpret_cast<std::vector<std::wstring>*>(data)->emplace_back(font->lfFaceName);
    return 1;
}

int CALLBACK CollectStyles(const LOGFONTW* font, const TEXTMETRICW*, DWORD, LPARAM data) {
    auto& styles = *reinterpret_cast<std::vector<FontStyle>*>(data);
    const bool italic = font->lfItalic != FALSE;
    auto existing = std::find_if(styles.begin(), styles.end(), [&](const FontStyle& style) {
        return style.weight == font->lfWeight && style.italic == italic;
    });
    if (existing == styles.end()) {
        const auto* details = reinterpret_cast<const ENUMLOGFONTEXW*>(font);
        styles.push_back({font->lfWeight, italic, details->elfStyle});
    }
    return 1;
}

HFONT MakeFont(const std::wstring& name, int height, LONG weight, bool italic) {
    LOGFONTW font = {};
    wcsncpy_s(font.lfFaceName, name.c_str(), _TRUNCATE);
    font.lfHeight = -height;
    font.lfWeight = weight;
    font.lfItalic = italic;
    font.lfCharSet = DEFAULT_CHARSET;
    font.lfQuality = ANTIALIASED_QUALITY;
    return CreateFontIndirectW(&font);
}

class FontDialog {
public:
    FontDialog(FontChoice& choice, int preview_size, const FontDialogText& text)
        : choice(choice), text(text), preview_size(std::clamp(preview_size, 18, 42)) {}

    ~FontDialog() {
        if (ui_font) DeleteObject(ui_font);
    }

    static INT_PTR CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<FontDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<FontDialog*>(lp);
            SetWindowLongPtrW(hwnd, DWLP_USER, lp);
            self->dialog = hwnd;
            self->Init();
            return FALSE;
        }
        if (!self) return FALSE;
        switch (msg) {
        case WM_MEASUREITEM:
            if (wp == FamilyListId) {
                reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight = self->Scale(kFontRowHeight);
                return TRUE;
            }
            break;
        case WM_DRAWITEM:
            if (wp == FamilyListId || wp == PreviewId) {
                self->Draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));
                return TRUE;
            }
            break;
        case WM_COMMAND:
            return self->OnCommand(LOWORD(wp), HIWORD(wp));
        case WM_CLOSE:
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        case WM_CTLCOLORSTATIC:
            if (reinterpret_cast<HWND>(lp) != self->search_frame) break;
            [[fallthrough]];
        case WM_CTLCOLORDLG:
            return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_WINDOW));
        }
        return FALSE;
    }

private:
    int Scale(int dip) const { return MulDiv(dip, dpi, 96); }

    HWND AddControl(DWORD ex_style, const wchar_t* cls, const wchar_t* caption,
                    DWORD style, int id, int x, int y, int width, int height) {
        HWND control = CreateWindowExW(ex_style, cls, caption, WS_CHILD | WS_VISIBLE | style,
            Scale(x), Scale(y), Scale(width), Scale(height), dialog,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (control && ui_font) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(ui_font), FALSE);
        return control;
    }

    void CreateSearchField() {
        constexpr int top = 12;
        constexpr int height = 27;
        constexpr int padding = 7;
        // The native single-line edit draws at its own top inset. Center the
        // edit inside a separate frame so selection and IME remain native.
        search_frame = AddControl(0, L"STATIC", L"", WS_BORDER | SS_NOTIFY | WS_CLIPSIBLINGS,
                                  SearchFrameId, kMargin, top, kContentWidth, height);
        search = AddControl(0, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP | WS_CLIPSIBLINGS,
                            SearchId, kMargin + padding, top, kContentWidth - 2 * padding, height);
        int edit_height = Scale(18);
        if (HDC dc = GetDC(search)) {
            const auto previous = ui_font ? SelectObject(dc, ui_font) : nullptr;
            TEXTMETRICW text_metrics{};
            if (GetTextMetricsW(dc, &text_metrics)) edit_height = text_metrics.tmHeight + Scale(2);
            if (previous) SelectObject(dc, previous);
            ReleaseDC(search, dc);
        }
        edit_height = std::min(edit_height, Scale(height) - 2);
        SetWindowPos(search, HWND_TOP, Scale(kMargin + padding), Scale(top) + (Scale(height) - edit_height) / 2,
                     Scale(kContentWidth - 2 * padding), edit_height, SWP_NOACTIVATE);
    }

    void CreateFooter() {
        constexpr int gap = 12;
        constexpr int button_width = 102;
        constexpr int style_width = kContentWidth - 2 * (button_width + gap);
        style_list = AddControl(0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                                StyleListId, kMargin, kFooterTop, style_width, 220);

        RECT closed{};
        GetWindowRect(style_list, &closed);
        const auto item_height = SendMessageW(style_list, CB_GETITEMHEIGHT, static_cast<WPARAM>(-1), 0);
        if (item_height != CB_ERR) {
            const int chrome = (std::max)(0, static_cast<int>(closed.bottom - closed.top - item_height));
            const int desired_item_height = (std::max)(static_cast<int>(item_height), Scale(kFooterHeight) - chrome);
            SendMessageW(style_list, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), desired_item_height);
            GetWindowRect(style_list, &closed);
        }
        const int height = closed.bottom > closed.top
            ? static_cast<int>(closed.bottom - closed.top) : Scale(kFooterHeight);
        const auto add_button = [&](int id, const wchar_t* label, DWORD style, int x) {
            HWND button = AddControl(0, L"BUTTON", label, WS_TABSTOP | style,
                                     id, x, kFooterTop, button_width, kFooterHeight);
            SetWindowPos(button, nullptr, 0, 0, Scale(button_width), height,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            return button;
        };
        accept = add_button(IDOK, text.accept.c_str(), BS_DEFPUSHBUTTON, kMargin + style_width + gap);
        add_button(IDCANCEL, text.cancel.c_str(), BS_PUSHBUTTON, kWidth - kMargin - button_width);
    }

    void Init() {
        HWND owner = GetWindow(dialog, GW_OWNER);
        HDC dc = GetDC(owner);
        if (dc) {
            dpi = GetDeviceCaps(dc, LOGPIXELSX);
            LOGFONTW filter = {};
            filter.lfCharSet = DEFAULT_CHARSET;
            EnumFontFamiliesExW(dc, &filter, CollectFamilies, reinterpret_cast<LPARAM>(&families), 0);
            ReleaseDC(owner, dc);
        }
        using GetDpiForWindowProc = UINT(WINAPI*)(HWND);
        const auto get_window_dpi = reinterpret_cast<GetDpiForWindowProc>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
        if (get_window_dpi && owner) {
            const UINT owner_dpi = get_window_dpi(owner);
            if (owner_dpi) dpi = static_cast<int>(owner_dpi);
        }
        std::sort(families.begin(), families.end(), [](const auto& a, const auto& b) {
            return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
        });
        families.erase(std::unique(families.begin(), families.end(), SameName), families.end());

        SetWindowTextW(dialog, text.title.c_str());
        RECT outer = {}, client = {}, anchor = {};
        GetWindowRect(dialog, &outer);
        GetClientRect(dialog, &client);
        if (!owner || !GetWindowRect(owner, &anchor)) anchor = outer;
        MONITORINFO monitor = {sizeof(monitor)};
        if (!GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor))
            monitor.rcWork = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        const int frame_width = outer.right - outer.left - client.right;
        const int frame_height = outer.bottom - outer.top - client.bottom;
        const int work_width = monitor.rcWork.right - monitor.rcWork.left;
        const int work_height = monitor.rcWork.bottom - monitor.rcWork.top;
        dpi = (std::max)(1, (std::min)({dpi, (work_width - frame_width) * 96 / kWidth,
                                      (work_height - frame_height) * 96 / kHeight}));
        const int width = Scale(kWidth) + frame_width;
        const int height = Scale(kHeight) + frame_height;
        const int x = std::clamp(static_cast<int>((anchor.left + anchor.right - width) / 2),
            static_cast<int>(monitor.rcWork.left),
            (std::max)(static_cast<int>(monitor.rcWork.left), static_cast<int>(monitor.rcWork.right) - width));
        const int y = std::clamp(static_cast<int>((anchor.top + anchor.bottom - height) / 2),
            static_cast<int>(monitor.rcWork.top),
            (std::max)(static_cast<int>(monitor.rcWork.top), static_cast<int>(monitor.rcWork.bottom) - height));
        SetWindowPos(dialog, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);

        ui_font = MakeFont(L"Segoe UI", Scale(14), FW_NORMAL, false);
        CreateSearchField();
        family_list = AddControl(0, L"LISTBOX", L"", WS_BORDER | WS_VSCROLL | WS_TABSTOP |
            LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
            FamilyListId, kMargin, 51, kContentWidth, 241);
        preview = AddControl(0, L"STATIC", L"", WS_BORDER | SS_OWNERDRAW,
                             PreviewId, kMargin, 305, kContentWidth, 52);
        CreateFooter();
        SendMessageW(dialog, DM_SETDEFID, IDOK, 0);
        SendMessageW(search, EM_SETLIMITTEXT, LF_FACESIZE - 1, 0);

        FilterFamilies(L"", choice.name);
        SetSearchFromSelection();
        SetFocus(search);
        SendMessageW(search, EM_SETSEL, 0, -1);
    }

    void FilterFamilies(std::wstring_view query, std::wstring_view preferred) {
        SendMessageW(family_list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(family_list, LB_RESETCONTENT, 0, 0);
        int selected = 0;
        for (const auto& name : families) {
            if (!query.empty() && FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,
                    FIND_FROMSTART | NORM_IGNORECASE, name.c_str(), -1,
                    query.data(), static_cast<int>(query.size()), nullptr, nullptr, nullptr, 0) < 0)
                continue;
            const LRESULT row = SendMessageW(family_list, LB_ADDSTRING, 0,
                                              reinterpret_cast<LPARAM>(name.c_str()));
            if (row < 0) continue;
            if (SameName(name, preferred)) selected = static_cast<int>(row);
        }
        SendMessageW(family_list, LB_SETCURSEL, selected, 0);
        SendMessageW(family_list, LB_SETTOPINDEX, (std::max)(0, selected - 4), 0);
        SendMessageW(family_list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(family_list, nullptr, TRUE);
        SelectFamily();
    }

    void SetSearchFromSelection() {
        updating_search = true;
        SetWindowTextW(search, family.c_str());
        updating_search = false;
    }

    std::wstring StyleLabel(const FontStyle& style) const {
        if (style.weight == FW_NORMAL) {
            if (style.italic && (style.label.empty() || SameName(style.label, L"Italic")))
                return text.italic;
            if (!style.italic && (style.label.empty() || SameName(style.label, L"Regular")))
                return text.regular;
        } else if (style.weight == FW_BOLD) {
            if (style.italic && (style.label.empty() || SameName(style.label, L"Bold Italic")))
                return text.bold_italic;
            if (!style.italic && (style.label.empty() || SameName(style.label, L"Bold")))
                return text.bold;
        }
        if (!style.label.empty()) return style.label;
        return std::to_wstring(style.weight) + (style.italic ? L" " + text.italic : L"");
    }

    void SelectFamily() {
        wchar_t name[LF_FACESIZE] = {};
        const auto row = SendMessageW(family_list, LB_GETCURSEL, 0, 0);
        if (row != LB_ERR)
            SendMessageW(family_list, LB_GETTEXT, row, reinterpret_cast<LPARAM>(name));
        if (family == name && !styles.empty()) return;
        family = name;
        styles.clear();
        SendMessageW(style_list, CB_RESETCONTENT, 0, 0);
        if (!family.empty()) {
            LOGFONTW filter = {};
            filter.lfCharSet = DEFAULT_CHARSET;
            wcscpy_s(filter.lfFaceName, family.c_str());
            HDC dc = GetDC(dialog);
            if (dc) {
                EnumFontFamiliesExW(dc, &filter, CollectStyles, reinterpret_cast<LPARAM>(&styles), 0);
                ReleaseDC(dialog, dc);
            }
            // Like the system picker, offer synthetic bold and italic when a
            // family only ships a regular face.
            for (LONG weight : {FW_NORMAL, FW_BOLD}) {
                for (bool italic : {false, true}) {
                    if (std::none_of(styles.begin(), styles.end(), [&](const FontStyle& style) {
                            return style.weight == weight && style.italic == italic;
                        }))
                        styles.push_back({weight, italic, {}});
                }
            }
            std::sort(styles.begin(), styles.end(), [](const auto& a, const auto& b) {
                return std::tie(a.weight, a.italic) < std::tie(b.weight, b.italic);
            });
            const bool same_family = SameName(family, choice.name);
            const LONG weight = same_family ? static_cast<LONG>(choice.weight) : FW_NORMAL;
            const bool italic = same_family && choice.style != DWRITE_FONT_STYLE_NORMAL;
            int selected = 0;
            for (int i = 0; i < static_cast<int>(styles.size()); ++i) {
                const auto& style = styles[i];
                const auto label = StyleLabel(style);
                SendMessageW(style_list, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
                if (style.weight == weight && style.italic == italic) selected = i;
            }
            SendMessageW(style_list, CB_SETCURSEL, selected, 0);
        }
        EnableWindow(accept, !family.empty());
        EnableWindow(style_list, !family.empty());
        InvalidateRect(preview, nullptr, FALSE);
    }

    bool OnCommand(int id, int code) {
        if (id == IDCANCEL) {
            EndDialog(dialog, IDCANCEL);
        } else if (id == SearchFrameId && code == STN_CLICKED) {
            SetFocus(search);
        } else if (id == SearchId && code == EN_CHANGE && !updating_search) {
            wchar_t query[LF_FACESIZE] = {};
            GetWindowTextW(search, query, LF_FACESIZE);
            FilterFamilies(query, query);
        } else if (id == FamilyListId && (code == LBN_SELCHANGE || code == LBN_DBLCLK)) {
            SelectFamily();
            SetSearchFromSelection();
            if (code == LBN_DBLCLK) return OnCommand(IDOK, BN_CLICKED);
        } else if (id == StyleListId && code == CBN_SELCHANGE) {
            InvalidateRect(preview, nullptr, FALSE);
        } else if (id == IDOK) {
            const auto row = SendMessageW(style_list, CB_GETCURSEL, 0, 0);
            if (row >= 0 && static_cast<size_t>(row) < styles.size()) {
                const auto& style = styles[row];
                choice = {family, static_cast<DWRITE_FONT_WEIGHT>(style.weight),
                    style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                    StyleLabel(style)};
                EndDialog(dialog, IDOK);
            }
        } else {
            return false;
        }
        return true;
    }

    void Draw(const DRAWITEMSTRUCT& item) const {
        if (item.CtlID == PreviewId) {
            FillRect(item.hDC, &item.rcItem, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            const auto index = SendMessageW(style_list, CB_GETCURSEL, 0, 0);
            if (index >= 0 && static_cast<size_t>(index) < styles.size()) {
                const auto& style = styles[index];
                DrawTextSample(item, text.preview, MakeFont(family, Scale(preview_size), style.weight,
                    style.italic), RGB(255, 255, 255), DT_CENTER);
            }
        } else if (item.itemID != static_cast<UINT>(-1)) {
            const bool selected = (item.itemState & ODS_SELECTED) != 0;
            HBRUSH brush = GetSysColorBrush(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW);
            if (!selected && item.itemID % 2) {
                const auto window = GetSysColor(COLOR_WINDOW);
                const auto face = GetSysColor(COLOR_3DFACE);
                SetDCBrushColor(item.hDC, RGB((3 * GetRValue(window) + GetRValue(face)) / 4,
                    (3 * GetGValue(window) + GetGValue(face)) / 4,
                    (3 * GetBValue(window) + GetBValue(face)) / 4));
                brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
            }
            FillRect(item.hDC, &item.rcItem, brush);
            wchar_t name[LF_FACESIZE] = {};
            SendMessageW(item.hwndItem, LB_GETTEXT, item.itemID, reinterpret_cast<LPARAM>(name));
            DrawTextSample(item, name, MakeFont(name, Scale(19), FW_NORMAL, false),
                GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT), DT_LEFT);
            if (item.itemState & ODS_FOCUS) DrawFocusRect(item.hDC, &item.rcItem);
        }
    }

    void DrawTextSample(const DRAWITEMSTRUCT& item, const std::wstring& value,
                        HFONT font, COLORREF color, UINT alignment) const {
        const int saved = SaveDC(item.hDC);
        if (font || ui_font) SelectObject(item.hDC, font ? font : ui_font);
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC, color);
        RECT bounds = item.rcItem;
        InflateRect(&bounds, -Scale(9), 0);
        DrawTextW(item.hDC, value.c_str(), static_cast<int>(value.size()), &bounds,
                  DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | alignment);
        RestoreDC(item.hDC, saved);
        if (font) DeleteObject(font);
    }

    FontChoice& choice;
    const FontDialogText& text;
    int preview_size;
    int dpi = 96;
    HWND dialog = nullptr;
    HWND search_frame = nullptr;
    HWND search = nullptr;
    HWND family_list = nullptr;
    HWND style_list = nullptr;
    HWND preview = nullptr;
    HWND accept = nullptr;
    HFONT ui_font = nullptr;
    bool updating_search = false;
    std::vector<std::wstring> families;
    std::wstring family;
    std::vector<FontStyle> styles;
};

} // namespace

bool ShowFontDialog(HWND owner, FontChoice& choice, int preview_size, const FontDialogText& text) {
    // No menu, custom class, title resource or controls in the template.
    struct alignas(DWORD) {
        DLGTEMPLATE dialog;
        WORD menu;
        WORD window_class;
        WORD title;
    } layout = {};
    layout.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    layout.dialog.cx = 200;
    layout.dialog.cy = 180;
    FontDialog dialog(choice, preview_size, text);
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &layout.dialog, owner,
        FontDialog::Proc, reinterpret_cast<LPARAM>(&dialog)) == IDOK;
}
