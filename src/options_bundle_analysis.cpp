#include "options_frame.h"
#include "online_bundle_browser.h"
#include "plugin.h"

#include <algorithm>
#include <array>
#include <commctrl.h>
#include <wrl/client.h>

namespace {

constexpr UINT_PTR kBundleTableSubclass = 1;

enum class RequirementStatus { Installed, Bundled, Missing, Unknown, Unreadable };

struct Requirement {
    std::wstring item;
    std::wstring name;
    RequirementStatus status = RequirementStatus::Unknown;
};

struct BundleReport {
    std::wstring heading;
    std::vector<Requirement> rows;
    size_t missing_count = 0;
    size_t preview_id = 0;
};

void ResizeTable(HWND list, int width, int height) {
    MoveWindow(list, 0, 0, width, height, TRUE);
    RECT client{};
    GetClientRect(list, &client);
    const int available = std::max<LONG>(0, client.right);
    const int item = available / 5;
    const int status = available / 4;
    ListView_SetColumnWidth(list, 0, item);
    ListView_SetColumnWidth(list, 1, available - item - status);
    ListView_SetColumnWidth(list, 2, status);
}

} // namespace

LRESULT CALLBACK OptionsFrame::BundleTableProc(HWND host, UINT message, WPARAM wp, LPARAM lp,
                                 UINT_PTR subclass, DWORD_PTR context) {
    auto& frame = *reinterpret_cast<OptionsFrame*>(context);
    const HWND list = frame.m_bundle_analysis_results;
    if (message == WM_NCDESTROY) {
        frame.m_bundle_analysis_results = nullptr;
        RemoveWindowSubclass(host, BundleTableProc, subclass);
    } else if (message == WM_SIZE && IsWindow(list)) {
        RECT bounds{};
        GetClientRect(host, &bounds);
        ResizeTable(list, bounds.right, bounds.bottom);
    } else if (message == WM_NOTIFY) {
        const auto* notification = reinterpret_cast<const NMHDR*>(lp);
        if (notification->hwndFrom == list && notification->code == LVN_ITEMCHANGED) {
            const auto* item = reinterpret_cast<const NMLISTVIEW*>(lp);
            if ((item->uChanged & LVIF_STATE) && (item->uNewState & LVIS_SELECTED) &&
                !(item->uOldState & LVIS_SELECTED))
                frame.PreviewBundle(static_cast<size_t>(item->lParam) >> 8);
        }
        if (notification->hwndFrom == list && notification->code == NM_CUSTOMDRAW) {
            auto* draw = reinterpret_cast<NMLVCUSTOMDRAW*>(lp);
            switch (draw->nmcd.dwDrawStage) {
            case CDDS_PREPAINT: return CDRF_NOTIFYITEMDRAW;
            case CDDS_ITEMPREPAINT: return CDRF_NOTIFYSUBITEMDRAW;
            case CDDS_ITEMPREPAINT | CDDS_SUBITEM:
                if (draw->iSubItem != 2 || draw->dwItemType != LVCDI_ITEM ||
                    (draw->nmcd.uItemState & CDIS_SELECTED))
                    break;
                if (const auto status = static_cast<RequirementStatus>(draw->nmcd.lItemlParam & 0xff);
                    status == RequirementStatus::Missing || status == RequirementStatus::Unreadable) {
                    const auto bg = ListView_GetBkColor(list);
                    const bool dark = GetRValue(bg) + GetGValue(bg) + GetBValue(bg) < 384;
                    draw->clrText = dark ? RGB(255, 152, 152) : RGB(155, 22, 22);
                    return CDRF_NEWFONT;
                }
                break;
            }
        }
    }
    return DefSubclassProc(host, message, wp, lp);
}

namespace {

int AddRequirementRow(HWND list, int group, const Requirement& row,
                      const std::wstring& status, size_t preview_id) {
    LVITEMW item{};
    item.mask = LVIF_TEXT | LVIF_PARAM;
    item.iItem = ListView_GetItemCount(list);
    item.pszText = const_cast<wchar_t*>(row.item.c_str());
    item.lParam = static_cast<LPARAM>((preview_id << 8) | static_cast<size_t>(row.status));
    if (group >= 0) {
        item.mask |= LVIF_GROUPID;
        item.iGroupId = group;
    }
    const int index = static_cast<int>(SendMessageW(list, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item)));
    if (index < 0) return index;
    LVITEMW cell{};
    cell.iSubItem = 1;
    cell.pszText = const_cast<wchar_t*>(row.name.c_str());
    SendMessageW(list, LVM_SETITEMTEXTW, index, reinterpret_cast<LPARAM>(&cell));
    cell.iSubItem = 2;
    cell.pszText = const_cast<wchar_t*>(status.c_str());
    SendMessageW(list, LVM_SETITEMTEXTW, index, reinterpret_cast<LPARAM>(&cell));
    return index;
}

} // namespace

