#include "section_dialog.h"

#include "plugin.h"
#include <algorithm>
#include <commdlg.h>
#include <iomanip>
#include <limits>
#include <regex>
#include <sstream>

namespace {
enum ControlId { Marks = 100, CueTime, SectionName, Mode, Capture, NewMark, Store, Remove, Preview, Import, Export, LyricList, OpenLrc };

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
        const auto existing = plugin.GetSongStyles().sections.find(song.id);
        if (existing != plugin.GetSongStyles().sections.end()) draft = existing->second;
        choices.emplace_back(L"", tr(L"SectionDefaultMode", L"Use style default"));
        for (const auto* pack : {&lyrics.GetEffects().Builtin(), &lyrics.GetEffects().Imported()})
            for (const auto& display : pack->displays)
                choices.emplace_back(display.info.id, display.info.translation_key == L"-"
                    ? display.info.name : tr(display.info.translation_key.c_str(), display.info.name.c_str()));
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
        if (message == WM_CLOSE) {
            EndDialog(window, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }

    AimpLyricPlugin& plugin;
    SongEntry song;
    LyricSections draft;
    bool previewed = false;

private:
    std::function<std::wstring(const wchar_t*, const wchar_t*)> tr;
    HWND dialog = nullptr;
    std::vector<std::pair<std::wstring, std::wstring>> choices;
    std::vector<int> rows;
    std::vector<LyricLine> lyric_rows;
    std::optional<int> editing;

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

    void Init() {
        SetWindowTextW(dialog,tr(L"EditSections",L"Sections").c_str());
        auto heading = song.label.empty() ? song.id : song.label;
        Add(L"STATIC", heading, SS_PATHELLIPSIS, 0, 8,8,302,11);
        Add(L"STATIC",tr(L"SectionLyrics",L"Lyrics (select a line to mark it)"),0,0,8,22,222,11);
        Button(L"SectionOpenLrc",L"Open LRC",OpenLrc,237,19,73);
        Add(L"LISTBOX",L"",WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
            LyricList,8,37,302,63,WS_EX_CLIENTEDGE);
        Add(L"STATIC",tr(L"SectionTime",L"Start (mm:ss.mmm)"),0,0,8,105,94,11);
        Add(L"EDIT",L"",WS_TABSTOP | ES_AUTOHSCROLL,CueTime,8,118,94,15,WS_EX_CLIENTEDGE);
        SendDlgItemMessageW(dialog,CueTime,EM_SETLIMITTEXT,16,0);
        Add(L"STATIC",tr(L"SectionName",L"Section name"),0,0,110,105,200,11);
        Add(L"EDIT",L"",WS_TABSTOP | ES_AUTOHSCROLL,SectionName,110,118,200,15,WS_EX_CLIENTEDGE);
        SendDlgItemMessageW(dialog,SectionName,EM_SETLIMITTEXT,120,0);
        Add(L"STATIC",tr(L"SectionMode",L"Line transition"),0,0,8,138,96,11);
        Add(L"COMBOBOX",L"",WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
            Mode,110,136,200,100);
        for (const auto& choice : choices)
            SendDlgItemMessageW(dialog,Mode,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(choice.second.c_str()));
        Button(L"SectionCapture",L"Current lyric",Capture,8,156,64);
        Button(L"SectionNew",L"New",NewMark,76,156,55);
        Button(L"SectionStore",L"Add / Update",Store,135,156,64);
        Button(L"DeleteSavedStyle",L"Delete",Remove,203,156,50);
        Button(L"SectionPreview",L"Preview",Preview,257,156,53);
        Add(L"STATIC",tr(L"SectionSavedMarks",L"Section markers"),0,0,8,178,302,11);
        Add(L"LISTBOX",L"",WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
            Marks,8,191,302,61,WS_EX_CLIENTEDGE);
        Button(L"ImportStyle",L"Import",Import,8,261,58);
        Button(L"ExportStyle",L"Export",Export,70,261,58);
        Button(L"SectionSave",L"Save",IDOK,190,261,58);
        Button(L"SectionCancel",L"Cancel",IDCANCEL,252,261,58);
        Refresh();
        SetDlgItemTextW(dialog,CueTime,L"00:00.000");
        SendDlgItemMessageW(dialog,Mode,CB_SETCURSEL,0,0);
        PopulateLyrics(plugin.LoadSectionLyrics(song.id));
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
        if (draft.count(time)) {
            Refresh(time);
            SelectRow();
            return;
        }
        editing.reset();
        SendDlgItemMessageW(dialog,Marks,LB_SETCURSEL,-1,0);
        SetDlgItemTextW(dialog,CueTime,TimeText(time).c_str());
        SetDlgItemTextW(dialog,SectionName,lyric.substr(0,120).c_str());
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

    std::wstring Text(int id) {
        wchar_t value[121]{};
        GetDlgItemTextW(dialog,id,value,static_cast<int>(std::size(value)));
        return value;
    }

    bool EnsureChoice(const std::wstring& effect) const {
        return std::any_of(choices.begin(),choices.end(),[&](const auto& choice) { return choice.first==effect; });
    }

    void Refresh(std::optional<int> pick = {}) {
        rows.clear();
        SendDlgItemMessageW(dialog,Marks,LB_RESETCONTENT,0,0);
        for (const auto& [time, mark] : draft) {
            const auto choice=std::find_if(choices.begin(),choices.end(),
                [&](const auto& item){return item.first==mark.display_effect;});
            auto label=TimeText(time)+L"    "+mark.label+L"    "+(choice==choices.end()?mark.display_effect:choice->second);
            SendDlgItemMessageW(dialog,Marks,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
            if (pick && time==*pick) SendDlgItemMessageW(dialog,Marks,LB_SETCURSEL,rows.size(),0);
            rows.push_back(time);
        }
    }

    void SelectRow() {
        const auto index=SendDlgItemMessageW(dialog,Marks,LB_GETCURSEL,0,0);
        if (index<0 || static_cast<size_t>(index)>=rows.size()) return;
        editing=rows[index];
        const auto& mark=draft.at(*editing);
        SetDlgItemTextW(dialog,CueTime,TimeText(*editing).c_str());
        SetDlgItemTextW(dialog,SectionName,mark.label.c_str());
        const auto choice=std::find_if(choices.begin(),choices.end(),
            [&](const auto& item){return item.first==mark.display_effect;});
        SendDlgItemMessageW(dialog,Mode,CB_SETCURSEL,choice==choices.end()?-1:choice-choices.begin(),0);
    }

    bool StoreMark() {
        const auto time=ReadTime(Text(CueTime));
        const auto index=SendDlgItemMessageW(dialog,Mode,CB_GETCURSEL,0,0);
        if (!time || index<0 || static_cast<size_t>(index)>=choices.size()) {
            Notice(L"SectionInvalid",L"Enter a time such as 01:12.400 and choose a transition.");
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
        draft[*time]={TrimStyleText(Text(SectionName)),choices[index].first};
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
            if (!EnsureChoice(section.display_effect)) {
                MessageBoxW(dialog,(tr(L"SectionMissingMode",L"Import this transition first: ") +
                    section.display_effect).c_str(),tr(L"EditSections",L"Sections").c_str(),MB_OK | MB_ICONWARNING);
                return;
            }
        }
        if (!draft.empty() && MessageBoxW(dialog,tr(L"SectionReplace",L"Replace this song's section markers?").c_str(),
                tr(L"EditSections",L"Sections").c_str(),MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION)!=IDYES) return;
        draft=std::move(incoming);
        editing.reset();
        Refresh();
    }

    INT_PTR Command(int id,int event) {
        if (id==LyricList && event==LBN_SELCHANGE) {
            const auto index=SendDlgItemMessageW(dialog,LyricList,LB_GETCURSEL,0,0);
            if (index>=0 && static_cast<size_t>(index)<lyric_rows.size()) {
                const auto& line=lyric_rows[index];
                FillCue(line.time_ms,line.text);
            }
            return TRUE;
        }
        if (id==OpenLrc) { ChooseLrc(); return TRUE; }
        if (id==Marks && event==LBN_SELCHANGE) { SelectRow(); return TRUE; }
        if (id==IDCANCEL) { EndDialog(dialog,IDCANCEL); return TRUE; }
        if (id==IDOK) { EndDialog(dialog,IDOK); return TRUE; }
        if (id==Capture) {
            std::wstring lyric;
            const int time=plugin.CurrentSectionCue(song.id,&lyric);
            if (time<0) {
                Notice(L"SectionNeedPlaying",L"Play the selected song and wait for a timed lyric line.");
                return TRUE;
            }
            FillCue(time,lyric);
            return TRUE;
        }
        if (id==NewMark) {
            editing.reset();
            SendDlgItemMessageW(dialog,Marks,LB_SETCURSEL,-1,0);
            SetDlgItemTextW(dialog,CueTime,L"00:00.000");
            SetDlgItemTextW(dialog,SectionName,L"");
            SendDlgItemMessageW(dialog,Mode,CB_SETCURSEL,0,0);
            SetFocus(GetDlgItem(dialog,CueTime));
            return TRUE;
        }
        if (id==Store) { StoreMark(); return TRUE; }
        if (id==Remove) {
            if (editing) draft.erase(*editing);
            editing.reset();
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
    struct alignas(DWORD) {
        DLGTEMPLATE dialog;
        WORD menu, window_class, title;
    } layout{};
    layout.dialog.style=WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
    layout.dialog.cx=318;
    layout.dialog.cy=283;
    SectionDialog editor(plugin,lyrics,song,translate);
    const auto result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.dialog,owner,
                                              SectionDialog::Proc,reinterpret_cast<LPARAM>(&editor));
    if (result==IDOK) {
        auto styles=plugin.GetSongStyles();
        if (editor.draft.empty()) styles.sections.erase(song.id);
        else styles.sections.insert_or_assign(song.id,std::move(editor.draft));
        if (plugin.ReplaceSongStyles(std::move(styles))) return;
        MessageBoxW(owner,translate(L"StyleSaveFailed",L"The style settings could not be saved.").c_str(),
            translate(L"EditSections",L"Sections").c_str(),MB_OK | MB_ICONERROR);
    }
    if (editor.previewed) plugin.RestoreSectionPreview(song.id);
}
