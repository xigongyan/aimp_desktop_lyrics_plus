#include "section_dialog.h"

#include "plugin.h"
#include <algorithm>
#include <commctrl.h>
#include <commdlg.h>
#include <iomanip>
#include <limits>
#include <regex>
#include <sstream>

namespace {
enum ControlId { Marks = 100, CueTime, SectionName, Mode, Store = 106, Remove, Preview, Import, Export, LyricList, OpenLrc, Reveal, ReverseStyle, PreviewHint };
using EffectChoices = std::vector<std::pair<std::wstring, std::wstring>>;
constexpr UINT_PTR kRetryTagSaveTimer = 1;
constexpr UINT_PTR kPreviewStateTimer = 2;

std::wstring TimeText(int ms) {
    std::wostringstream out;
    out << std::setfill(L'0') << std::setw(2) << ms / 60000 << L':'
        << std::setw(2) << ms / 1000 % 60 << L'.' << std::setw(3) << ms % 1000;
    return out.str();
}

std::optional<int> ReadTime(const std::wstring& value) {
    static const std::wregex pattern(LR"(([0-9]{1,5}):([0-5][0-9])(?:\.([0-9]{1,3}))?)");
    std::wsmatch match;
    if (!std::regex_match(value, match, pattern)) return std::nullopt;
    std::wstring fraction = match[3];
    fraction.resize(3, L'0');
    const int64_t ms = std::stoll(match[1]) * 60000 + std::stoi(match[2]) * 1000 + std::stoi(fraction);
    if (ms > std::numeric_limits<int>::max()) return std::nullopt;
    return static_cast<int>(ms);
}

class SectionDialog {
public:
    SectionDialog(AimpLyricPlugin& plugin, const LyricsWindow& lyrics, const SongEntry& song,
                  std::function<std::wstring(const wchar_t*, const wchar_t*)> translate)
        : plugin(plugin), song(song), tr(std::move(translate)) {
        draft = plugin.LoadSongSectionsForEdit(song.id);
        original_draft = EncodeLyricSections(draft);
        const auto follow = tr(L"SectionDefaultMode", L"Follow style");
        display_choices.emplace_back(L"", follow);
        reveal_choices.emplace_back(L"", follow);
        const auto label = [&](const EffectInfo& info) {
            return info.translation_key.empty() ? info.name
                : tr(info.translation_key.c_str(), info.name.c_str());
        };
        for (const auto* pack : {&lyrics.GetEffects().Builtin(), &lyrics.GetEffects().Imported()}) {
            for (const auto& display : pack->displays)
                display_choices.emplace_back(display.info.id, label(display.info));
            for (const auto& reveal : pack->reveals)
                reveal_choices.emplace_back(reveal.info.id, label(reveal.info));
        }
    }

    ~SectionDialog() {
        if (heading_font) DeleteObject(heading_font);
    }

    static INT_PTR CALLBACK Proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
        if (message == WM_INITDIALOG) {
            auto* self = reinterpret_cast<SectionDialog*>(lp);
            self->dialog = window;
            SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(self));
            self->Init();
            return TRUE;
        }
        auto* self = reinterpret_cast<SectionDialog*>(GetWindowLongPtrW(window, DWLP_USER));
        if (!self) return FALSE;
        if (message == WM_COMMAND) return self->Command(LOWORD(wp), HIWORD(wp));
        if (message == WM_TIMER && wp == kRetryTagSaveTimer) {
            self->RetryTagSave();
            return TRUE;
        }
        if (message == WM_TIMER && wp == kPreviewStateTimer) {
            self->UpdatePreview();
            return TRUE;
        }
        if (message == WM_NOTIFY && !self->refreshing_marks && lp) {
            const auto* notification = reinterpret_cast<const NMHDR*>(lp);
            if (notification->idFrom == Marks && notification->code == LVN_ITEMCHANGED) {
                const auto& item = *reinterpret_cast<const NMLISTVIEW*>(lp);
                if ((item.uChanged & LVIF_STATE) &&
                    ((item.uOldState ^ item.uNewState) & LVIS_SELECTED)) {
                    if (item.uNewState & LVIS_SELECTED) self->SelectRow(item.iItem);
                    else if (ListView_GetSelectedCount(notification->hwndFrom) == 0) {
                        self->editing.reset();
                        self->UpdateActions();
                    }
                }
            }
        }
        if (message == WM_CLOSE) {
            self->Cancel();
            return TRUE;
        }
        return FALSE;
    }

    AimpLyricPlugin& plugin;
    SongEntry song;
    LyricSections draft;
    bool previewed = false;

    void RestorePlayback(bool pause_after_save = false) {
        if (!saved_playback) return;
        const auto playback = std::move(*saved_playback);
        saved_playback.reset();
        if (!plugin.RestoreSongAfterTagSave(playback, pause_after_save))
            Notice(L"SectionTagResumeFailed", L"Could not restore the playback position and requested state.");
    }