void OptionsFrame::CreateBundleAnalysisTable(IAIMPUIWinControl* host_control) {
    const HWND host = host_control->GetHandle();
    if (!host) return;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    const HWND list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT |
                                      LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                                      0, 0, 0, 0, host, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!list) return;
    const auto font = SendMessageW(host, WM_GETFONT, 0, 0);
    if (font) SendMessageW(list, WM_SETFONT, font, FALSE);
    ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP | LVS_EX_DOUBLEBUFFER);
    for (int i = 0; i < 3; ++i) {
        LVCOLUMNW column{};
        column.mask = LVCF_WIDTH | LVCF_SUBITEM;
        column.iSubItem = i;
        SendMessageW(list, LVM_INSERTCOLUMNW, i, reinterpret_cast<LPARAM>(&column));
    }
    if (!SetWindowSubclass(host, BundleTableProc, kBundleTableSubclass, reinterpret_cast<DWORD_PTR>(this))) {
        DestroyWindow(list);
        return;
    }
    m_bundle_analysis_results = list;
    RECT bounds{};
    GetClientRect(host, &bounds);
    ResizeTable(list, bounds.right, bounds.bottom);
    LocalizeBundleAnalysisTable();
}

void OptionsFrame::DestroyBundleAnalysisTable() {
    if (m_bundle_analysis_results && IsWindow(m_bundle_analysis_results)) {
        const HWND host = GetParent(m_bundle_analysis_results);
        if (host) RemoveWindowSubclass(host, BundleTableProc, kBundleTableSubclass);
        DestroyWindow(m_bundle_analysis_results);
    }
    m_bundle_analysis_results = nullptr;
}

void OptionsFrame::LocalizeBundleAnalysisTable() {
    if (!m_bundle_analysis_results || !IsWindow(m_bundle_analysis_results)) return;
    const std::wstring titles[] = {
        Tr(L"BundleAnalysisItemColumn", L"Item"),
        Tr(L"BundleAnalysisNameColumn", L"Name"),
        Tr(L"BundleAnalysisStatusColumn", L"Status")
    };
    for (int i = 0; i < static_cast<int>(std::size(titles)); ++i) {
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT;
        column.pszText = const_cast<wchar_t*>(titles[i].c_str());
        SendMessageW(m_bundle_analysis_results, LVM_SETCOLUMNW, i, reinterpret_cast<LPARAM>(&column));
    }
}

void OptionsFrame::UpdateBundleModeCaption() {
    if (!m_bundle_mode_button) return;
    const auto caption = m_bundle_online_mode ? Tr(L"BundleModeLocal", L"Local Analysis")
                                              : Tr(L"BundleModeOnline", L"Online Library");
    auto* text = S(caption.c_str());
    if (!text) return;
    m_bundle_mode_button->SetValueAsObject(AIMPUI_BUTTON_PROPID_CAPTION, text);
    text->Release();
}

void OptionsFrame::SetOnlineBundleMode(bool online) {
    if (!m_bundle_online_panel || online == m_bundle_online_mode) return;
    m_bundle_online_mode = online;
    if (m_bundle_local_drop_panel)
        m_bundle_local_drop_panel->SetValueAsInt32(AIMPUI_CONTROL_PROPID_VISIBLE, !online);
    m_bundle_local_files.clear();
    UpdateLocalBundleImportCaption();
    m_bundle_online_panel->SetValueAsInt32(AIMPUI_CONTROL_PROPID_VISIBLE, online);
    UpdateBundleModeCaption();

    const auto clear = [this] {
        PreviewBundle(0);
        m_bundle_preview_paths.clear();
        if (m_bundle_analysis_results) {
            ListView_DeleteAllItems(m_bundle_analysis_results);
            ListView_RemoveAllGroups(m_bundle_analysis_results);
        }
        UpdateBundleResultVisibility();
    };
    clear();
    if (online && !m_bundle_browser && m_bundle_online_panel->GetHandle()) {
        m_bundle_browser = std::make_unique<OnlineBundleBrowser>(m_bundle_online_panel->GetHandle(),
            [this](const wchar_t* key, const wchar_t* fallback) { return Tr(key, fallback); },
            [this](const std::filesystem::path& path, bool install) {
                if (install) {
                    const auto entry = m_bundle_browser->SelectedEntry();
                    const bool already_present = entry && m_plugin &&
                        m_plugin->GetSongStyles().themes.count(entry->name);
                    ImportSongStyleFiles(m_form ? m_form->GetHandle() : nullptr, {path});
                    if (entry && m_plugin && !already_present)
                        m_plugin->RememberInstalledSongBundle(*entry);
                } else {
                    AnalyzeBundles({path});
                }
            }, clear, m_plugin ? m_plugin->GetBundleCatalogUrl() : std::wstring{},
            [this](const std::wstring& url) { return m_plugin && m_plugin->SetBundleCatalogUrl(url); },
            m_plugin ? m_plugin->GetBundleCatalogMirrors() : std::wstring{},
            [this](const std::wstring& previous, const std::wstring& url,
                   const bundle_online::MirrorProfile& profile, const bundle_online::Credentials& credentials) {
                return m_plugin && m_plugin->SaveBundleCatalogMirror(previous, url, profile, credentials);
            },
            [this](const std::wstring& url) { return m_plugin && m_plugin->RemoveBundleCatalogMirror(url); },
            m_plugin ? bundle_online::DecodeMirrorProfiles(m_plugin->GetBundleCatalogProfiles()) :
                       bundle_online::MirrorProfiles{});
    }
    if (m_bundle_browser) m_bundle_browser->SetActive(online);
}

void OptionsFrame::OpenBundleAnalysis() {
    const auto paths = SelectBundleFiles(m_form ? m_form->GetHandle() : nullptr);
    if (!paths.empty()) AnalyzeBundles(paths);
}

void OptionsFrame::UpdateLocalBundleImportCaption() {
    if (!m_bundle_local_import) return;
    auto* text = S(Tr(L"BundleImportBatch", L"Import Batch").c_str());
    m_bundle_local_import->SetValueAsObject(AIMPUI_BUTTON_PROPID_CAPTION, text);
    text->Release();
    m_bundle_local_import->SetValueAsInt32(AIMPUI_CONTROL_PROPID_ENABLED, !m_bundle_local_files.empty());
    if (!m_bundle_analysis_hint) return;
    auto hint = m_bundle_local_files.empty() ? Tr(L"BundleDropCompact", L"Drop bundles or effect files")
                                             : Tr(L"BundleBatchCount", L"%d files ready to import");
    if (const auto count = hint.find(L"%d"); count != std::wstring::npos)
        hint.replace(count, 2, std::to_wstring(m_bundle_local_files.size()));
    text = S(hint.c_str());
    m_bundle_analysis_hint->SetValueAsObject(AIMPUI_LABEL_PROPID_TEXT, text);
    text->Release();
}

void OptionsFrame::ImportLocalBundles() {
    const HWND owner = m_form ? m_form->GetHandle() : nullptr;
    auto paths = m_bundle_local_files;
    if (paths.empty()) return;
    ImportSongStyleFiles(owner, paths);
    AnalyzeBundles(paths);
}

void OptionsFrame::UpdateBundleResultVisibility() {
    const bool has_results = m_bundle_analysis_results && ListView_GetItemCount(m_bundle_analysis_results) > 0;
    if (m_bundle_analysis_results) {
        ShowWindow(m_bundle_analysis_results, has_results ? SW_SHOW : SW_HIDE);
        if (has_results) {
            RECT bounds{};
            if (GetClientRect(GetParent(m_bundle_analysis_results), &bounds))
                ResizeTable(m_bundle_analysis_results, bounds.right, bounds.bottom);
        }
    }
    if (m_bundle_result_hint)
        m_bundle_result_hint->SetValueAsInt32(AIMPUI_CONTROL_PROPID_VISIBLE, !has_results);
}