private:
    std::function<std::wstring(const wchar_t*, const wchar_t*)> tr;
    HWND dialog = nullptr;
    EffectChoices display_choices, reveal_choices;
    std::vector<LyricLine> lyric_rows;
    std::optional<int> editing;
    std::wstring original_draft;
    HFONT heading_font = nullptr;
    bool refreshing_marks = false;
    bool updating_fields = false;
    bool form_edited = false;
    std::optional<bool> preview_available;
    int save_retries = 0;
    std::optional<SectionSavePlayback> saved_playback;

    HWND Add(const wchar_t* cls, const std::wstring& text, DWORD style, int id,
             int x, int y, int w, int h, DWORD extended = 0) {
        RECT rect{x,y,x+w,y+h};
        MapDialogRect(dialog, &rect);
        const HWND control = CreateWindowExW(extended, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style,
            rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
            dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        return control;
    }

    void Button(const wchar_t* key, const wchar_t* name, int id, int x, int y, int w) {
        Add(L"BUTTON", tr(key,name), WS_TABSTOP | (id == IDOK ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
            id, x,y,w,15);
    }

    void Heading(const std::wstring& label, int x, int y, int width) {
        const HWND control = Add(L"STATIC", label, SS_NOPREFIX | SS_ENDELLIPSIS, 0, x, y, width, 12);
        if (heading_font) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(heading_font), TRUE);
    }

    void EffectCombo(const wchar_t* key, const wchar_t* name, int id, int x, int width,
                     const EffectChoices& choices) {
        Add(L"STATIC", tr(key, name), 0, 0, x, 154, width, 11);
        Add(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, id, x, 165, width, 100);
        for (const auto& choice : choices)
            SendDlgItemMessageW(dialog, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice.second.c_str()));
        SendDlgItemMessageW(dialog, id, CB_SETCURSEL, 0, 0);
    }

    void ResetLineOptions() {
        SendDlgItemMessageW(dialog, Mode, CB_SETCURSEL, 0, 0);
        SendDlgItemMessageW(dialog, Reveal, CB_SETCURSEL, 0, 0);
        CheckDlgButton(dialog, ReverseStyle, BST_UNCHECKED);
    }

    void UpdatePreview() {
        const bool available = editing.has_value() && plugin.IsSongInUse(song.id) && save_retries == 0;
        if (preview_available == available) return;
        preview_available = available;
        EnableWindow(GetDlgItem(dialog, Preview), available);
        SetDlgItemTextW(dialog, PreviewHint, editing && !available && save_retries == 0
            ? tr(L"SectionPlayBeforePreview", L"Play this song first.").c_str() : L"");
    }

    void UpdateActions() {
        SetDlgItemTextW(dialog, Store, editing
            ? tr(L"SectionUpdateMark", L"Update section").c_str()
            : tr(L"SectionAddMark", L"Add to list").c_str());
        EnableWindow(GetDlgItem(dialog, Remove), editing.has_value());
        preview_available.reset();
        UpdatePreview();
    }

    void Cancel() {
        if (save_retries > 0) return;
        if ((form_edited || EncodeLyricSections(draft) != original_draft) &&
            MessageBoxW(dialog, tr(L"SectionDiscardChanges", L"Discard the unsaved section changes?").c_str(),
                tr(L"EditSections", L"Sections").c_str(),
                MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES)
            return;
        EndDialog(dialog, IDCANCEL);
    }

    void InitMarks() {
        const HWND list = Add(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL |
            LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, Marks, 8,220,302,77,WS_EX_CLIENTEDGE);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP);
        const std::wstring labels[] = {
            tr(L"SectionTime", L"Start"), tr(L"SectionName", L"Section name"),
            tr(L"SectionMode", L"Line transition"), tr(L"SectionReveal", L"Word reveal"),
            tr(L"SectionSwapColumn", L"Style swap")
        };
        constexpr int widths[] = {45, 66, 67, 67, 43};
        for (int i = 0; i < static_cast<int>(std::size(labels)); ++i) {
            RECT size{0, 0, widths[i], 0};
            MapDialogRect(dialog, &size);
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT | LVCF_WIDTH;
            column.pszText = const_cast<wchar_t*>(labels[i].c_str());
            column.cx = size.right;
            SendMessageW(list, LVM_INSERTCOLUMNW, i, reinterpret_cast<LPARAM>(&column));
        }
    }

    void Init() {
        updating_fields = true;
        SetWindowTextW(dialog, tr(L"EditSections", L"Sections").c_str());
        LOGFONTW font{};
        if (GetObjectW(GetStockObject(DEFAULT_GUI_FONT), sizeof(font), &font)) {
            font.lfWeight = FW_BOLD;
            heading_font = CreateFontIndirectW(&font);
        }
        Heading(song.label.empty() ? song.id : song.label, 8, 7, 302);
        Heading(tr(L"SectionLyricsHeading", L"Lyrics"), 8, 25, 200);
        Button(L"SectionBrowseLyrics", L"Open lyrics file...", OpenLrc, 220, 22, 90);
        Add(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
            LyricList, 8, 40, 302, 65, WS_EX_CLIENTEDGE);
        Add(L"STATIC", L"", SS_ETCHEDHORZ, 0, 8, 110, 302, 1);

        Heading(tr(L"SectionEditHeading", L"Edit section"), 8, 114, 302);
        Add(L"STATIC", tr(L"SectionTime", L"Start"), 0, 0, 8, 127, 75, 10);
        Add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, CueTime, 8, 138, 75, 14, WS_EX_CLIENTEDGE);
        SendDlgItemMessageW(dialog, CueTime, EM_SETLIMITTEXT, 16, 0);
        Add(L"STATIC", tr(L"SectionName", L"Section name"), 0, 0, 91, 127, 219, 10);
        Add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, SectionName, 91, 138, 219, 14, WS_EX_CLIENTEDGE);
        SendDlgItemMessageW(dialog, SectionName, EM_SETLIMITTEXT, 120, 0);
        EffectCombo(L"SectionMode", L"Line transition", Mode, 8, 147, display_choices);
        EffectCombo(L"SectionReveal", L"Word reveal", Reveal, 163, 147, reveal_choices);
        Add(L"BUTTON", tr(L"SectionSwapStyle", L"Swap sung and unsung styles"), WS_TABSTOP | BS_AUTOCHECKBOX,
            ReverseStyle, 8, 181, 197, 15);
        Button(L"SectionAddMark", L"Add to list", Store, 213, 181, 97);

        Add(L"STATIC", L"", SS_ETCHEDHORZ, 0, 8, 200, 302, 1);
        Heading(tr(L"SectionListHeading", L"Section list"), 8, 205, 74);
        Add(L"STATIC", L"", SS_NOPREFIX | SS_ENDELLIPSIS, PreviewHint, 79, 206, 81, 12);
        Button(L"SectionJumpListen", L"Jump to listen", Preview, 164, 203, 66);
        Button(L"SectionDeleteMark", L"Delete selected", Remove, 234, 203, 76);
        InitMarks();
        Button(L"SectionImportMarks", L"Import sections...", Import, 8, 304, 70);
        Button(L"SectionExportMarks", L"Export sections...", Export, 82, 304, 70);
        Button(L"SectionSave", L"Save to song", IDOK, 163, 304, 80);
        Button(L"SectionCancel", L"Cancel", IDCANCEL, 249, 304, 61);
        Refresh();
        SetDlgItemTextW(dialog, CueTime, L"00:00.000");
        ResetLineOptions();
        updating_fields = false;
        PopulateLyrics(plugin.LoadSectionLyrics(song.id));
        SetTimer(dialog, kPreviewStateTimer, 500, nullptr);
    }

    void PopulateLyrics(LyricData data) {
        lyric_rows.clear();
        SendDlgItemMessageW(dialog,LyricList,LB_RESETCONTENT,0,0);
        if (data.timed_lines > 0) {
            for (auto& line : data.lines) {
                if (!line.has_timestamp || line.time_ms < 0 || line.text.empty()) continue;
                lyric_rows.push_back(std::move(line));
            }
        }
        if (lyric_rows.empty()) {
            const auto hint = tr(L"SectionLyricsMissing",L"No timed lyrics. Open an LRC file to select lines.");
            SendDlgItemMessageW(dialog,LyricList,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(hint.c_str()));
            return;
        }
        const int current = plugin.CurrentSectionCue(song.id,nullptr);
        for (size_t i = 0; i < lyric_rows.size(); ++i) {
            const auto& line = lyric_rows[i];
            const auto item = TimeText(line.time_ms) + L"    " + line.text;
            SendDlgItemMessageW(dialog,LyricList,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(item.c_str()));
        }
        const auto now = std::find_if(lyric_rows.begin(),lyric_rows.end(),
            [current](const LyricLine& line) { return line.time_ms == current; });
        if (now != lyric_rows.end())
            SendDlgItemMessageW(dialog,LyricList,LB_SETTOPINDEX,now-lyric_rows.begin(),0);
    }

    void FillCue(int time, const std::wstring& lyric) {
        editing.reset();
        updating_fields = true;
        ResetLineOptions();
        ListView_SetItemState(GetDlgItem(dialog, Marks), -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        SetDlgItemTextW(dialog, CueTime, TimeText(time).c_str());
        SetDlgItemTextW(dialog, SectionName, lyric.substr(0,120).c_str());
        updating_fields = false;
        form_edited = false;
        UpdateActions();
    }

    void ChooseLrc() {
        wchar_t path[32768]{};
        OPENFILENAMEW picker{};
        picker.lStructSize=sizeof(picker);
        picker.hwndOwner=dialog;
        picker.lpstrFilter=L"LRC (*.lrc)\0*.lrc\0\0";
        picker.lpstrFile=path;
        picker.nMaxFile=static_cast<DWORD>(std::size(path));
        picker.Flags=OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
        if (!GetOpenFileNameW(&picker)) return;
        LyricData data;
        if (!ReadTimedLrcFile(path,data)) {
            Notice(L"SectionLrcFailed",L"Could not read timed lyrics from the selected LRC file.");
            return;
        }
        PopulateLyrics(std::move(data));
    }

    void Notice(const wchar_t* key, const wchar_t* fallback) {
        MessageBoxW(dialog,tr(key,fallback).c_str(),tr(L"EditSections",L"Sections").c_str(),
                    MB_OK | MB_ICONINFORMATION);
    }

    void FinishTagSave(SongSectionWriteResult result) {
        if (save_retries > 0) {
            KillTimer(dialog, kRetryTagSaveTimer);
            save_retries = 0;
            EnableWindow(GetDlgItem(dialog, IDOK), TRUE);
            EnableWindow(GetDlgItem(dialog, IDCANCEL), TRUE);
            UpdateActions();
        }
        RestorePlayback(result == SongSectionWriteResult::Saved);
        switch (result) {
        case SongSectionWriteResult::Saved:
            EndDialog(dialog, IDOK);
            break;
        case SongSectionWriteResult::Busy:
            Notice(L"SectionTagBusy", L"The audio file is still in use. Close it in the player or other app, then try saving again.");
            break;
        case SongSectionWriteResult::Unsupported:
            Notice(L"SectionTagUnsupported", L"Saving sections requires a local MP3, FLAC, M4A, Ogg or Opus file.");
            break;
        case SongSectionWriteResult::Failed:
            Notice(L"SectionTagSaveFailed", L"Could not write or verify the audio tag. Check that the file and folder are writable.");
            break;
        }
    }

    void SaveTag() {
        const auto result = plugin.SaveSongSections(song.id, draft);
        if (result != SongSectionWriteResult::Busy || !plugin.IsSongInUse(song.id)) {
            FinishTagSave(result);
            return;
        }
        const auto prompt = tr(L"SectionTagStopPrompt", L"Stop playback to save, then return to this position paused?");
        if (MessageBoxW(dialog, prompt.c_str(), tr(L"EditSections", L"Sections").c_str(),
                MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return;
        saved_playback = plugin.StopSongForTagSave(song.id);
        if (!saved_playback || !SetTimer(dialog, kRetryTagSaveTimer, 150, nullptr)) {
            FinishTagSave(SongSectionWriteResult::Busy);
            return;
        }
        save_retries = 10;
        EnableWindow(GetDlgItem(dialog, IDOK), FALSE);
        EnableWindow(GetDlgItem(dialog, IDCANCEL), FALSE);
        UpdateActions();
    }

    void RetryTagSave() {
        const auto result = plugin.SaveSongSections(song.id, draft);
        if (result != SongSectionWriteResult::Busy || save_retries == 1) FinishTagSave(result);
        else --save_retries;
    }

    std::wstring Text(int id) {
        wchar_t value[121]{};
        GetDlgItemTextW(dialog,id,value,static_cast<int>(std::size(value)));
        return value;
    }

    static int ChoiceIndex(const EffectChoices& choices, const std::wstring& effect) {
        const auto it = std::find_if(choices.begin(), choices.end(),
            [&](const auto& choice) { return choice.first == effect; });
        return it == choices.end() ? -1 : static_cast<int>(it - choices.begin());
    }

    void Refresh(std::optional<int> pick = {}) {
        const HWND list = GetDlgItem(dialog, Marks);
        refreshing_marks = true;
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(list);
        int selected = -1;
        for (const auto& [time, mark] : draft) {
            const int display = ChoiceIndex(display_choices, mark.display_effect);
            const int reveal = ChoiceIndex(reveal_choices, mark.reveal_effect);
            const std::wstring cells[] = {
                TimeText(time), mark.label,
                display < 0 ? mark.display_effect : display_choices[display].second,
                reveal < 0 ? mark.reveal_effect : reveal_choices[reveal].second,
                mark.reverse_style ? tr(L"SectionReverseOn", L"On") : tr(L"SectionReverseOff", L"Off")
            };
            LVITEMW item{};
            item.mask = LVIF_TEXT | LVIF_PARAM;
            item.iItem = ListView_GetItemCount(list);
            item.pszText = const_cast<wchar_t*>(cells[0].c_str());
            item.lParam = time;
            const int row = static_cast<int>(SendMessageW(list, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item)));
            if (row < 0) continue;
            for (int i = 1; i < static_cast<int>(std::size(cells)); ++i) {
                item.iSubItem = i;
                item.pszText = const_cast<wchar_t*>(cells[i].c_str());
                SendMessageW(list, LVM_SETITEMTEXTW, row, reinterpret_cast<LPARAM>(&item));
            }
            if (pick && time == *pick) selected = row;
        }
        if (selected >= 0) {
            ListView_SetItemState(list, selected, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(list, selected, FALSE);
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        refreshing_marks = false;
        if (selected >= 0) SelectRow(selected);
        else UpdateActions();
    }

    void SelectRow(int row) {
        if (row < 0) return;
        LVITEMW item{};
        item.mask = LVIF_PARAM;
        item.iItem = row;
        if (!SendDlgItemMessageW(dialog, Marks, LVM_GETITEMW, 0, reinterpret_cast<LPARAM>(&item))) return;
        const int time = static_cast<int>(item.lParam);
        const auto found = draft.find(time);
        if (found == draft.end()) return;
        editing = time;
        updating_fields = true;
        const auto& mark = found->second;
        SetDlgItemTextW(dialog,CueTime,TimeText(*editing).c_str());
        SetDlgItemTextW(dialog,SectionName,mark.label.c_str());
        SendDlgItemMessageW(dialog,Mode,CB_SETCURSEL,ChoiceIndex(display_choices, mark.display_effect),0);
        SendDlgItemMessageW(dialog,Reveal,CB_SETCURSEL,ChoiceIndex(reveal_choices, mark.reveal_effect),0);
        CheckDlgButton(dialog, ReverseStyle, mark.reverse_style ? BST_CHECKED : BST_UNCHECKED);
        updating_fields = false;
        form_edited = false;
        UpdateActions();
    }

    bool StoreMark() {
        const auto time=ReadTime(Text(CueTime));
        const auto index=SendDlgItemMessageW(dialog,Mode,CB_GETCURSEL,0,0);
        const auto reveal = SendDlgItemMessageW(dialog,Reveal,CB_GETCURSEL,0,0);
        if (!time || index < 0 || static_cast<size_t>(index) >= display_choices.size() ||
            reveal < 0 || static_cast<size_t>(reveal) >= reveal_choices.size()) {
            Notice(L"SectionInvalid",L"Enter a time such as 01:12.400 and select effects.");
            return false;
        }
        if (draft.count(*time) && editing!=time) {
            Notice(L"SectionDuplicate",L"Select the existing marker before updating this time.");
            return false;
        }
        if (!editing && draft.size()>=kMaxLyricSections) {
            Notice(L"SectionLimit",L"The marker limit has been reached.");
            return false;
        }
        if (editing) draft.erase(*editing);
        draft[*time] = {TrimStyleText(Text(SectionName)), display_choices[index].first,
            reveal_choices[reveal].first, IsDlgButtonChecked(dialog, ReverseStyle) == BST_CHECKED};
        editing=time;
        Refresh(time);
        return true;
    }

    void Transfer(bool save) {
        wchar_t path[32768]{};
        OPENFILENAMEW picker{};
        picker.lStructSize=sizeof(picker);
        picker.hwndOwner=dialog;
        picker.lpstrFilter=L"AIMP lyric sections (*.aimplsections)\0*.aimplsections\0\0";
        picker.lpstrDefExt=L"aimplsections";
        picker.lpstrFile=path;
        picker.nMaxFile=static_cast<DWORD>(std::size(path));
        picker.Flags=OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                     (save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
        if (!(save?GetSaveFileNameW(&picker):GetOpenFileNameW(&picker))) return;
        if (save) {
            if (!ExportLyricSections(path,draft)) Notice(L"SectionExportFailed",L"Could not export section markers.");
            return;
        }
        LyricSections incoming;
        if (!ImportLyricSections(path,incoming)) {
            Notice(L"SectionImportFailed",L"Could not read the section file.");
            return;
        }
        for (const auto& [time, section] : incoming) {
            if (ChoiceIndex(display_choices, section.display_effect) < 0) {
                MessageBoxW(dialog,(tr(L"SectionMissingMode",L"Import this transition first: ") +
                    section.display_effect).c_str(),tr(L"EditSections",L"Sections").c_str(),MB_OK | MB_ICONWARNING);
                return;
            }
            if (ChoiceIndex(reveal_choices, section.reveal_effect) < 0) {
                MessageBoxW(dialog,(tr(L"SectionMissingReveal",L"Import this word reveal first: ") +
                    section.reveal_effect).c_str(),tr(L"EditSections",L"Sections").c_str(),MB_OK | MB_ICONWARNING);
                return;
            }
        }
        if (!draft.empty() && MessageBoxW(dialog,tr(L"SectionReplace",L"Replace this song's section markers?").c_str(),
                tr(L"EditSections",L"Sections").c_str(),MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION)!=IDYES) return;
        draft = std::move(incoming);
        ClearEditor();
        Refresh();
    }

    void ClearEditor() {
        editing.reset();
        updating_fields = true;
        SetDlgItemTextW(dialog, CueTime, L"00:00.000");
        SetDlgItemTextW(dialog, SectionName, L"");
        ResetLineOptions();
        updating_fields = false;
        form_edited = false;
    }

    INT_PTR Command(int id,int event) {
        if (save_retries > 0) return TRUE;
        if (!updating_fields && (((id == CueTime || id == SectionName) && event == EN_CHANGE) ||
            ((id == Mode || id == Reveal) && event == CBN_SELCHANGE) ||
            (id == ReverseStyle && event == BN_CLICKED))) {
            form_edited = true;
            return TRUE;
        }
        if (id==LyricList && event==LBN_SELCHANGE) {
            const auto index=SendDlgItemMessageW(dialog,LyricList,LB_GETCURSEL,0,0);
            if (index>=0 && static_cast<size_t>(index)<lyric_rows.size()) {
                const auto& line=lyric_rows[index];
                FillCue(line.time_ms,line.text);
            }
            return TRUE;
        }
        if (id==OpenLrc) { ChooseLrc(); return TRUE; }
        if (id == IDCANCEL) { Cancel(); return TRUE; }
        if (id == IDOK) {
            if (form_edited) {
                const int choice = MessageBoxW(dialog,
                    tr(L"SectionSavePending", L"Add the current edit to the list before saving to the song?").c_str(),
                    tr(L"EditSections", L"Sections").c_str(), MB_YESNOCANCEL | MB_DEFBUTTON3 | MB_ICONQUESTION);
                if (choice == IDCANCEL || (choice == IDYES && !StoreMark())) return TRUE;
            }
            SaveTag();
            return TRUE;
        }
        if (id==Store) { StoreMark(); return TRUE; }
        if (id==Remove) {
            if (editing) draft.erase(*editing);
            ClearEditor();
            Refresh();
            return TRUE;
        }
        if (id==Preview) {
            if (!editing) {
                Notice(L"SectionSelectFirst",L"Add or select a marker to preview it.");
            } else {
                previewed=true;
                if (!plugin.PreviewSection(song.id,*editing,draft))
                    Notice(L"SectionPreviewFailed",L"Play the selected song before previewing a marker.");
            }
            return TRUE;
        }
        if (id==Import || id==Export) { Transfer(id==Export); return TRUE; }
        return FALSE;
    }
};
}

void EditLyricSections(HWND owner, AimpLyricPlugin& plugin, const LyricsWindow& lyrics,
                       const SongEntry& song,
                       std::function<std::wstring(const wchar_t*, const wchar_t*)> translate) {
    const INITCOMMONCONTROLSEX controls{sizeof(INITCOMMONCONTROLSEX), ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&controls);
    struct alignas(DWORD) {
        DLGTEMPLATE dialog;
        WORD menu, window_class, title;
    } layout{};
    layout.dialog.style=WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
    layout.dialog.cx=318;
    layout.dialog.cy=327;
    SectionDialog editor(plugin,lyrics,song,translate);
    const auto result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.dialog,owner,
                                              SectionDialog::Proc,reinterpret_cast<LPARAM>(&editor));
    if (result!=IDOK && editor.previewed) plugin.RestoreSectionPreview(song.id);
    editor.RestorePlayback();
}