void OptionsFrame::AnalyzeBundles(const std::vector<std::filesystem::path>& paths) {
    const HWND list = m_bundle_analysis_results;
    if (!list || !IsWindow(list) || !m_lyrics || paths.empty()) return;
    if (!m_bundle_online_mode) {
        m_bundle_local_files = paths;
        UpdateLocalBundleImportCaption();
    }

    Microsoft::WRL::ComPtr<IDWriteFactory> factory;
    Microsoft::WRL::ComPtr<IDWriteFontCollection> fonts;
    if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                    reinterpret_cast<IUnknown**>(factory.GetAddressOf()))))
        factory->GetSystemFontCollection(&fonts, TRUE);
    const auto& registry = m_lyrics->GetEffects();
    const std::array labels{
        Tr(L"BundleAnalysisInstalled", L"Installed"),
        Tr(L"BundleAnalysisBundled", L"Included in bundle"),
        Tr(L"BundleAnalysisMissing", L"Missing"),
        Tr(L"BundleAnalysisUnknown", L"Could not check"),
        Tr(L"BundleAnalysisUnreadable", L"Unreadable")
    };
    const auto effect_status = [](const std::wstring& id, bool local, const auto& effects) {
        if (local) return RequirementStatus::Installed;
        const bool included = std::any_of(effects.begin(), effects.end(),
            [&id](const auto& effect) { return effect.info.id == id; });
        return included ? RequirementStatus::Bundled : RequirementStatus::Missing;
    };

    PreviewBundle(0);
    m_bundle_preview_paths.clear();
    std::vector<BundleReport> reports;
    reports.reserve(paths.size());
    for (const auto& path : paths) {
        std::wstring name;
        LyricTheme theme;
        EffectPack pack;
        std::vector<Requirement> rows;
        size_t preview_id = 0;
        if (_wcsicmp(path.extension().c_str(), L".aimpleffects") == 0) {
            std::wstring error;
            if (!ReadEffectPackFile(path.c_str(), pack, error) || (pack.displays.empty() && pack.reveals.empty())) {
                rows.push_back({{}, Tr(L"BundleAnalysisReadFailed", L"Could not read this lyric file."),
                                RequirementStatus::Unreadable});
            } else {
                for (const auto& effect : pack.displays)
                    rows.push_back({Tr(L"BundleAnalysisTransition", L"Line transition"), effect.info.id,
                                    registry.Display(effect.info.id).info.id == effect.info.id
                                        ? RequirementStatus::Installed : RequirementStatus::Bundled});
                for (const auto& effect : pack.reveals)
                    rows.push_back({Tr(L"BundleAnalysisReveal", L"Word reveal"), effect.info.id,
                                    registry.FindReveal(effect.info.id) ? RequirementStatus::Installed
                                                                       : RequirementStatus::Bundled});
            }
        } else if (!ImportSongStyleBundle(path.c_str(), name, theme, pack)) {
            rows.push_back({{}, Tr(L"BundleAnalysisReadFailed", L"Could not read this lyric bundle or style."),
                            RequirementStatus::Unreadable});
        } else {
            m_bundle_preview_paths.push_back(path);
            preview_id = m_bundle_preview_paths.size();
            UINT32 font_index = 0;
            BOOL font_found = FALSE;
            const bool font_checked = fonts &&
                SUCCEEDED(fonts->FindFamilyName(theme.font_name.c_str(), &font_index, &font_found));
            const auto font_status = !font_checked ? RequirementStatus::Unknown :
                font_found ? RequirementStatus::Installed : RequirementStatus::Missing;
            rows = {
                {Tr(L"GroupFont", L"Font"), theme.font_name, font_status},
                {Tr(L"BundleAnalysisTransition", L"Line transition"), theme.display_mode,
                 effect_status(theme.display_mode, registry.Display(theme.display_mode).info.id == theme.display_mode,
                               pack.displays)},
                {Tr(L"BundleAnalysisReveal", L"Word reveal"), theme.glyph_reveal,
                 effect_status(theme.glyph_reveal, registry.FindReveal(theme.glyph_reveal) != nullptr, pack.reveals)}
            };
        }

        const auto first_present = std::stable_partition(rows.begin(), rows.end(),
            [](const Requirement& row) { return row.status == RequirementStatus::Missing; });
        const auto missing_count = static_cast<size_t>(first_present - rows.begin());
        reports.push_back({TrimStyleText(path.filename().wstring()), std::move(rows), missing_count, preview_id});
    }
    std::stable_partition(reports.begin(), reports.end(),
        [](const BundleReport& report) { return report.missing_count != 0; });

    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    ListView_RemoveAllGroups(list);
    const bool grouped = ListView_EnableGroupView(list, TRUE) != -1;
    int next_group = 0;
    int first_preview = -1;
    for (auto& report : reports) {
        auto& heading = report.heading;
        const auto missing_count = report.missing_count;
        if (missing_count) {
            auto summary = Tr(L"BundleAnalysisMissingCount", L"%d missing");
            if (const auto number = summary.find(L"%d"); number != std::wstring::npos)
                summary.replace(number, 2, std::to_wstring(missing_count));
            heading += L"  \u00B7  " + summary;
        }
        int group = -1;
        if (grouped) {
            LVGROUP info{};
            info.cbSize = sizeof(info);
            info.mask = LVGF_HEADER | LVGF_GROUPID;
            info.pszHeader = heading.data();
            info.iGroupId = next_group++;
            if (ListView_InsertGroup(list, -1, &info) != -1) group = info.iGroupId;
        }
        if (group < 0) AddRequirementRow(list, -1, {{}, heading}, {}, report.preview_id);
        for (const auto& row : report.rows) {
            const int index = AddRequirementRow(list, group, row, labels[static_cast<size_t>(row.status)],
                                                report.preview_id);
            if (first_preview < 0 && report.preview_id && index >= 0) first_preview = index;
        }
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    UpdateBundleResultVisibility();
    if (first_preview >= 0) {
        ListView_SetItemState(list, first_preview, LVIS_SELECTED, LVIS_SELECTED);
        ListView_EnsureVisible(list, first_preview, FALSE);
    }
    RedrawWindow(list, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}
