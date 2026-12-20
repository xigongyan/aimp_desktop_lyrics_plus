#include "options_frame.h"
#include "online_bundle_browser.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <filesystem>
#include <wrl/client.h>
#include "font_dialog.h"
#include "plugin.h"
#include "section_dialog.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <sstream>
#include <iomanip>
#include <cstdlib>

// Preset color schemes, sourced from the Corel TecColors .fill presets.
// Per fill, the stop with the higher HSV value (brightness) is color1; the
// Mango Yellow pair is intentionally kept in its original gradient order.
const LyricColorPreset kLyricColorPresets[] = {
    { L"Ringo Red",       {1.0f, 0.5882f, 0.5647f, 1.0f}, {0.9059f, 0.2275f, 0.2314f, 1.0f} },
    { L"Meow-dad Orange", {1.0f, 0.7882f, 0.5098f, 1.0f}, {0.9216f, 0.5137f, 0.1569f, 1.0f} },
    { L"Mango Yellow",    {0.9804f, 0.9412f, 0.8431f, 1.0f}, {1.0f, 0.8000f, 0.0000f, 1.0f} },
    { L"Vanilla Green",   {0.8902f, 1.0000f, 0.5451f, 1.0f}, {0.2157f, 0.7686f, 0.0314f, 1.0f} },
    { L"DeepSeek Blue",   {0.4196f, 0.6314f, 0.7843f, 1.0f}, {0.3059f, 0.3922f, 0.6667f, 1.0f} },
    { L"ZTMY Purple",     {0.8588f, 0.5451f, 0.8784f, 1.0f}, {0.3569f, 0.2745f, 0.6549f, 1.0f} },
};
const int kLyricPresetCount = 6;

namespace {
constexpr UINT_PTR kBundleAnalysisDropSubclass = 2;

enum SongStyleControl {
    StyleName, SaveStyle, SavedLabel, SavedStyle, EditStyleButton, DeleteStyle, ExportStyle,
    DefaultLabel, DefaultStyle, SearchSongLabel, SearchSong, RefreshSongs, AssignmentLabel, AssignedStyle, EditSections,
    ExportBundleReference, WriteSongBundle, RetrySongBundle, AutoSongBundles, SongBundleNotice,
    SongSettingsHeading, StyleLibraryHeading
};

struct SongStyleCaption {
    const wchar_t* key;
    const wchar_t* english;
};

constexpr SongStyleCaption kSongCaptions[] = {
    {L"SongStyleName", L"Style name"}, {L"SaveStyleAs", L"Save Current Style As"},
    {}, {}, {L"EditSavedStyle", L"Edit"},
    {L"DeleteSavedStyle", L"Delete"},
    {L"ExportStyle", L"Export"}, {L"DefaultSongStyle", L"Default style"}, {},
    {L"SearchSong", L"Music"}, {}, {L"RefreshSongs", L"Refresh"},
    {L"AssignedSongStyle", L"Style"}, {}, {L"EditSections", L"Sections"},
    {L"ExportBundleReference", L"Export Bundle Reference"},
    {L"WriteSongBundle", L"Write to Song"}, {L"RetrySongBundle", L"Retry Download"},
    {L"AutoSongBundles", L"Auto-download missing song bundles"}, {},
    {L"SongSettingsHeading", L"Song settings"}, {L"StyleLibraryHeading", L"Style library"}
};

int SelectedItem(IAIMPUIWinControl* control) {
    int index = -1;
    if (control) control->GetValueAsInt32(AIMPUI_COMBOBOX_PROPID_ITEMINDEX, &index);
    return index;
}
}


// ---- IUnknown --------------------------------------------------------------

OptionsFrame::OptionsFrame(IAIMPCore* core, AimpLyricPlugin* plugin, LyricsWindow* lyrics)
    : m_core(core), m_plugin(plugin), m_lyrics(lyrics) {
    m_core->AddRef();
    // Query MUI here so GetName()/Tr() work even before CreateFrame.
    m_core->QueryInterface(IID_IAIMPServiceMUI, (void**)&m_mui);
}

OptionsFrame::~OptionsFrame() {
    auto rel = [](IUnknown** p) { if (*p) { (*p)->Release(); *p = nullptr; } };
    rel((IUnknown**)&m_font_sz);
    rel((IUnknown**)&m_opacity); rel((IUnknown**)&m_pin); rel((IUnknown**)&m_lock);
    rel((IUnknown**)&m_show_trans);
    rel((IUnknown**)&m_show_background);
    rel((IUnknown**)&m_background_opacity);
    for (auto& input : m_lyric_colors) input.ReleaseControls();
    for (auto& label : m_gradient_labels) rel((IUnknown**)&label);
    for (auto& edit : m_gradient_midpoints) rel((IUnknown**)&edit);
    m_background_color.ReleaseControls();
    rel((IUnknown**)&m_btn_font);
    rel((IUnknown**)&m_lbl_size);
    rel((IUnknown**)&m_lbl_opacity); rel((IUnknown**)&m_lbl_opacity_val); rel((IUnknown**)&m_row_opacity);
    rel((IUnknown**)&m_opacity_next);
    rel((IUnknown**)&m_lbl_opacity_next); rel((IUnknown**)&m_lbl_opacity_next_val); rel((IUnknown**)&m_row_opacity_next);
    rel((IUnknown**)&m_row_colors); rel((IUnknown**)&m_row_colors_end);
    rel((IUnknown**)&m_row_checks);
    rel((IUnknown**)&m_row_window_checks);
    rel((IUnknown**)&m_dock_font); rel((IUnknown**)&m_lbl_dock_font); rel((IUnknown**)&m_row_dock_font);
    rel((IUnknown**)&m_dock); rel((IUnknown**)&m_row_dock);
    rel((IUnknown**)&m_row_background); rel((IUnknown**)&m_row_background_opacity);
    rel((IUnknown**)&m_lbl_background_opacity);
    rel((IUnknown**)&m_lbl_background_opacity_val);
    rel((IUnknown**)&m_gb_font); rel((IUnknown**)&m_gb_disp);
    rel((IUnknown**)&m_gb_color);
    rel((IUnknown**)&m_gb_window);
    rel((IUnknown**)&m_gb_window_behavior);
    rel((IUnknown**)&m_gb_about);
    rel((IUnknown**)&m_lbl_about);
    rel((IUnknown**)&m_lbl_bundle_guide);
    rel((IUnknown**)&m_lbl_bundle_authoring);
    rel((IUnknown**)&m_gb_bundle_authoring);
    rel((IUnknown**)&m_lbl_disclaimer);
    rel((IUnknown**)&m_gb_disclaimer);
    rel((IUnknown**)&m_row_footer);
    rel((IUnknown**)&m_lbl_src);
    rel((IUnknown**)&m_tab_window); rel((IUnknown**)&m_tab_styles);
    rel((IUnknown**)&m_display_mode);
    rel((IUnknown**)&m_highlight);
    rel((IUnknown**)&m_glyph_reveal);
    rel((IUnknown**)&m_glyph_reveal_label);
    rel((IUnknown**)&m_glow);
    rel((IUnknown**)&m_import_display);
    rel((IUnknown**)&m_import_reveal);
    rel((IUnknown**)&m_delete_display);
    rel((IUnknown**)&m_delete_reveal);
    for (auto& input : m_glow_colors) input.ReleaseControls();
    for (auto*& control : m_glow_range_labels) rel((IUnknown**)&control);
    for (auto*& control : m_glow_ranges) rel((IUnknown**)&control);
    rel((IUnknown**)&m_display_mode_label);
    rel((IUnknown**)&m_lyric_display_group);
    ReleaseSongStyleControls();
    rel((IUnknown**)&m_tab_about); rel((IUnknown**)&m_page_control);
    if (m_form) { static_cast<IUnknown*>(m_form)->Release(); m_form = nullptr; }
    rel((IUnknown**)&m_ui_svc);
    rel((IUnknown**)&m_mui);
    rel((IUnknown**)&m_opt_svc);
    m_core->Release();
}

HRESULT OptionsFrame::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IAIMPOptionsDialogFrame)
        { *ppv = static_cast<IAIMPOptionsDialogFrame*>(this); AddRef(); return S_OK; }
    *ppv = nullptr; return E_NOINTERFACE;
}
ULONG OptionsFrame::AddRef()  { return InterlockedIncrement(&m_ref); }
ULONG OptionsFrame::Release() {
    LONG r = InterlockedDecrement(&m_ref); if (r == 0) delete this; return r;
}

// ---- helpers ---------------------------------------------------------------

IAIMPString* OptionsFrame::S(const wchar_t* s) {
    IAIMPString* str = nullptr;
    m_core->CreateObject(IID_IAIMPString, (void**)&str);
    if (str) str->SetData((TChar*)s, (int)wcslen(s));
    return str;
}

static void top_ctl(IUnknown* c, int w, int h, int marginTop = 0, int horizontalMargin = 0) {
    TAIMPUIControlPlacement pl = {};
    pl.Alignment = ualTop;
    pl.AlignmentMargins = {horizontalMargin, marginTop, horizontalMargin, 0};
    pl.Bounds.right = w; pl.Bounds.bottom = h;
    ((IAIMPUIControl*)c)->SetPlacement(pl);
}
// A control inside a row panel: ualLeft stacks it right of its neighbours,
// AlignmentMargins provide the spacing (no absolute coordinates). Symmetric
// top/bottom margins can center controls of different heights in one row.
static void left_ctl(IUnknown* c, int w, int h, int marginLeft = 0,
                     int marginTop = 0, int marginBottom = 0) {
    TAIMPUIControlPlacement pl = {};
    pl.Alignment = ualLeft;
    pl.AlignmentMargins.left = marginLeft;
    pl.AlignmentMargins.top = marginTop;
    pl.AlignmentMargins.bottom = marginBottom;
    pl.Bounds.right = w; pl.Bounds.bottom = h;
    ((IAIMPUIControl*)c)->SetPlacement(pl);
}
// Right-aligned inside a row panel (e.g. the size spin, the percentage label).
static void right_ctl(IUnknown* c, int w, int h, int marginRight = 0,
                      int marginTop = 0, int marginBottom = 0) {
    TAIMPUIControlPlacement pl = {};
    pl.Alignment = ualRight;
    pl.AlignmentMargins.right = marginRight;
    pl.AlignmentMargins.top = marginTop;
    pl.AlignmentMargins.bottom = marginBottom;
    pl.Bounds.right = w; pl.Bounds.bottom = h;
    ((IAIMPUIControl*)c)->SetPlacement(pl);
}
// Fills all free horizontal space (Qt "Horizontal Expanding") - the slider
// grows with the row width instead of having a fixed short width.
static void fill_ctl(IUnknown* c, int marginLeft = 0, int marginRight = 0, int marginTop = 0) {
    TAIMPUIControlPlacement pl = {};
    pl.Alignment = ualClient;
    pl.AlignmentMargins.left = marginLeft;
    pl.AlignmentMargins.right = marginRight;
    pl.AlignmentMargins.top = marginTop;
    ((IAIMPUIControl*)c)->SetPlacement(pl);
}

// Reads a translated string from the merged localization.
std::wstring OptionsFrame::Tr(const wchar_t* key, const wchar_t* fallback) {
    if (!m_mui) return fallback;
    std::wstring path = L"aimp.desktop.lyric\\";
    path += key;
    IAIMPString* p = S(path.c_str());
    IAIMPString* v = nullptr;
    std::wstring out;
    if (p && SUCCEEDED(m_mui->GetValue(p, &v)) && v) {
        out.assign(v->GetData(), v->GetLength());
        v->Release();
    }
    if (p) p->Release();
    return out.empty() ? std::wstring(fallback) : out;
}

void OptionsFrame::ColorInput::ReleaseControls() {
    if (label) label->Release();
    if (edit) edit->Release();
    label = nullptr;
    edit = nullptr;
}

static bool ParseRgb(std::wstring_view text, D2D1_COLOR_F& color) {
    if (!text.empty() && text.front() == L'#') text.remove_prefix(1);
    if (text.size() != 6) return false;
    unsigned rgb = 0;
    for (wchar_t ch : text) {
        unsigned digit;
        if (ch >= L'0' && ch <= L'9') digit = ch - L'0';
        else if (ch >= L'A' && ch <= L'F') digit = ch - L'A' + 10;
        else if (ch >= L'a' && ch <= L'f') digit = ch - L'a' + 10;
        else return false;
        rgb = (rgb << 4) | digit;
    }
    color = {((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f,
             (rgb & 255) / 255.0f, color.a};
    return true;
}

void OptionsFrame::SetLyricColors(const LyricTheme& theme) {
    const D2D1_COLOR_F colors[] = {theme.text_current, theme.text_current_end, theme.outline,
                                  theme.text_next, theme.text_next_end, theme.outline_next};
    for (int i = 0; i < 6; ++i) m_lyric_colors[i].color = colors[i];
    RefreshColorInputs();
}

void OptionsFrame::SetGradientMidpoints(const LyricTheme& theme) {
    const int values[] = {theme.unplayed_gradient_midpoint, theme.played_gradient_midpoint};
    for (int i = 0; i < 2; ++i) {
        if (m_gradient_midpoints[i])
            m_gradient_midpoints[i]->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_VALUE, values[i]);
    }
}

void OptionsFrame::RefreshColorInputs() {
    for (auto& input : m_lyric_colors) RefreshColorInput(input);
}

void OptionsFrame::RefreshColorInput(ColorInput& input) {
    if (input.edit) {
        wchar_t hex[8] = {};
        if (!input.allow_empty || input.color.a != 0.0f)
            swprintf(hex, 8, L"#%02X%02X%02X",
                 static_cast<unsigned>(std::lround(input.color.r * 255)),
                 static_cast<unsigned>(std::lround(input.color.g * 255)),
                 static_cast<unsigned>(std::lround(input.color.b * 255)));
        IAIMPString* text = S(hex);
        m_refreshing_color_inputs = true;
        input.edit->SetValueAsObject(AIMPUI_BASEEDIT_PROPID_TEXT, text);
        m_refreshing_color_inputs = false;
        text->Release();
    }
}

void OptionsFrame::CreateColorInput(IAIMPUIWinControl* parent, const wchar_t* name,
                                    ColorInput& input, int edit_width,
                                    int left_margin) {
    IAIMPString* edit_id = S((std::wstring(name) + L"_rgb").c_str());
    input.events.cb = [this, &input](IUnknown*) {
        OnColorInputChanged(input);
    };
    m_ui_svc->CreateControl(m_form, parent, edit_id, &input.events,
                            IID_IAIMPUIEdit, (void**)&input.edit);
    edit_id->Release();
    if (input.edit) {
        input.edit->SetValueAsInt32(AIMPUI_BASEEDIT_PROPID_MAXLENGTH, 7);
        left_ctl(input.edit, edit_width, 24, left_margin, 1);
    }
}

void OptionsFrame::OnColorInputChanged(ColorInput& input) {
    if (m_refreshing_color_inputs || !input.edit) return;
    IAIMPString* text = nullptr;
    input.edit->GetValueAsObject(AIMPUI_BASEEDIT_PROPID_TEXT, IID_IAIMPString, (void**)&text);
    const auto value = text ? std::wstring_view(text->GetData(), text->GetLength())
                            : std::wstring_view{};
    D2D1_COLOR_F color = input.color;
    bool valid = false;
    if (input.allow_empty && value.empty()) {
        color = {};
        valid = true;
    } else {
        if (input.allow_empty) color.a = 1.0f;
        valid = ParseRgb(value, color);
    }
    if (text) text->Release();
    if (!valid || (color.r == input.color.r && color.g == input.color.g &&
                   color.b == input.color.b && color.a == input.color.a))
        return;
    input.color = color;
    NotifyChanged();
}

void OptionsFrame::UpdateOpacityLabel() {
    if (!m_lbl_opacity_val || !m_opacity) return;
    int v = 0;
    if (SUCCEEDED(m_opacity->GetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUE, &v))) {
        wchar_t buf[16];
        swprintf(buf, 16, L"%d%%", v);
        m_lbl_opacity_val->SetValueAsObject(AIMPUI_LABEL_PROPID_TEXT, S(buf));
    }
}

void OptionsFrame::UpdateOpacityNextLabel() {
    if (!m_lbl_opacity_next_val || !m_opacity_next) return;
    int v = 0;
    if (SUCCEEDED(m_opacity_next->GetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUE, &v))) {
        wchar_t buf[16];
        swprintf(buf, 16, L"%d%%", v);
        m_lbl_opacity_next_val->SetValueAsObject(AIMPUI_LABEL_PROPID_TEXT, S(buf));
    }
}

void OptionsFrame::UpdateBackgroundOpacityLabel() {
    if (!m_lbl_background_opacity_val || !m_background_opacity) return;
    int v = 0;
    if (SUCCEEDED(m_background_opacity->GetValueAsInt32(
            AIMPUI_SLIDER_PROPID_VALUE, &v))) {
        wchar_t buf[16];
        swprintf(buf, 16, L"%d%%", v);
        m_lbl_background_opacity_val->SetValueAsObject(
            AIMPUI_LABEL_PROPID_TEXT, S(buf));
    }
}

// ---- notify AIMP that the page is modified --------------------------------

void OptionsFrame::NotifyChanged() {
    if (m_opt_svc) m_opt_svc->FrameModified(this);
}

// ---- apply -----------------------------------------------------------------

// Copies the controls' current values into the theme and persists.
// Called only from the SAVE notification (Apply / OK buttons).
LyricTheme OptionsFrame::ReadStyle() {
    LyricTheme t = m_editor_source;
    int v = 0;
    // Size always comes from the spin (the font dialog transfers its pick there).
    if (m_font_sz && SUCCEEDED(m_font_sz->GetValueAsInt32(AIMPUI_SPINEDIT_PROPID_VALUE, &v)) && v >= 8 && v <= 72) {
        t.font_size_current = (float)v * 1.2f;
        t.font_size_normal  = (float)v;
    }
    // Name/style come from the font dialog pick.
    if (m_btn_font) {
        t.font_name   = m_font_name;
        t.font_weight = m_font_weight;
        t.font_style = m_font_style;
        t.font_face_label = m_font_face_label;
    }
    t.text_current = m_lyric_colors[0].color;
    t.text_current_end = m_lyric_colors[1].color;
    t.outline = m_lyric_colors[2].color;
    t.text_next = m_lyric_colors[3].color;
    t.text_next_end = m_lyric_colors[4].color;
    t.outline_next = m_lyric_colors[5].color;
    int* midpoints[] = {&t.unplayed_gradient_midpoint, &t.played_gradient_midpoint};
    for (int i = 0; i < 2; ++i) {
        if (m_gradient_midpoints[i] && SUCCEEDED(m_gradient_midpoints[i]->GetValueAsInt32(
                AIMPUI_SPINEDIT_PROPID_VALUE, &v)))
            *midpoints[i] = std::clamp(v, 1, 99);
    }
    t.color_scheme = kLyricCustomIndex;
    if (m_show_background && SUCCEEDED(m_show_background->GetValueAsInt32(
            AIMPUI_CHECKBOX_PROPID_STATE, &v)))
        t.background_enabled = (v != 0);
    if (m_background_color.edit)
        t.background = m_background_color.color;
    if (m_background_opacity && SUCCEEDED(m_background_opacity->GetValueAsInt32(
            AIMPUI_SLIDER_PROPID_VALUE, &v)))
        t.background.a = v / 100.0f;
    // Opacity is applied LAST so a picked color never freezes the alpha
    // (the outline's alpha follows the slider just like the text does).
    if (m_opacity && SUCCEEDED(m_opacity->GetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUE, &v))) {
        float a = v / 100.0f;
        t.text_current.a = a;
        t.text_current_end.a = a;
        t.outline.a      = a * 0.75f;
    }
    if (m_opacity_next && SUCCEEDED(m_opacity_next->GetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUE, &v))) {
        t.text_next.a = v / 100.0f;
        t.text_next_end.a = t.text_next.a;
        t.outline_next.a = t.text_next.a * 0.75f;
    }
    ApplyEffects(t);
    t.custom_text_current = t.text_current;
    t.custom_text_current_end = t.text_current_end;
    t.custom_text_next = t.text_next;
    t.custom_text_next_end = t.text_next_end;
    return t;
}

void OptionsFrame::Apply() {
    if (!m_lyrics) return;
    const auto t = ReadStyle();
    m_editor_source = t;
    if (!m_plugin) {
        m_lyrics->SetTheme(t);
    } else if (m_editing_style.empty()) {
        m_plugin->SetBaseTheme(t);
    } else {
        auto styles = m_plugin->GetSongStyles();
        styles.themes.insert_or_assign(m_editing_style, t);
        if (!m_plugin->ReplaceSongStyles(std::move(styles))) {
            const HWND owner = m_form ? m_form->GetHandle() : nullptr;
            MessageBoxW(owner, Tr(L"StyleSaveFailed", L"The style settings could not be saved.").c_str(),
                        Tr(L"TabSongStyles", L"Song Styles").c_str(), MB_OK | MB_ICONERROR);
            return;
        }
    }
    m_background_color.color = t.background;
    RefreshColorInput(m_background_color);
    SetLyricColors(t);
    ApplyWindowBehavior();
    if (m_show_trans) {
        int v = 0;
        if (SUCCEEDED(m_show_trans->GetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, &v)))
            m_lyrics->SetShowTranslation(v != 0, true);
    }
    if (m_lyrics->OnSettingsChanged)
        m_lyrics->OnSettingsChanged();
}

void OptionsFrame::ApplyWindowBehavior() {
    if (!m_lyrics) return;
    int v = 0;
    if (m_pin && SUCCEEDED(m_pin->GetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, &v)))
        m_lyrics->SetPinned(v != 0);
    if (m_lock && SUCCEEDED(m_lock->GetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, &v)))
        m_lyrics->SetLocked(v != 0);
    if (m_dock_font && SUCCEEDED(m_dock_font->GetValueAsInt32(AIMPUI_SPINEDIT_PROPID_VALUE, &v)))
        m_lyrics->SetDockFontSize(v);
    if (m_dock && SUCCEEDED(m_dock->GetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, &v)))
        m_lyrics->SetDocked(v != 0);
}

// ---- control (re)initialization -------------------------------------------

// Reads the current (config-loaded) theme back into the controls.
void OptionsFrame::InitControls() {
    if (!m_lyrics) return;
    EditStyle(m_plugin ? m_plugin->ActiveStyleName() : L"", m_lyrics->GetTheme());
    if (m_pin) m_pin->SetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE,
        m_lyrics->IsPinned() ? AIMPUI_CHECKSTATE_CHECKED : AIMPUI_CHECKSTATE_UNCHECKED);
    if (m_lock) m_lock->SetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE,
        m_lyrics->IsLocked() ? AIMPUI_CHECKSTATE_CHECKED : AIMPUI_CHECKSTATE_UNCHECKED);
    if (m_dock_font) m_dock_font->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_VALUE,
        m_lyrics->DockFontSize());
    if (m_dock) m_dock->SetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE,
        m_lyrics->IsDocked() ? AIMPUI_CHECKSTATE_CHECKED : AIMPUI_CHECKSTATE_UNCHECKED);
    if (m_show_trans) m_show_trans->SetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE,
        m_lyrics->IsShowTranslation() ? AIMPUI_CHECKSTATE_CHECKED : AIMPUI_CHECKSTATE_UNCHECKED);
}

void OptionsFrame::InitStyleControls(const LyricTheme& t) {
    m_editor_source = t;
    if (m_font_sz) m_font_sz->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_VALUE, (int)t.font_size_normal);
    if (m_opacity) m_opacity->SetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUE, (int)std::lround(t.text_current.a * 100));
    UpdateOpacityLabel();
    if (m_opacity_next) m_opacity_next->SetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUE, (int)std::lround(t.text_next.a * 100));
    UpdateOpacityNextLabel();
    if (m_show_background) m_show_background->SetValueAsInt32(
        AIMPUI_CHECKBOX_PROPID_STATE,
        t.background_enabled ? AIMPUI_CHECKSTATE_CHECKED : AIMPUI_CHECKSTATE_UNCHECKED);
    if (m_background_opacity) m_background_opacity->SetValueAsInt32(
        AIMPUI_SLIDER_PROPID_VALUE, (int)(t.background.a * 100));
    UpdateBackgroundOpacityLabel();

    SetLyricColors(t);
    SetGradientMidpoints(t);
    m_background_color.color = t.background;
    RefreshColorInput(m_background_color);
    m_font_name  = t.font_name;
    m_font_weight = t.font_weight;
    m_font_style = t.font_style;
    m_font_face_label = t.font_face_label;
    InitEffects(t);
    UpdateFontCaption();
}

// Applies translated captions to every control.
void OptionsFrame::InitEffects(const LyricTheme& theme) {
    const auto check = [](IAIMPUIWinControl* control, bool enabled) {
        if (control) control->SetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE,
            enabled ? AIMPUI_CHECKSTATE_CHECKED : AIMPUI_CHECKSTATE_UNCHECKED);
    };
    check(m_highlight, theme.highlight_enabled);
    check(m_glow, theme.glow_enabled);
    RefreshEffectChoices(theme);
    const LyricGlow* glows[] = {&theme.base_glow, &theme.played_glow};
    for (int i = 0; i < 2; ++i) {
        auto& input = m_glow_colors[i];
        input.color = glows[i]->color.value_or(D2D1_COLOR_F{});
        RefreshColorInput(input);
        if (m_glow_ranges[i])
            m_glow_ranges[i]->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_VALUE, glows[i]->radius);
    }
    UpdateEffectsEnabled();
}

void OptionsFrame::ApplyEffects(LyricTheme& theme) {
    const auto check = [](IAIMPUIWinControl* control, bool& enabled) {
        int state = 0;
        if (control && SUCCEEDED(control->GetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, &state)))
            enabled = state == AIMPUI_CHECKSTATE_CHECKED;
    };
    check(m_highlight, theme.highlight_enabled);
    check(m_glow, theme.glow_enabled);
    int value = 0;
    const int display = SelectedItem(m_display_mode);
    if (display >= 0 && display < static_cast<int>(m_display_effect_ids.size()))
        theme.display_mode = m_display_effect_ids[display];
    const int reveal = SelectedItem(m_glyph_reveal);
    if (reveal >= 0 && reveal < static_cast<int>(m_reveal_effect_ids.size()))
        theme.glyph_reveal = m_reveal_effect_ids[reveal];
    LyricGlow* glows[] = {&theme.base_glow, &theme.played_glow};
    for (int i = 0; i < 2; ++i) {
        auto& input = m_glow_colors[i];
        if (input.edit) {
            if (input.color.a > 0.0f) glows[i]->color = input.color;
            else glows[i]->color.reset();
            RefreshColorInput(input);
        }
        if (m_glow_ranges[i] && SUCCEEDED(m_glow_ranges[i]->GetValueAsInt32(
                AIMPUI_SPINEDIT_PROPID_VALUE, &value)))
            glows[i]->radius = std::clamp(value, 0, kMaxGlowRadius);
    }
}

void OptionsFrame::LocalizeEffects() {
    auto caption = [&](IAIMPUIWinControl* control, int prop, const wchar_t* key,
                       const wchar_t* fallback) {
        if (!control) return;
        IAIMPString* value = S(Tr(key, fallback).c_str());
        control->SetValueAsObject(prop, value);
        value->Release();
    };
    caption(m_lyric_display_group, AIMPUI_GROUPBOX_PROPID_CAPTION, L"LyricDisplay", L"Lyric Display");
    caption(m_display_mode_label, AIMPUI_LABEL_PROPID_TEXT, L"DisplayMode", L"Display Mode");
    caption(m_highlight, AIMPUI_CHECKBOX_PROPID_CAPTION, L"EnableHighlight", L"Played Text Highlight");
    caption(m_glow, AIMPUI_CHECKBOX_PROPID_CAPTION, L"EnableGlow", L"Show Glow");
    caption(m_glow_colors[0].label, AIMPUI_LABEL_PROPID_TEXT, L"BaseGlowColor", L"Base Glow Color");
    caption(m_glow_colors[1].label, AIMPUI_LABEL_PROPID_TEXT, L"PlayedGlowColor", L"Played Glow Color");
    for (int i = 0; i < 2; ++i) {
        caption(m_glow_range_labels[i], AIMPUI_LABEL_PROPID_TEXT, L"GlowRange", L"Glow Range");
        caption(m_glow_colors[i].edit, AIMPUI_EDIT_PROPID_TEXTHINT, L"GlowFollowColor", L"Follow Text");
    }

    caption(m_glyph_reveal_label, AIMPUI_LABEL_PROPID_TEXT, L"GlyphRevealStyle", L"Word Highlight Style");
    caption(m_import_display, AIMPUI_BUTTON_PROPID_CAPTION, L"ImportDisplayEffect", L"Import Mode");
    caption(m_import_display, AIMPUI_BUTTON_PROPID_CAPTION, L"ImportStyle", L"Import");
    caption(m_import_reveal, AIMPUI_BUTTON_PROPID_CAPTION, L"ImportStyle", L"Import");
    caption(m_delete_display, AIMPUI_BUTTON_PROPID_CAPTION, L"DeleteSavedStyle", L"Delete");
    caption(m_delete_reveal, AIMPUI_BUTTON_PROPID_CAPTION, L"DeleteSavedStyle", L"Delete");
    auto theme = m_editor_source;
    const int display = SelectedItem(m_display_mode);
    if (display >= 0 && display < static_cast<int>(m_display_effect_ids.size()))
        theme.display_mode = m_display_effect_ids[display];
    const int reveal = SelectedItem(m_glyph_reveal);
    if (reveal >= 0 && reveal < static_cast<int>(m_reveal_effect_ids.size()))
        theme.glyph_reveal = m_reveal_effect_ids[reveal];
    RefreshEffectChoices(theme);
}

void OptionsFrame::RefreshEffectChoices(const LyricTheme& theme) {
    if (!m_lyrics) return;
    const auto& registry = m_lyrics->GetEffects();
    const auto fill = [&](IAIMPUIWinControl* control, const auto& builtin, const auto& imported,
                          const std::wstring& selected, std::vector<std::wstring>& ids) {
        if (!control) return;
        auto* combo = static_cast<IAIMPUIBaseComboBox*>(control);
        combo->BeginUpdate();
        combo->Clear();
        ids.clear();
        const auto add = [&](const auto& effects, bool localize) {
            for (const auto& effect : effects) {
                const auto& info = effect.info;
                const auto label = localize && !info.translation_key.empty()
                    ? Tr(info.translation_key.c_str(), info.name.c_str()) : info.name;
                auto* text = S(label.c_str());
                if (SUCCEEDED(combo->Add(text, 0))) ids.push_back(info.id);
                text->Release();
            }
        };
        add(builtin, true);
        add(imported, false);
        auto found = std::find(ids.begin(), ids.end(), selected);
        if (found == ids.end() && !selected.empty()) {
            const auto label = Tr(L"MissingEffect", L"Unavailable effect") + L" (" + selected + L")";
            auto* text = S(label.c_str());
            if (SUCCEEDED(combo->Add(text, 0))) ids.push_back(selected);
            text->Release();
            found = std::find(ids.begin(), ids.end(), selected);
        }
        combo->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_ITEMINDEX,
            found == ids.end() ? -1 : static_cast<int>(found - ids.begin()));
        combo->EndUpdate();
    };
    fill(m_display_mode, registry.Builtin().displays, registry.Imported().displays,
         theme.display_mode, m_display_effect_ids);
    fill(m_glyph_reveal, registry.Builtin().reveals, registry.Imported().reveals,
         theme.glyph_reveal, m_reveal_effect_ids);
}

void OptionsFrame::ImportEffects(EffectKind kind) {
    if (!m_plugin) return;
    wchar_t path[32768] = {};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = m_form ? m_form->GetHandle() : nullptr;
    dialog.lpstrFilter = L"AIMP Lyric Effects (*.aimpleffects)\0*.aimpleffects\0\0";
    dialog.lpstrDefExt = L"aimpleffects";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST;
    if (!GetOpenFileNameW(&dialog)) return;
    std::wstring error;
    if (!m_plugin->ImportEffects(path, kind, error)) {
        MessageBoxW(dialog.hwndOwner, error.c_str(), Tr(L"ImportEffectPack", L"Import Effect Pack").c_str(),
                    MB_OK | MB_ICONERROR);
        return;
    }
    LocalizeEffects();
}

void OptionsFrame::DeleteEffect(EffectKind kind) {
    if (!m_plugin || !m_lyrics) return;
    const bool display = kind == EffectKind::Display;
    auto* combo = display ? m_display_mode : m_glyph_reveal;
    const auto& ids = display ? m_display_effect_ids : m_reveal_effect_ids;
    const int index = SelectedItem(combo);
    if (index < 0 || index >= static_cast<int>(ids.size())) return;
    const auto& id = ids[index];
    auto remaining = m_lyrics->GetEffects();
    auto effect = display ? remaining.Dependencies(id, L"") : remaining.Dependencies(L"", id);
    const HWND owner = m_form ? m_form->GetHandle() : nullptr;
    const auto title = Tr(L"DeleteSavedStyle", L"Delete");
    if (!remaining.Remove(effect)) {
        MessageBoxW(owner, Tr(L"EffectDeleteCustomOnly", L"Only imported effects can be deleted.").c_str(),
                    title.c_str(), MB_OK | MB_ICONINFORMATION);
        return;
    }
    const auto references = [&](const LyricTheme& theme) {
        return (display ? theme.display_mode : theme.glyph_reveal) == id;
    };
    std::wstring referenced_by;
    if (references(m_plugin->GetBaseTheme()))
        referenced_by += L"\n" + Tr(L"GlobalStyle", L"Global style");
    for (const auto& [name, theme] : m_plugin->GetSongStyles().themes)
        if (references(theme)) referenced_by += L"\n" + name;
    for (const auto& [song, timeline] : m_plugin->GetSongStyles().sections) {
        if (std::any_of(timeline.begin(), timeline.end(), [&](const auto& mark) {
                return (display ? mark.second.display_effect : mark.second.reveal_effect) == id;
            })) {
            referenced_by += L"\n" + Tr(L"EffectUsedBySections", L"Song section markers");
            break;
        }
    }
    if (!referenced_by.empty()) {
        auto message = Tr(L"EffectDeleteInUse", L"This effect cannot be deleted while these styles use it.");
        message += referenced_by;
        MessageBoxW(owner, message.c_str(), title.c_str(), MB_OK | MB_ICONWARNING);
        return;
    }
    if (!m_plugin->ReplaceEffects(std::move(remaining))) {
        MessageBoxW(owner, Tr(L"EffectRemoveFailed", L"AIMP could not save the remaining effects.").c_str(),
                    title.c_str(), MB_OK | MB_ICONERROR);
        return;
    }
    const auto fallback = std::find(ids.begin(), ids.end(),
                                    display ? kDefaultDisplayEffect : kDefaultRevealEffect);
    if (fallback != ids.end())
        combo->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_ITEMINDEX, static_cast<int>(fallback - ids.begin()));
    LocalizeEffects();
}

void OptionsFrame::UpdateEffectsEnabled() {
    int state = 0;
    const bool enabled = m_highlight && SUCCEEDED(m_highlight->GetValueAsInt32(
        AIMPUI_CHECKBOX_PROPID_STATE, &state)) && state == AIMPUI_CHECKSTATE_CHECKED;
    if (m_glyph_reveal) m_glyph_reveal->SetValueAsInt32(AIMPUI_CONTROL_PROPID_ENABLED, enabled);
    if (m_glyph_reveal_label)
        m_glyph_reveal_label->SetValueAsInt32(AIMPUI_CONTROL_PROPID_ENABLED, enabled);
    state = AIMPUI_CHECKSTATE_UNCHECKED;
    const bool glow_enabled = m_glow && SUCCEEDED(m_glow->GetValueAsInt32(
        AIMPUI_CHECKBOX_PROPID_STATE, &state)) && state == AIMPUI_CHECKSTATE_CHECKED;
    for (int i = 0; i < 2; ++i) {
        IAIMPUIWinControl* controls[] = {m_glow_colors[i].label, m_glow_colors[i].edit,
            m_glow_range_labels[i], m_glow_ranges[i]};
        for (auto* control : controls)
            if (control) control->SetValueAsInt32(AIMPUI_CONTROL_PROPID_ENABLED, glow_enabled);
    }
}

void OptionsFrame::ReleaseSongStyleControls() {
    if (m_bundle_analysis_drop_window) {
        DragAcceptFiles(m_bundle_analysis_drop_window, FALSE);
        RemoveWindowSubclass(m_bundle_analysis_drop_window, SongStyleDropProc, kBundleAnalysisDropSubclass);
        m_bundle_analysis_drop_window = nullptr;
    }
    const auto release = [](auto*& control) {
        if (control) control->Release();
        control = nullptr;
    };
    m_bundle_browser.reset();
    m_bundle_online_mode = false;
    m_bundle_mode_events.cb = {};
    release(m_bundle_mode_button);
    release(m_bundle_online_panel);
    release(m_bundle_local_drop_panel);
    DestroyBundleAnalysisTable();
    m_bundle_preview.reset();
    m_bundle_preview_paths.clear();
    m_bundle_preview_id = 0;
    release(m_bundle_preview_hint);
    release(m_bundle_preview_heading);
    release(m_bundle_result_heading);
    release(m_bundle_result_hint);
    m_bundle_preview_name.clear();
    m_bundle_preview_failed = false;
    release(m_bundle_preview_panel);
    release(m_bundle_analysis_open);
    release(m_bundle_analysis_hint);
    release(m_tab_bundle_analysis);
    m_bundle_analysis_open_events.cb = {};
    release(m_bundle_local_import);
    m_bundle_local_import_events.cb = {};
    m_bundle_local_files.clear();
    release(m_song_bundle_notice_row);
    for (auto*& control : m_song_style_controls) {
        if (control) control->Release();
        control = nullptr;
    }
    if (m_tab_song_styles) m_tab_song_styles->Release();
    m_tab_song_styles = nullptr;
    m_songs.clear();
    m_song_search_labels.clear();
    m_song_results.clear();
    m_song_catalogue_loaded = false;
    m_style_names.clear();
}

void OptionsFrame::LocalizeSongStyles() {
    const auto caption = [&](IAIMPUIControl* control, int prop,
                             const wchar_t* key, const wchar_t* english) {
        if (!control) return;
        auto* text = S(Tr(key, english).c_str());
        control->SetValueAsObject(prop, text);
        text->Release();
    };
    caption(m_tab_song_styles, AIMPUI_TABSHEET_PROPID_CAPTION, L"TabSongStyles", L"Song Styles");
    caption(m_tab_bundle_analysis, AIMPUI_TABSHEET_PROPID_CAPTION, L"TabBundleAnalysis", L"Bundles");
    caption(m_bundle_analysis_open, AIMPUI_BUTTON_PROPID_CAPTION, L"BundleChooseFiles", L"Choose Files...");
    UpdateBundleModeCaption();
    caption(m_bundle_result_heading, AIMPUI_LABEL_PROPID_TEXT, L"BundleResultsHeading", L"Check results");
    caption(m_bundle_result_hint, AIMPUI_LABEL_PROPID_TEXT, L"BundleResultsEmpty", L"No results yet.");
    UpdateBundlePreviewLabels();
    if (m_bundle_browser) m_bundle_browser->Localize();
    LocalizeBundleAnalysisTable();
    UpdateLocalBundleImportCaption();
    for (int i = 0; i < static_cast<int>(std::size(kSongCaptions)); ++i) {
        const auto& info = kSongCaptions[i];
        if (!info.key) continue;
        int prop = AIMPUI_BUTTON_PROPID_CAPTION;
        if (i == AutoSongBundles) prop = AIMPUI_CHECKBOX_PROPID_CAPTION;
        if (i == StyleName) prop = AIMPUI_EDIT_PROPID_TEXTHINT;
        if (i == DefaultLabel || i == SearchSongLabel || i == AssignmentLabel ||
            i == SongSettingsHeading || i == StyleLibraryHeading)
            prop = AIMPUI_LABEL_PROPID_TEXT;
        caption(m_song_style_controls[i], prop, info.key, info.english);
    }
    RefreshSongStyles();
}

void OptionsFrame::RefreshSongStyles() {
    if (!m_plugin || !m_tab_song_styles) return;
    m_refreshing_song_styles = true;
    const int previous_style = SelectedItem(m_song_style_controls[SavedStyle]);
    const std::wstring selected_name = previous_style > 0 &&
        previous_style <= static_cast<int>(m_style_names.size()) ? m_style_names[previous_style - 1] : L"";
    const auto& styles = m_plugin->GetSongStyles();
    m_style_names.clear();
    for (const auto& entry : styles.themes) m_style_names.push_back(entry.first);
    if (auto* label = m_song_style_controls[SavedLabel]) {
        auto caption = Tr(L"SavedStylesCount", L"Saved styles (%d)");
        if (const auto number = caption.find(L"%d"); number != std::wstring::npos)
            caption.replace(number, 2, std::to_wstring(m_style_names.size()));
        auto* text = S(caption.c_str());
        label->SetValueAsObject(AIMPUI_LABEL_PROPID_TEXT, text);
        text->Release();
    }
    const auto index_of = [&](const std::wstring& name) {
        const auto found = std::find(m_style_names.begin(), m_style_names.end(), name);
        return found == m_style_names.end() ? -1 : static_cast<int>(found - m_style_names.begin());
    };
    const auto set_items = [&](int id, const std::vector<std::wstring>& items,
                               const std::wstring& first, int selected) {
        auto* combo = static_cast<IAIMPUIBaseComboBox*>(m_song_style_controls[id]);
        if (!combo) return;
        combo->Clear();
        const auto add = [&](const std::wstring& label) {
            auto* text = S(label.c_str());
            combo->Add(text, 0);
            text->Release();
        };
        if (!first.empty()) add(first);
        for (const auto& item : items) add(item);
        combo->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_ITEMINDEX, selected);
    };
    const auto global = Tr(L"GlobalStyle", L"Global style");
    set_items(SavedStyle, m_style_names, global, index_of(selected_name) + 1);
    for (const int id : {DeleteStyle, ExportStyle})
        if (auto* control = m_song_style_controls[id])
            control->SetValueAsInt32(AIMPUI_CONTROL_PROPID_ENABLED, index_of(selected_name) >= 0);
    set_items(DefaultStyle, m_style_names, global,
              index_of(styles.default_style) + 1);
    set_items(AssignedStyle, m_style_names, global, 0);
    m_refreshing_song_styles = false;
    SyncSongAssignment();
}

namespace {
std::wstring ReadSongSearchText(IAIMPUIWinControl* combo) {
    Microsoft::WRL::ComPtr<IAIMPString> text;
    if (combo && SUCCEEDED(combo->GetValueAsObject(AIMPUI_COMBOBOX_PROPID_TEXT, IID_IAIMPString,
            reinterpret_cast<void**>(text.GetAddressOf()))) && text)
        return std::wstring(text->GetData(), text->GetLength());
    return {};
}

std::wstring FoldSongSearchText(std::wstring text) {
    if (!text.empty()) CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}
}

int OptionsFrame::SelectedSong() const {
    auto* combo = m_song_style_controls[SearchSong];
    const int index = SelectedItem(combo);
    if (index < 0 || index >= static_cast<int>(m_song_results.size())) return -1;
    const int song = m_song_results[index];
    return ReadSongSearchText(combo) == m_songs[song].label ? song : -1;
}

void OptionsFrame::SearchSongs(bool reload) {
    auto* combo = static_cast<IAIMPUIBaseComboBox*>(m_song_style_controls[SearchSong]);
    if (!combo || !m_plugin) return;
    const int selected = SelectedSong();
    if (selected >= 0 && !reload) {
        SyncSongAssignment();
        return;
    }
    const auto selected_id = selected >= 0 ? m_songs[selected].id : std::wstring{};
    const auto text = ReadSongSearchText(combo);
    const auto query = FoldSongSearchText(TrimStyleText(text));
    if (reload || (!m_song_catalogue_loaded && !query.empty())) {
        m_songs = m_plugin->ListSongs();
        m_song_catalogue_loaded = true;
        m_song_search_labels.clear();
        m_song_search_labels.reserve(m_songs.size());
        for (const auto& song : m_songs) m_song_search_labels.push_back(FoldSongSearchText(song.label));
    }

    int caret = static_cast<int>(text.size());
    int selection_length = 0;
    combo->GetValueAsInt32(AIMPUI_BASEEDIT_PROPID_SELSTART, &caret);
    combo->GetValueAsInt32(AIMPUI_BASEEDIT_PROPID_SELLENGTH, &selection_length);
    m_refreshing_song_styles = true;
    combo->BeginUpdate();
    combo->Clear();
    m_song_results.clear();
    int selected_result = -1;
    constexpr size_t max_results = 60;
    for (int i = 0; i < static_cast<int>(m_songs.size()) && m_song_results.size() < max_results; ++i) {
        if (m_song_search_labels[i].find(query) == std::wstring::npos) continue;
        Microsoft::WRL::ComPtr<IAIMPString> label;
        label.Attach(S(m_songs[i].label.c_str()));
        if (FAILED(combo->Add(label.Get(), 0))) continue;
        if (!selected_id.empty() && selected_id == m_songs[i].id)
            selected_result = static_cast<int>(m_song_results.size());
        m_song_results.push_back(i);
    }
    combo->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_ITEMINDEX, selected_result);
    if (selected_result < 0) {
        Microsoft::WRL::ComPtr<IAIMPString> input;
        input.Attach(S(text.c_str()));
        combo->SetValueAsObject(AIMPUI_COMBOBOX_PROPID_TEXT, input.Get());
        combo->SetValueAsInt32(AIMPUI_BASEEDIT_PROPID_SELSTART, caret);
        combo->SetValueAsInt32(AIMPUI_BASEEDIT_PROPID_SELLENGTH, selection_length);
    }
    combo->EndUpdate();
    m_refreshing_song_styles = false;
    SyncSongAssignment();
}

void OptionsFrame::SyncSongAssignment() {
    auto* combo = m_song_style_controls[AssignedStyle];
    if (m_refreshing_song_styles || !combo || !m_plugin) return;
    const int song = SelectedSong();
    int index = 0;
    bool failed = false;
    auto automatic_name = Tr(L"GlobalStyle", L"Global style");
    if (song >= 0) {
        const auto& id = m_songs[song].id;
        m_plugin->InspectSongBundle(id);
        const auto& assignments = m_plugin->GetSongStyles().assignments;
        const auto assigned = assignments.find(id);
        const auto style = assigned == assignments.end() ? m_style_names.end()
            : std::find(m_style_names.begin(), m_style_names.end(), assigned->second);
        if (style != m_style_names.end()) index = static_cast<int>(style - m_style_names.begin()) + 1;
        failed = m_plugin->HasFailedSongBundle(id);
        if (failed) {
            automatic_name = Tr(L"SongBundleFollowTag", L"Follow song or default");
        } else {
            const auto resolved = m_plugin->AutomaticSongStyleName(id);
            if (!resolved.empty()) automatic_name = resolved;
        }
    }
    m_refreshing_song_styles = true;
    Microsoft::WRL::ComPtr<IAIMPString> label;
    label.Attach(S(automatic_name.c_str()));
    if (label) static_cast<IAIMPUIBaseComboBox*>(combo)->SetItem(0, label.Get());
    combo->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_ITEMINDEX, index);
    combo->SetValueAsInt32(AIMPUI_CONTROL_PROPID_ENABLED, song >= 0);
    for (const auto id : {EditSections, WriteSongBundle})
        if (auto* button = m_song_style_controls[id])
            button->SetValueAsInt32(AIMPUI_CONTROL_PROPID_ENABLED, song >= 0);
    const auto status = song >= 0 ? m_plugin->SongBundleStatus(m_songs[song].id) : std::wstring{};
    const bool can_retry = failed && index == 0 && m_plugin->AutoSongBundles();
    if (auto* retry = m_song_style_controls[RetrySongBundle]) {
        retry->SetValueAsInt32(AIMPUI_CONTROL_PROPID_VISIBLE, can_retry);
        retry->SetValueAsInt32(AIMPUI_CONTROL_PROPID_ENABLED, can_retry);
    }
    if (m_song_bundle_notice_row)
        m_song_bundle_notice_row->SetValueAsInt32(AIMPUI_CONTROL_PROPID_VISIBLE, can_retry || !status.empty());
    if (auto* notice = m_song_style_controls[SongBundleNotice]) {
        Microsoft::WRL::ComPtr<IAIMPString> text;
        text.Attach(S(status.c_str()));
        notice->SetValueAsObject(AIMPUI_LABEL_PROPID_TEXT, text.Get());
    }
    if (auto* automatic = m_song_style_controls[AutoSongBundles])
        automatic->SetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, m_plugin->AutoSongBundles()
            ? AIMPUI_CHECKSTATE_CHECKED : AIMPUI_CHECKSTATE_UNCHECKED);
    m_refreshing_song_styles = false;
}

void OptionsFrame::RefreshSongBundleControls() {
    if (!m_plugin || !m_tab_song_styles) return;
    const auto& installed = m_plugin->GetSongStyles().themes;
    if (installed.size() != m_style_names.size()) RefreshSongStyles();
    else SyncSongAssignment();
}

bool OptionsFrame::SaveNamedStyle(std::wstring name, const LyricTheme& theme, const EffectRegistry* effects) {
    const HWND owner = m_form ? m_form->GetHandle() : nullptr;
    auto styles = m_plugin->GetSongStyles();
    name = TrimStyleText(std::move(name));
    const auto title = Tr(L"TabSongStyles", L"Song Styles");
    if (name.empty() || name.size() > 120) {
        MessageBoxW(owner, Tr(L"StyleNameRequired", L"Enter a style name (1 to 120 characters).").c_str(),
                    title.c_str(), MB_OK | MB_ICONINFORMATION);
        return false;
    }
    if (styles.themes.count(name) && MessageBoxW(owner,
            Tr(L"ConfirmReplaceStyle", L"Replace the existing style with this name?").c_str(),
            title.c_str(), MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return false;
    styles.themes.insert_or_assign(name, theme);
    if (!m_plugin->ReplaceSongStyles(std::move(styles), effects)) {
        MessageBoxW(owner, Tr(L"StyleSaveFailed", L"The style settings could not be saved.").c_str(),
                    title.c_str(), MB_OK | MB_ICONERROR);
        return false;
    }
    if (effects) LocalizeEffects();
    RefreshSongStyles();
    const auto found = std::find(m_style_names.begin(), m_style_names.end(), name);
    if (auto* control = m_song_style_controls[SavedStyle])
        control->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_ITEMINDEX,
                                 static_cast<int>(found - m_style_names.begin()) + 1);
    return true;
}

void OptionsFrame::EditStyle(const std::wstring& name, const LyricTheme& theme) {
    m_editing_style = name;
    InitStyleControls(theme);
    if (auto* edit = m_song_style_controls[StyleName]) {
        auto* text = S(name.c_str());
        edit->SetValueAsObject(AIMPUI_BASEEDIT_PROPID_TEXT, text);
        text->Release();
    }
}

void OptionsFrame::RunSongStyleAction(int action) {
    if (m_refreshing_song_styles || !m_plugin) return;
    const HWND owner = m_form ? m_form->GetHandle() : nullptr;
    if (action == SavedStyle) {
        const bool named = SelectedItem(m_song_style_controls[SavedStyle]) > 0;
        for (const int id : {DeleteStyle, ExportStyle})
            if (auto* control = m_song_style_controls[id])
                control->SetValueAsInt32(AIMPUI_CONTROL_PROPID_ENABLED, named);
        return;
    }
    if (action == SearchSong || action == RefreshSongs) {
        SearchSongs(action == RefreshSongs);
        return;
    }
    if (action == ExportBundleReference) {
        ExportStyleReference(owner);
        return;
    }
    if (action == SaveStyle) {
        IAIMPString* value = nullptr;
        if (auto* edit = m_song_style_controls[StyleName])
            edit->GetValueAsObject(AIMPUI_BASEEDIT_PROPID_TEXT, IID_IAIMPString,
                                   reinterpret_cast<void**>(&value));
        std::wstring name;
        if (value) {
            name.assign(value->GetData(), value->GetLength());
            value->Release();
        }
        name = TrimStyleText(std::move(name));
        if (SaveNamedStyle(name, ReadStyle())) m_editing_style = name;
        return;
    }

    const auto title = Tr(L"TabSongStyles", L"Song Styles");
    const auto error = [&](const wchar_t* key, const wchar_t* fallback) {
        MessageBoxW(owner, Tr(key, fallback).c_str(), title.c_str(), MB_OK | MB_ICONERROR);
    };
    if (action == AutoSongBundles) {
        int state = AIMPUI_CHECKSTATE_UNCHECKED;
        m_song_style_controls[AutoSongBundles]->GetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, &state);
        if (!m_plugin->SetAutoSongBundles(state == AIMPUI_CHECKSTATE_CHECKED))
            error(L"StyleSaveFailed", L"The style settings could not be saved.");
        SyncSongAssignment();
        return;
    }
    if (action == WriteSongBundle || action == RetrySongBundle) {
        const int selected = SelectedSong();
        if (selected < 0) return;
        const auto song = m_songs[selected].id;
        if (action == RetrySongBundle) {
            if (!m_plugin->AutoSongBundles())
                error(L"SongBundleAutoDisabled", L"Enable automatic bundle downloads first.");
            else {
                m_plugin->RetrySongBundle(song);
                SyncSongAssignment();
            }
            return;
        }
        const int choice = SelectedItem(m_song_style_controls[AssignedStyle]);
        if (choice < 0 || choice > static_cast<int>(m_style_names.size())) return;
        const auto id = choice == 0 ? std::wstring{} :
            m_plugin->SongBundleIdForStyle(m_style_names[choice - 1]);
        if (choice > 0 && id.empty()) {
            error(L"SongBundleIdMissing", L"This style has no ID in the online catalog.");
            return;
        }
        if (choice == 0 && MessageBoxW(owner,
                Tr(L"SongBundleClearConfirm", L"Remove the bundle reference from this audio file?").c_str(),
                title.c_str(), MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return;
        const auto result = m_plugin->SaveSongBundle(song, id);
        if (result == SongSectionWriteResult::Busy && m_plugin->IsSongInUse(song)) {
            if (MessageBoxW(owner, Tr(L"SongBundleStopPrompt",
                    L"Reload this song to write its bundle reference and restore playback?").c_str(),
                    title.c_str(), MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES &&
                !m_plugin->WriteSongBundleWhenReleased(song, id))
                error(L"SongBundleWriteFailed", L"Could not write the bundle ID to the song.");
        } else if (result == SongSectionWriteResult::Unsupported) {
            error(L"SongBundleUnsupported", L"Saving requires a local MP3, FLAC, M4A, Ogg or Opus file.");
        } else if (result != SongSectionWriteResult::Saved) {
            error(L"SongBundleWriteFailed", L"Could not write the bundle ID to the song.");
        } else {
            MessageBoxW(owner, Tr(L"SongBundleSaved", L"Saved to song.").c_str(),
                        title.c_str(), MB_OK | MB_ICONINFORMATION);
        }
        SyncSongAssignment();
        return;
    }
    auto styles = m_plugin->GetSongStyles();
    const auto commit = [&] {
        if (!m_plugin->ReplaceSongStyles(std::move(styles)))
            error(L"StyleSaveFailed", L"The style settings could not be saved.");
        RefreshSongStyles();
    };
    if (action == EditSections) {
        const int selected = SelectedSong();
        if (selected < 0) return;
        const auto song = m_songs[selected];
        EditLyricSections(owner, *m_plugin, *m_lyrics, song,
            [this](const wchar_t* key, const wchar_t* fallback) { return Tr(key, fallback); });
        return;
    }
    if (action == DefaultStyle || action == AssignedStyle) {
        const int choice = SelectedItem(m_song_style_controls[action]);
        if (choice < 0 || choice > static_cast<int>(m_style_names.size())) return;
        const auto name = choice == 0 ? std::wstring{} : m_style_names[choice - 1];
        if (action == DefaultStyle) {
            if (styles.default_style == name) return;
            styles.default_style = name;
        } else {
            const int song = SelectedSong();
            if (song < 0) return;
            if (!m_plugin->AssignSongStyle(m_songs[song].id, name)) {
                error(L"StyleSaveFailed", L"The style settings could not be saved.");
                RefreshSongStyles();
            } else {
                SyncSongAssignment();
            }
            return;
        }
        if (!m_plugin->ReplaceSongStyles(std::move(styles))) {
            error(L"StyleSaveFailed", L"The style settings could not be saved.");
            RefreshSongStyles();
            return;
        }
        return;
    }

    const int picked = SelectedItem(m_song_style_controls[SavedStyle]);
    const bool has_style = picked > 0 && picked <= static_cast<int>(m_style_names.size());
    const auto name = has_style ? m_style_names[picked - 1] : std::wstring{};
    if (action == EditStyleButton) {
        EditStyle(name, has_style ? styles.themes.at(name) : m_plugin->GetBaseTheme());
        m_page_control->SetValueAsObject(AIMPUI_PAGECONTROL_PROPID_ACTIVE, m_tab_styles);
        return;
    }
    if (!has_style) return;
    if (action == DeleteStyle) {
        if (MessageBoxW(owner, Tr(L"ConfirmDeleteStyle",
                L"Delete this style? Songs that use it will follow the default style.").c_str(),
                title.c_str(), MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return;
        styles.themes.erase(name);
        if (m_editing_style == name) EditStyle(L"", m_plugin->GetBaseTheme());
        if (styles.default_style == name) styles.default_style.clear();
        for (auto it = styles.assignments.begin(); it != styles.assignments.end();) {
            if (it->second == name) it = styles.assignments.erase(it);
            else ++it;
        }
        commit();
        return;
    }

    if (action != ExportStyle) return;

    const auto check_effects = [&](const LyricTheme& theme, const EffectRegistry& registry) {
        const auto missing = MissingStyleEffects(theme, registry);
        if (missing.empty()) return true;
        auto message = Tr(L"StyleMissingEffects",
            L"This style requires effects that are unavailable. Import the effect pack first, or use a style bundle.");
        for (const auto& id : missing) message += L"\n" + id;
        MessageBoxW(owner, message.c_str(), title.c_str(), MB_OK | MB_ICONWARNING);
        return false;
    };
    wchar_t path[32768] = {};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.nFilterIndex = 1;
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
    const auto& theme = styles.themes.at(name);
    const auto& effects = m_lyrics->GetEffects();
    if (!check_effects(theme, effects)) return;
    dialog.lpstrFilter = L"Style Bundle (*.aimplbundle)\0*.aimplbundle\0\0";
    dialog.lpstrDefExt = L"aimplbundle";
    dialog.Flags |= OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameW(&dialog)) return;
    const auto saved = ExportSongStyleBundle(path, name, theme,
        effects.Dependencies(theme.display_mode, theme.glyph_reveal));
    if (!saved) error(L"StyleExportFailed", L"Could not write the style file.");
}

void OptionsFrame::ExportStyleReference(HWND owner) {
    const auto title = Tr(L"StyleBundleReferenceTitle", L"Style Bundle Reference");
    wchar_t path[32768] = {};
    wcscpy_s(path, (title + L".txt").c_str());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrTitle = title.c_str();
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.lpstrFilter = L"Text files (*.txt)\0*.txt\0\0";
    dialog.lpstrDefExt = L"txt";
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameW(&dialog)) return;

    const auto& styles = m_plugin->GetSongStyles();
    std::map<std::wstring, std::vector<std::wstring>> songs_by_style;
    if (!styles.assignments.empty()) {
        for (const auto& song : m_plugin->ListSongs(false)) {
            const auto assignment = styles.assignments.find(song.id);
            if (assignment == styles.assignments.end() || styles.themes.find(assignment->second) == styles.themes.end())
                continue;
            const auto file_label = MakeSongEntry(song.id).label;
            auto label = song.label;
            if (label == song.id || (label == file_label && song.id.find(L"://") != std::wstring::npos))
                label = Tr(L"SongReferenceUnknownTitle", L"Unknown song");
            songs_by_style[assignment->second].push_back(TrimStyleText(std::move(label)));
        }
    }

    std::wostringstream report;
    const auto songs_label = Tr(L"BundleReferenceSongs", L"Assigned songs");
    const auto environment_label = Tr(L"BundleReferenceEnvironment", L"Requirements");
    const auto font_label = Tr(L"GroupFont", L"Font");
    if (styles.themes.empty()) report << L"{}\r\n";
    for (const auto& [name, theme] : styles.themes) {
        report << std::quoted(TrimStyleText(name)) << L":\r\n"
               << L"  " << songs_label << L":";
        const auto songs = songs_by_style.find(name);
        if (songs == songs_by_style.end()) {
            report << L" []\r\n";
        } else {
            report << L"\r\n";
            for (const auto& song : songs->second)
                report << L"    - " << std::quoted(song) << L"\r\n";
        }
        report << L"  " << environment_label << L":\r\n"
               << L"    " << font_label << L": " << std::quoted(TrimStyleText(theme.font_name)) << L"\r\n";
    }
    if (!ExportStyleReferenceText(path, report.str())) {
        const auto error = Tr(L"StyleReferenceExportFailed", L"Could not write the reference text file.");
        MessageBoxW(owner, error.c_str(), title.c_str(), MB_OK | MB_ICONERROR);
    }
}

std::vector<std::filesystem::path> OptionsFrame::SelectBundleFiles(HWND owner) {
    const auto title = Tr(L"TabBundleAnalysis", L"Bundles");
    std::vector<wchar_t> buffer(65536);
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrFilter =
        L"AIMP Lyric Files\0*.aimplbundle;*.aimpbundle;*.aimplstyle;*.aimpleffects\0"
        L"Style Bundle (*.aimplbundle)\0*.aimplbundle\0"
        L"Lyric Style (*.aimplstyle)\0*.aimplstyle\0"
        L"Effect Pack (*.aimpleffects)\0*.aimpleffects\0\0";
    dialog.nFilterIndex = 1;
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                   OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT;
    if (!GetOpenFileNameW(&dialog)) {
        if (CommDlgExtendedError() != 0)
            MessageBoxW(owner, Tr(L"StyleImportSelectionFailed",
                L"Could not open the selection. Try selecting fewer files.").c_str(),
                title.c_str(), MB_OK | MB_ICONERROR);
        return {};
    }

    const std::wstring first(buffer.data());
    const wchar_t* next = buffer.data() + first.size() + 1;
    std::vector<std::filesystem::path> paths;
    if (!*next) {
        paths.emplace_back(first);
    } else {
        const std::filesystem::path directory(first);
        while (*next) {
            const std::wstring filename(next);
            paths.push_back(directory / filename);
            next += filename.size() + 1;
        }
    }
    return paths;
}

LRESULT CALLBACK OptionsFrame::SongStyleDropProc(HWND window, UINT message, WPARAM wp,
                                                 LPARAM lp, UINT_PTR subclass, DWORD_PTR context) {
    auto* frame = reinterpret_cast<OptionsFrame*>(context);
    if (message == WM_NCDESTROY) {
        frame->m_bundle_analysis_drop_window = nullptr;
        RemoveWindowSubclass(window, SongStyleDropProc, subclass);
    } else if (message == WM_DROPFILES) {
        const auto drop = reinterpret_cast<HDROP>(wp);
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::filesystem::path> paths;
        paths.reserve(count);
        for (UINT i = 0; i < count; ++i) {
            const UINT length = DragQueryFileW(drop, i, nullptr, 0);
            if (length == 0) continue;
            std::wstring path(length + 1, L'\0');
            if (DragQueryFileW(drop, i, path.data(), length + 1) == length) {
                path.resize(length);
                paths.emplace_back(std::move(path));
            }
        }
        DragFinish(drop);
        if (!paths.empty()) {
            frame->AddRef();
            frame->AnalyzeBundles(paths);
            frame->Release();
        }
        return 0;
    }
    return DefSubclassProc(window, message, wp, lp);
}

void OptionsFrame::ImportSongStyleFiles(HWND owner, std::vector<std::filesystem::path> paths) {
    if (!m_plugin || !m_lyrics) return;
    std::sort(paths.begin(), paths.end());
    const auto title = Tr(L"TabBundleAnalysis", L"Bundles");
    struct PendingStyle {
        std::wstring file;
        std::wstring name;
        LyricTheme theme;
    };
    auto styles = m_plugin->GetSongStyles();
    const auto& previous = m_lyrics->GetEffects();
    auto registry = previous;
    const auto effect_count = [](const EffectRegistry& effects) {
        return effects.Imported().displays.size() + effects.Imported().reveals.size();
    };
    std::vector<PendingStyle> pending;
    std::wstring details;
    size_t skipped = 0;
    size_t notes = 0;
    size_t imported = 0;
    const auto note = [&](const std::wstring& file, const std::wstring& message) {
        if (notes++ < 16) details += L"\n" + file + L"  " + message;
    };

    // Register effects from all readable files before validating style references.
    for (const auto& path : paths) {
        PendingStyle entry{path.filename().wstring(), {}, {}};
        EffectPack pack;
        std::wstring reason;
        const auto extension = path.extension();
        const bool effect_only = _wcsicmp(extension.c_str(), L".aimpleffects") == 0;
        if (!effect_only && _wcsicmp(extension.c_str(), L".aimplbundle") != 0 &&
            _wcsicmp(extension.c_str(), L".aimpbundle") != 0 &&
            _wcsicmp(extension.c_str(), L".aimplstyle") != 0) {
            reason = Tr(L"StyleImportUnsupportedFile", L"Unsupported file type.");
        } else if (effect_only) {
            if (ReadEffectPackFile(path.c_str(), pack, reason) && pack.displays.empty() && pack.reveals.empty())
                reason = Tr(L"StyleImportEmptyEffects", L"No effects in this file.");
        } else if (!ImportSongStyleBundle(path.c_str(), entry.name, entry.theme, pack)) {
            reason = Tr(L"StyleImportFailed", L"Could not read this AIMP lyric style or bundle.");
        }
        std::vector<std::wstring> conflicts;
        if (!reason.empty() || !registry.Add(pack, &reason, &conflicts)) {
            ++skipped;
            note(entry.file, reason);
            continue;
        }
        for (const auto& id : conflicts)
            note(entry.file, Tr(L"StyleImportEffectConflict", L"Kept existing effect") + L" " + id);
        if (!effect_only) pending.push_back(std::move(entry));
    }

    Microsoft::WRL::ComPtr<IDWriteFactory> factory;
    Microsoft::WRL::ComPtr<IDWriteFontCollection> fonts;
    if (!pending.empty() && SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(factory.GetAddressOf()))))
        factory->GetSystemFontCollection(&fonts, TRUE);

    for (auto& entry : pending) {
        entry.name = TrimStyleText(std::move(entry.name));
        if (entry.name.empty() || entry.name.size() > 120 || styles.themes.count(entry.name)) {
            ++skipped;
            note(entry.file, entry.name.empty() || entry.name.size() > 120
                ? Tr(L"StyleNameRequired", L"Enter a style name (1 to 120 characters).")
                : Tr(L"StyleImportDuplicateName", L"Skipped existing style") + L" " + entry.name);
            continue;
        }
        const auto missing = MissingStyleEffects(entry.theme, registry);
        if (!missing.empty()) {
            ++skipped;
            auto message = Tr(L"StyleImportMissingEffects", L"Missing effects");
            for (const auto& id : missing) message += L" " + id;
            note(entry.file, message);
            continue;
        }
        UINT32 index = 0;
        BOOL found = FALSE;
        if (fonts && SUCCEEDED(fonts->FindFamilyName(entry.theme.font_name.c_str(), &index, &found)) && !found)
            note(entry.file, Tr(L"StyleImportMissingFont", L"Imported with a missing font") + L" " + entry.theme.font_name);
        styles.themes.emplace(std::move(entry.name), std::move(entry.theme));
        ++imported;
    }

    const auto added_effects = effect_count(registry) - effect_count(previous);
    if (imported || added_effects) {
        if (!m_plugin->ReplaceSongStyles(std::move(styles), added_effects ? &registry : nullptr)) {
            MessageBoxW(owner, Tr(L"StyleSaveFailed", L"The style settings could not be saved.").c_str(),
                        title.c_str(), MB_OK | MB_ICONERROR);
            return;
        }
        if (added_effects) LocalizeEffects();
        RefreshSongStyles();
    }

    auto summary = Tr(L"StyleImportStylesCount", L"Styles imported") + L": " + std::to_wstring(imported)
        + L"\n" + Tr(L"StyleImportEffectsCount", L"Effects added") + L": " + std::to_wstring(added_effects)
        + L"\n" + Tr(L"StyleImportSkippedCount", L"Files skipped") + L": " + std::to_wstring(skipped);
    if (!details.empty()) summary += L"\n" + details;
    if (notes > 16) summary += L"\n" + Tr(L"StyleImportMoreNotes", L"Additional notices") + L": " + std::to_wstring(notes - 16);
    MessageBoxW(owner, summary.c_str(), title.c_str(), MB_OK | (notes ? MB_ICONWARNING : MB_ICONINFORMATION));
}

static constexpr wchar_t kAboutSourceUrl[] = L"https://github.com/xigongyan/aimp_desktop_lyrics_plus";
static constexpr wchar_t kBundleGuideUrl[] =
    L"https://github.com/xigongyan/aimp_desktop_lyrics_plus/blob/master/aimp%E9%80%9A%E7%94%A8%E5%AD%97%E5%B9%95%E7%89%B9%E6%95%88%E7%94%9F%E6%88%90%E8%A7%84%E8%8C%83.md";

void OptionsFrame::ApplyLocalization() {
    LocalizeSongStyles();
    auto set_caption = [&](IAIMPUIWinControl* ctl, int prop,
                           const wchar_t* key, const wchar_t* fb) {
        if (!ctl) return;
        auto* text = S(Tr(key, fb).c_str());
        ctl->SetValueAsObject(prop, text);
        text->Release();
    };
    set_caption(m_tab_window, AIMPUI_TABSHEET_PROPID_CAPTION,
                L"TabWindow", L"Window");
    set_caption(m_tab_styles, AIMPUI_TABSHEET_PROPID_CAPTION,
                L"TabStyles", L"Styles");
    LocalizeEffects();
    set_caption(m_tab_about, AIMPUI_TABSHEET_PROPID_CAPTION,
                L"TabAbout", L"About");
    set_caption(m_gb_font,  AIMPUI_GROUPBOX_PROPID_CAPTION, L"GroupFont",    L"Font");
    set_caption(m_gb_disp,  AIMPUI_GROUPBOX_PROPID_CAPTION, L"GroupDisplay", L"Display");
    set_caption(m_gb_color, AIMPUI_GROUPBOX_PROPID_CAPTION,
                L"GroupLyricColors", L"Lyric Colors");
    set_caption(m_gb_window, AIMPUI_GROUPBOX_PROPID_CAPTION,
                L"GroupBackground", L"Background");
    set_caption(m_gb_window_behavior, AIMPUI_GROUPBOX_PROPID_CAPTION,
                L"GroupWindowBehavior", L"Window Behavior");
    set_caption(m_gb_about, AIMPUI_GROUPBOX_PROPID_CAPTION,
                L"GroupAcknowledgements", L"Acknowledgements");
    set_caption(m_gb_bundle_authoring, AIMPUI_GROUPBOX_PROPID_CAPTION,
                L"GroupBundleAuthoring", L"Lyric Bundle Authoring");
    set_caption(m_lbl_bundle_authoring, AIMPUI_LABEL_PROPID_TEXT,
                L"AboutBundleAuthoring",
                L"The style library's lyric bundles and animated effects are generated primarily with AI. "
                L"The plugin currently has no editor for drawing these effects by hand. "
                L"Import a bundle to preview and adjust its style.");
    set_caption(m_lbl_bundle_guide, AIMPUI_LABEL_PROPID_TEXT,
                L"AboutBundleGuide", L"Read the Bundle Authoring Guide");
    set_caption(m_gb_disclaimer, AIMPUI_GROUPBOX_PROPID_CAPTION,
                L"GroupDisclaimer", L"Disclaimer");
    set_caption(m_lbl_disclaimer, AIMPUI_LABEL_PROPID_TEXT,
                L"AboutDisclaimer",
                L"The plugin and sample bundles are provided as is, without warranty. "
                L"Before using or sharing them, check the licenses for any fonts and assets involved. "
                L"The project license describes the applicable limitations of liability.");
    if (m_lbl_size) m_lbl_size->SetValueAsObject(AIMPUI_LABEL_PROPID_TEXT,
        S(Tr(L"SizeLabel", L"Size").c_str()));
    if (m_lbl_opacity) m_lbl_opacity->SetValueAsObject(AIMPUI_LABEL_PROPID_TEXT,
        S(Tr(L"OpacityLabel", L"Base Opacity").c_str()));
    if (m_lbl_opacity_next) m_lbl_opacity_next->SetValueAsObject(AIMPUI_LABEL_PROPID_TEXT,
        S(Tr(L"OpacityNextLabel", L"Played Opacity").c_str()));
    set_caption(m_pin,      AIMPUI_CHECKBOX_PROPID_CAPTION, L"AlwaysOnTop",  L"Always on Top");
    set_caption(m_dock, AIMPUI_CHECKBOX_PROPID_CAPTION, L"DockToPlayer", L"Dock to AIMP Main Window");
    set_caption(m_lbl_dock_font, AIMPUI_LABEL_PROPID_TEXT, L"DockFontSize", L"Docked font size");
    set_caption(m_lock,     AIMPUI_CHECKBOX_PROPID_CAPTION, L"LockPosition", L"Lock Position");
    set_caption(m_show_trans, AIMPUI_CHECKBOX_PROPID_CAPTION, L"ShowTranslation", L"Show Translation");
    set_caption(m_show_background, AIMPUI_CHECKBOX_PROPID_CAPTION,
                L"ShowBackground", L"Show Background");
    if (m_lbl_background_opacity)
        m_lbl_background_opacity->SetValueAsObject(AIMPUI_LABEL_PROPID_TEXT,
            S(Tr(L"BackgroundOpacity", L"Background Opacity").c_str()));
    const wchar_t* color_labels[] = { L"Base Top Color", L"Base Bottom Color", L"Base Outline",
                                      L"Played Top Color", L"Played Bottom Color", L"Played Outline" };
    const wchar_t* color_keys[] = { L"UnplayedColor1", L"UnplayedColor2", L"UnplayedOutline",
                                    L"PlayedColor1", L"PlayedColor2", L"PlayedOutline" };
    for (int i = 0; i < 6; ++i)
        set_caption(m_lyric_colors[i].label, AIMPUI_LABEL_PROPID_TEXT, color_keys[i], color_labels[i]);
    for (auto* label : m_gradient_labels)
        set_caption(label, AIMPUI_LABEL_PROPID_TEXT, L"GlyphMidpoint", L"Midpoint (%)");
    set_caption(m_lbl_about, AIMPUI_LABEL_PROPID_TEXT, L"AboutAcknowledgements",
        L"Thank you to 0x114514BB for creating the original AIMP desktop lyrics plugin.");
    if (m_lbl_src) {
        const auto source = Tr(L"LinkSourceCode", L"Source Code");
        m_lbl_src->SetValueAsObject(AIMPUI_LABEL_PROPID_TEXT, S(source.c_str()));
    }

    UpdateFontCaption();
}

void OptionsFrame::UpdateFontCaption() {
    if (!m_btn_font) return;
    IAIMPString* text = S(m_font_name.c_str());
    if (text) {
        m_btn_font->SetValueAsObject(AIMPUI_BUTTON_PROPID_CAPTION, text);
        text->Release();
    }
}

// ---- IAIMPOptionsDialogFrame ------------------------------------------------

HRESULT OptionsFrame::GetName(IAIMPString** S) {
    std::wstring name = Tr(L"PageName", L"Desktop Lyric");
    *S = this->S(name.c_str());
    return S_OK;
}

HWND OptionsFrame::CreateFrame(HWND parent) {
    if (FAILED(m_core->QueryInterface(IID_IAIMPServiceUI, (void**)&m_ui_svc)) || !m_ui_svc)
        return nullptr;
    m_core->QueryInterface(IID_IAIMPServiceOptionsDialog, (void**)&m_opt_svc);
    // The MUI service reference lives for the whole OptionsFrame lifetime
    // (queried in the ctor, released in the dtor). DestroyFrame() must not
    // release it, or every re-entry of the settings page falls back to the
    // untranslated captions.
    if (!m_mui)
        m_core->QueryInterface(IID_IAIMPServiceMUI, (void**)&m_mui);

    // Create child form
    IAIMPString* fn = S(L"LyricOptions");
    HRESULT hr = m_ui_svc->CreateForm(parent, AIMPUI_SERVICE_CREATEFORM_FLAGS_CHILD,
                                       fn, nullptr, &m_form);
    fn->Release();
    if (FAILED(hr) || !m_form)
        return nullptr;

    // The AIMP options dialog has a fixed content height. Keep each logical
    // settings category on its own native tab so controls never extend below
    // the page at smaller window/DPI combinations.
    IAIMPString* pages_name = S(L"pages");
    hr = m_ui_svc->CreateControl(m_form, m_form, pages_name, nullptr,
                                 IID_IAIMPUIPageControl,
                                 (void**)&m_page_control);
    pages_name->Release();
    if (FAILED(hr) || !m_page_control) {
        DestroyFrame();
        return nullptr;
    }
    fill_ctl(m_page_control);

    auto add_tab = [&](const wchar_t* key, const wchar_t* fallback,
                       IAIMPUITabSheet** page) -> bool {
        IAIMPString* caption = S(Tr(key, fallback).c_str());
        const HRESULT add_hr = m_page_control->Add(caption, page);
        caption->Release();
        return SUCCEEDED(add_hr) && *page;
    };
    if (!add_tab(L"TabWindow", L"Window", &m_tab_window) ||
        !add_tab(L"TabStyles", L"Styles", &m_tab_styles) ||
        !add_tab(L"TabSongStyles", L"Song Styles", &m_tab_song_styles) ||
        !add_tab(L"TabBundleAnalysis", L"Bundles", &m_tab_bundle_analysis) ||
        !add_tab(L"TabAbout", L"About", &m_tab_about)) {
        DestroyFrame();
        return nullptr;
    }
    m_page_control->SetValueAsObject(AIMPUI_PAGECONTROL_PROPID_ACTIVE,
                                     m_tab_window);

    // Let AIMP handle layout with ualTop and default margins
    auto add_gb = [&](IAIMPUIWinControl* parent_ctl, const wchar_t* key,
                      const wchar_t* fb,
                      IAIMPUIWinControl** out) -> IAIMPUIWinControl* {
        std::wstring caption = Tr(key, fb);
        IAIMPUIWinControl* gb = nullptr;
        m_ui_svc->CreateControl(m_form, parent_ctl, S(caption.c_str()), nullptr,
                                IID_IAIMPUIGroupBox, (void**)&gb);
        if (gb) {
            gb->SetValueAsObject(AIMPUI_GROUPBOX_PROPID_CAPTION, S(caption.c_str()));
            gb->SetValueAsInt32(AIMPUI_GROUPBOX_PROPID_AUTOSIZE, 1);
            TAIMPUIControlPlacement pl = {};
            pl.Alignment = ualTop;
            ((IAIMPUIControl*)gb)->SetPlacement(pl);
            *out = gb;
        }
        return gb;
    };
    // A horizontal row inside a group box: a ualTop panel whose children are
    // aligned ualLeft, so AIMP stacks them side by side using only the
    // AlignmentMargins (no absolute coordinates - layout stays adaptive).
    auto add_row = [&](IAIMPUIWinControl* parent, const wchar_t* name,
                       int height, int marginTop, IAIMPUIWinControl** out,
                       int width = 340) -> IAIMPUIWinControl* {
        IAIMPUIWinControl* row = nullptr;
        m_ui_svc->CreateControl(m_form, parent, S(name), nullptr,
                                IID_IAIMPUIPanel, (void**)&row);
        if (row) {
            row->SetValueAsInt32(AIMPUI_PANEL_PROPID_BORDERS, 0);
            top_ctl(row, width, height, marginTop);
            *out = row;
        }
        return row;
    };
    auto add_label = [&](IAIMPUIWinControl* parent, const wchar_t* name,
                         int w, int h,
                         IAIMPUIWinControl** out) {
        m_ui_svc->CreateControl(m_form, parent, S(name), nullptr,
                                IID_IAIMPUILabel, (void**)out);
        if (*out) {
            left_ctl(*out, w, h, 0, 2);
            // Center the label text vertically so it lines up with the
            // neighbouring control (spin/slider/button).
            (*out)->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGNVERT, AIMPUI_ALIGN_CENTER);
        }
    };

    static_assert(std::size(kSongCaptions) == std::size(m_song_style_controls));
    auto add_song_control = [&](IAIMPUIWinControl* parent, SongStyleControl id, const IID& iid,
                                 int width, bool interactive, int bottom_margin = 0) {
        auto*& control = m_song_style_controls[id];
        auto* name = S((L"song_styles_" + std::to_wstring(id)).c_str());
        auto* events = interactive ? &m_song_style_events[id] : nullptr;
        if (events) events->cb = [this, id](IUnknown*) { RunSongStyleAction(id); };
        m_ui_svc->CreateControl(m_form, parent, name, events, iid, reinterpret_cast<void**>(&control));
        name->Release();
        if (!control) return;
        left_ctl(control, width, 24, 5, 1, bottom_margin);
        if (iid == IID_IAIMPUIComboBox) {
            control->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_STYLE, AIMPUI_COMBOBOX_STYLE_LIST);
        } else if (iid == IID_IAIMPUIEdit) {
            control->SetValueAsInt32(AIMPUI_BASEEDIT_PROPID_MAXLENGTH, 120);
        }
    };
    IAIMPUIWinControl* profile_row = nullptr;
    constexpr int song_action_width = 82;
    constexpr int song_picker_row_height = 28;
    constexpr int song_picker_height = 22;
    constexpr int song_action_bottom_margin = song_picker_row_height - 1 - song_picker_height;
    const auto add_song_heading = [&](const wchar_t* name, SongStyleControl id, int top_margin) {
        if (!add_row(m_tab_song_styles, name, 23, top_margin, &profile_row, 442)) return;
        profile_row->SetValueAsInt32(AIMPUI_PANEL_PROPID_BORDERS, AIMPUI_FLAGS_BORDER_BOTTOM);
        add_song_control(profile_row, id, IID_IAIMPUILabel, 430, false);
        if (auto* label = m_song_style_controls[id]) {
            label->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTSTYLE, AIMPUI_FLAGS_FONT_BOLD);
            label->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGNVERT, AIMPUI_ALIGN_CENTER);
        }
        profile_row->Release();
    };

    add_song_heading(L"song_settings_heading", SongSettingsHeading, 8);
    if (add_row(m_tab_song_styles, L"song_search", song_picker_row_height, 8, &profile_row, 442)) {
        add_song_control(profile_row, SearchSongLabel, IID_IAIMPUILabel, 110, false);
        add_song_control(profile_row, SearchSong, IID_IAIMPUIComboBox, 233, true);
        add_song_control(profile_row, RefreshSongs, IID_IAIMPUIButton, song_action_width, true, song_action_bottom_margin);
        if (auto* combo = m_song_style_controls[SearchSong]) {
            combo->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_STYLE, AIMPUI_COMBOBOX_STYLE_EDIT);
            combo->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_AUTOCOMPLETE, 0);
        }
        profile_row->Release();
    }
    if (add_row(m_tab_song_styles, L"song_assignment", song_picker_row_height, 4, &profile_row, 442)) {
        add_song_control(profile_row, AssignmentLabel, IID_IAIMPUILabel, 110, false);
        add_song_control(profile_row, AssignedStyle, IID_IAIMPUIComboBox, 233, true);
        add_song_control(profile_row, EditSections, IID_IAIMPUIButton, song_action_width, true, song_action_bottom_margin);
        profile_row->Release();
    }

    if (add_row(m_tab_song_styles, L"song_bundle_notice", 33, 0, &m_song_bundle_notice_row, 442)) {
        add_song_control(m_song_bundle_notice_row, RetrySongBundle, IID_IAIMPUIButton, 82, true);
        if (auto* retry = m_song_style_controls[RetrySongBundle])
            right_ctl(retry, 82, 24, 2, 4, 5);
        add_song_control(m_song_bundle_notice_row, SongBundleNotice, IID_IAIMPUILabel, 230, false);
        if (auto* notice = m_song_style_controls[SongBundleNotice]) {
            fill_ctl(notice, 120, 5);
            notice->SetValueAsInt32(AIMPUI_LABEL_PROPID_WORDWRAP, 1);
            notice->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGNVERT, AIMPUI_ALIGN_CENTER);
        }
        m_song_bundle_notice_row->SetValueAsInt32(AIMPUI_CONTROL_PROPID_VISIBLE, 0);
    }
    if (add_row(m_tab_song_styles, L"write_song_bundle", 28, 2, &profile_row, 442)) {
        add_song_control(profile_row, WriteSongBundle, IID_IAIMPUIButton, 110, true);
        if (auto* write = m_song_style_controls[WriteSongBundle])
            left_ctl(write, 110, 24, 120, 1, 2);
        profile_row->Release();
    }

    add_song_heading(L"style_library_heading", StyleLibraryHeading, 12);
    if (add_row(m_tab_song_styles, L"saved_song_styles", 28, 4, &profile_row, 442)) {
        add_song_control(profile_row, SavedLabel, IID_IAIMPUILabel, 110, false);
        add_song_control(profile_row, SavedStyle, IID_IAIMPUIComboBox, 233, true);
        profile_row->Release();
    }
    if (add_row(m_tab_song_styles, L"style_commands", 28, 4, &profile_row, 442)) {
        add_song_control(profile_row, EditStyleButton, IID_IAIMPUIButton, 91, true);
        add_song_control(profile_row, DeleteStyle, IID_IAIMPUIButton, 91, true);
        add_song_control(profile_row, ExportStyle, IID_IAIMPUIButton, 91, true);
        for (const auto id : {EditStyleButton, DeleteStyle, ExportStyle}) {
            if (auto* button = m_song_style_controls[id])
                left_ctl(button, 72, 24, id == EditStyleButton ? 120 : 5, 1, 2);
        }
        profile_row->Release();
    }
    if (add_row(m_tab_song_styles, L"default_song_style", 28, 4, &profile_row, 442)) {
        add_song_control(profile_row, DefaultLabel, IID_IAIMPUILabel, 110, false);
        add_song_control(profile_row, DefaultStyle, IID_IAIMPUIComboBox, 233, true);
        profile_row->Release();
    }
    if (add_row(m_tab_song_styles, L"song_bundle_preferences", 30, 14, &profile_row, 442)) {
        add_song_control(profile_row, AutoSongBundles, IID_IAIMPUICheckBox, 244, true);
        add_song_control(profile_row, ExportBundleReference, IID_IAIMPUIButton, 170, true);
        if (auto* export_reference = m_song_style_controls[ExportBundleReference])
            right_ctl(export_reference, 170, 24, 2, 1, 4);
        profile_row->Release();
    }

    auto add_bundle_control = [&](IAIMPUIWinControl* parent, const wchar_t* id, const IID& iid,
                                  ChangeEvents* events, void** out) {
        auto* name = S(id);
        m_ui_svc->CreateControl(m_form, parent, name, events, iid, out);
        name->Release();
    };
    constexpr int bundle_width = 442;
    constexpr int bundle_gutter = 6;
    IAIMPUIWinControl* bundle_row = nullptr;
    const auto add_bundle_row = [&](const wchar_t* name, int height, int top_margin,
                                    IAIMPUIWinControl** out) {
        auto* row = add_row(m_tab_bundle_analysis, name, height, top_margin, out, bundle_width);
        if (row) top_ctl(row, bundle_width, height, top_margin, bundle_gutter);
        return row;
    };
    if (add_bundle_row(L"bundle_navigation", 29, 6, &bundle_row)) {
        m_bundle_mode_events.cb = [this](IUnknown*) { SetOnlineBundleMode(!m_bundle_online_mode); };
        add_bundle_control(bundle_row, L"bundle_mode", IID_IAIMPUIButton, &m_bundle_mode_events,
                           reinterpret_cast<void**>(&m_bundle_mode_button));
        if (m_bundle_mode_button) right_ctl(m_bundle_mode_button, 118, 24, 0, 1, 4);
        bundle_row->Release();
    }

    if (auto* zone = add_bundle_row(L"bundle_analysis_drop", 34, 4, &m_bundle_local_drop_panel)) {
        const HWND window = zone->GetHandle();
        if (window && SetWindowSubclass(window, SongStyleDropProc, kBundleAnalysisDropSubclass,
                                        reinterpret_cast<DWORD_PTR>(this))) {
            m_bundle_analysis_drop_window = window;
            DragAcceptFiles(window, TRUE);
        }
        zone->SetValueAsInt32(AIMPUI_PANEL_PROPID_BORDERS, AIMPUI_FLAGS_BORDERS_ALL);
        m_bundle_analysis_open_events.cb = [this](IUnknown*) { OpenBundleAnalysis(); };
        m_bundle_local_import_events.cb = [this](IUnknown*) { ImportLocalBundles(); };
        add_bundle_control(zone, L"bundle_local_import", IID_IAIMPUIButton, &m_bundle_local_import_events,
                           reinterpret_cast<void**>(&m_bundle_local_import));
        add_bundle_control(zone, L"bundle_analysis_open", IID_IAIMPUIButton, &m_bundle_analysis_open_events,
                           reinterpret_cast<void**>(&m_bundle_analysis_open));
        add_bundle_control(zone, L"bundle_analysis_hint", IID_IAIMPUILabel, nullptr,
                           reinterpret_cast<void**>(&m_bundle_analysis_hint));
        if (m_bundle_local_import) right_ctl(m_bundle_local_import, 87, 24, 5, 4, 4);
        if (m_bundle_analysis_open) right_ctl(m_bundle_analysis_open, 100, 24, 5, 4, 4);
        if (m_bundle_analysis_hint) {
            fill_ctl(m_bundle_analysis_hint, 8, 3);
            m_bundle_analysis_hint->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGNVERT, AIMPUI_ALIGN_CENTER);
            m_bundle_analysis_hint->SetValueAsInt32(AIMPUI_LABEL_PROPID_WORDWRAP, 1);
        }
    }
    if (auto* panel = add_bundle_row(L"bundle_online", 144, 4, &m_bundle_online_panel))
        panel->SetValueAsInt32(AIMPUI_CONTROL_PROPID_VISIBLE, 0);

    const auto add_bundle_heading = [&](const wchar_t* id, IAIMPUILabel** out) {
        if (!add_bundle_row(id, 22, 5, &bundle_row)) return;
        add_bundle_control(bundle_row, L"heading", IID_IAIMPUILabel, nullptr, reinterpret_cast<void**>(out));
        if (*out) {
            fill_ctl(*out);
            (*out)->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTSTYLE, AIMPUI_FLAGS_FONT_BOLD);
            (*out)->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGNVERT, AIMPUI_ALIGN_CENTER);
        }
        bundle_row->Release();
    };
    add_bundle_heading(L"bundle_preview_heading", &m_bundle_preview_heading);
    if (auto* panel = add_bundle_row(L"bundle_preview", 96, 2, &m_bundle_preview_panel)) {
        panel->SetValueAsInt32(AIMPUI_PANEL_PROPID_BORDERS, AIMPUI_FLAGS_BORDERS_ALL);
        auto* name = S(L"bundle_preview_hint");
        m_ui_svc->CreateControl(m_form, panel, name, nullptr, IID_IAIMPUILabel,
                                reinterpret_cast<void**>(&m_bundle_preview_hint));
        name->Release();
        if (m_bundle_preview_hint) {
            fill_ctl(m_bundle_preview_hint, 8, 8);
            m_bundle_preview_hint->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGN, AIMPUI_ALIGN_CENTER);
            m_bundle_preview_hint->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGNVERT, AIMPUI_ALIGN_CENTER);
            m_bundle_preview_hint->SetValueAsInt32(AIMPUI_LABEL_PROPID_WORDWRAP, 1);
        }
    }
    add_bundle_heading(L"bundle_result_heading", &m_bundle_result_heading);
    auto* analysis_results_id = S(L"bundle_analysis_results");
    IAIMPUIWinControl* analysis_results_host = nullptr;
    m_ui_svc->CreateControl(m_form, m_tab_bundle_analysis, analysis_results_id, nullptr, IID_IAIMPUIPanel,
                            reinterpret_cast<void**>(&analysis_results_host));
    analysis_results_id->Release();
    if (analysis_results_host) {
        fill_ctl(analysis_results_host, bundle_gutter, bundle_gutter, 4);
        analysis_results_host->SetValueAsInt32(AIMPUI_PANEL_PROPID_BORDERS, 0);
        CreateBundleAnalysisTable(analysis_results_host);
        add_bundle_control(analysis_results_host, L"bundle_results_empty", IID_IAIMPUILabel, nullptr,
                           reinterpret_cast<void**>(&m_bundle_result_hint));
        if (m_bundle_result_hint) top_ctl(m_bundle_result_hint, bundle_width, 22, 2);
        UpdateBundleResultVisibility();
        analysis_results_host->Release();
    }

    // ---- Font Group ----
    auto* gb_font = add_gb(m_tab_styles, L"GroupFont", L"Font", &m_gb_font);
    if (gb_font) {
        IAIMPUIWinControl* font_row = nullptr;
        if (add_row(gb_font, L"font_picker_row", 28, 0, &font_row, 442)) {
            auto* font_id = S(L"font_btn");
            m_ui_svc->CreateControl(m_form, font_row, font_id, &m_evt_font_btn,
                                    IID_IAIMPUIButton, (void**)&m_btn_font);
            font_id->Release();
            if (m_btn_font) left_ctl(m_btn_font, 200, 28);

            auto* size_id = S(L"font_sz");
            m_evt_font.cb = [this](IUnknown*) { NotifyChanged(); };
            m_ui_svc->CreateControl(m_form, font_row, size_id, &m_evt_font,
                                    IID_IAIMPUISpinEdit, (void**)&m_font_sz);
            size_id->Release();
            if (m_font_sz) {
                right_ctl(m_font_sz, 104, 24, 0, 2, 2);
                m_font_sz->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_MINVALUE, 8);
                m_font_sz->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_MAXVALUE, 72);
                m_font_sz->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_INCREMENT, 2);
            }
            auto* label_id = S(L"size_lbl");
            m_ui_svc->CreateControl(m_form, font_row, label_id, nullptr,
                                    IID_IAIMPUILabel, (void**)&m_lbl_size);
            label_id->Release();
            if (m_lbl_size) {
                right_ctl(m_lbl_size, 64, 24, 8, 2, 2);
                m_lbl_size->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGNVERT, AIMPUI_ALIGN_CENTER);
            }
            font_row->Release();
        }
        m_evt_font_btn.cb = [this](IUnknown*) {
            HWND h = m_form ? ((IAIMPUIWinControl*)m_form)->GetHandle() : nullptr;
            if (!h) return;
            int preview_size = 32;
            if (m_font_sz) {
                int v = 0;
                if (SUCCEEDED(m_font_sz->GetValueAsInt32(AIMPUI_SPINEDIT_PROPID_VALUE, &v)) && v >= 8 && v <= 72)
                    preview_size = v;
            }
            FontChoice choice{m_font_name, m_font_weight, m_font_style, m_font_face_label};
            const FontDialogText text{
                Tr(L"GroupFont", L"Font"), Tr(L"FontPreview", L"Sample lyrics"),
                Tr(L"Regular", L"Regular"), Tr(L"Bold", L"Bold"),
                Tr(L"FontItalic", L"Italic"), Tr(L"FontBoldItalic", L"Bold Italic"),
                Tr(L"FontAccept", L"OK"), Tr(L"FontCancel", L"Cancel"),
            };
            if (ShowFontDialog(h, choice, preview_size, text)) {
                m_font_name = std::move(choice.name);
                m_font_weight = choice.weight;
                m_font_style = choice.style;
                m_font_face_label = std::move(choice.face_label);
                UpdateFontCaption();
                NotifyChanged();
            }
        };
    }

    // ---- Display Group ----
    auto* gb_disp = add_gb(m_tab_window, L"GroupDisplay", L"Display",
                           &m_gb_disp);
    if (gb_disp) {
        // "Lines" label on the left, combo right-aligned on the same row.
        auto* row_opacity = add_row(gb_disp, L"row_opacity", 24, 10, &m_row_opacity);
        if (row_opacity) {
            add_label(row_opacity, L"opacity_lbl", 130, 20, &m_lbl_opacity);
            add_label(row_opacity, L"opacity_val", 40, 20, &m_lbl_opacity_val);
            if (m_lbl_opacity_val) right_ctl(m_lbl_opacity_val, 40, 20, 0, 2);
            m_ui_svc->CreateControl(m_form, row_opacity, S(L"opacity"),
                static_cast<IAIMPUIChangeEvents*>(&m_evt_opacity), IID_IAIMPUISlider, (void**)&m_opacity);
            if (m_opacity) {
                fill_ctl(m_opacity, 8, 8, 3);   // expands to fill free space
                m_opacity->SetValueAsInt32(AIMPUI_SLIDER_PROPID_HORIZONTAL, 1);
                m_opacity->SetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUEMIN, 10);
                m_opacity->SetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUEMAX, 100);
            }
            m_evt_opacity.cb = [this](IUnknown*) {
                UpdateOpacityLabel();
                NotifyChanged();
            };
        }

        // Played-text opacity.
        auto* row_opacity_next = add_row(gb_disp, L"row_opacity_next", 24, 10, &m_row_opacity_next);
        if (row_opacity_next) {
            add_label(row_opacity_next, L"opacity_next_lbl", 130, 20, &m_lbl_opacity_next);
            add_label(row_opacity_next, L"opacity_next_val", 40, 20, &m_lbl_opacity_next_val);
            if (m_lbl_opacity_next_val) right_ctl(m_lbl_opacity_next_val, 40, 20, 0, 2);
            m_ui_svc->CreateControl(m_form, row_opacity_next, S(L"opacity_next"),
                static_cast<IAIMPUIChangeEvents*>(&m_evt_opacity_next),
                IID_IAIMPUISlider, (void**)&m_opacity_next);
            if (m_opacity_next) {
                fill_ctl(m_opacity_next, 8, 8, 3);   // expands to fill free space
                m_opacity_next->SetValueAsInt32(AIMPUI_SLIDER_PROPID_HORIZONTAL, 1);
                m_opacity_next->SetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUEMIN, 10);
                m_opacity_next->SetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUEMAX, 100);
            }
            m_evt_opacity_next.cb = [this](IUnknown*) {
                UpdateOpacityNextLabel();
                NotifyChanged();
            };
        }

        // Lyric-content choice stays with the other display settings.
        auto* row_checks = add_row(gb_disp, L"row_checks", 24, 10,
                                   &m_row_checks);
        if (row_checks) {
            m_ui_svc->CreateControl(m_form, row_checks, S(L"show_trans"),
                static_cast<IAIMPUIChangeEvents*>(&m_evt_show_trans),
                IID_IAIMPUICheckBox, (void**)&m_show_trans);
            if (m_show_trans) left_ctl(m_show_trans, 150, 20, 0, 2);
            m_evt_show_trans.cb = [this](IUnknown*) { NotifyChanged(); };

        }

    }

    // ---- Window tab: background ----
    auto* gb_window = add_gb(m_tab_window, L"GroupBackground", L"Background",
                             &m_gb_window);
    if (gb_window) {
        // Background toggle and RGB picker share the first row.
        auto* row_background = add_row(gb_window, L"row_background", 26, 0,
                                        &m_row_background, 460);
        if (row_background) {
            m_ui_svc->CreateControl(m_form, row_background, S(L"show_background"),
                static_cast<IAIMPUIChangeEvents*>(&m_evt_show_background),
                IID_IAIMPUICheckBox, (void**)&m_show_background);
            if (m_show_background) left_ctl(m_show_background, 150, 20, 0, 2);
            m_evt_show_background.cb = [this](IUnknown*) { NotifyChanged(); };

            CreateColorInput(row_background, L"background_color", m_background_color, 108, 16);
        }

        // Independent 0-100% background alpha.
        auto* row_background_opacity = add_row(
            gb_window, L"row_background_opacity", 24, 10,
            &m_row_background_opacity);
        if (row_background_opacity) {
            add_label(row_background_opacity, L"background_opacity_lbl", 130,
                      20, &m_lbl_background_opacity);
            add_label(row_background_opacity, L"background_opacity_val", 40,
                      20, &m_lbl_background_opacity_val);
            if (m_lbl_background_opacity_val)
                right_ctl(m_lbl_background_opacity_val, 40, 20, 0, 2);
            m_ui_svc->CreateControl(
                m_form, row_background_opacity, S(L"background_opacity"),
                static_cast<IAIMPUIChangeEvents*>(&m_evt_background_opacity),
                IID_IAIMPUISlider, (void**)&m_background_opacity);
            if (m_background_opacity) {
                fill_ctl(m_background_opacity, 8, 8, 3);
                m_background_opacity->SetValueAsInt32(
                    AIMPUI_SLIDER_PROPID_HORIZONTAL, 1);
                m_background_opacity->SetValueAsInt32(
                    AIMPUI_SLIDER_PROPID_VALUEMIN, 0);
                m_background_opacity->SetValueAsInt32(
                    AIMPUI_SLIDER_PROPID_VALUEMAX, 100);
            }
            m_evt_background_opacity.cb = [this](IUnknown*) {
                UpdateBackgroundOpacityLabel();
                NotifyChanged();
            };
        }
    }

    // ---- Window tab: behavior ----
    auto* gb_window_behavior = add_gb(
        m_tab_window, L"GroupWindowBehavior", L"Window Behavior",
        &m_gb_window_behavior);
    if (gb_window_behavior) {
        auto* row_window_checks = add_row(
            gb_window_behavior, L"row_window_checks", 24, 0,
            &m_row_window_checks, 340);
        if (row_window_checks) {
            m_ui_svc->CreateControl(m_form, row_window_checks, S(L"pin"),
                static_cast<IAIMPUIChangeEvents*>(&m_evt_pin),
                IID_IAIMPUICheckBox, (void**)&m_pin);
            if (m_pin) left_ctl(m_pin, 130, 20, 0, 2);
            m_evt_pin.cb = [this](IUnknown*) { NotifyChanged(); };

            m_ui_svc->CreateControl(m_form, row_window_checks, S(L"lock"),
                static_cast<IAIMPUIChangeEvents*>(&m_evt_lock),
                IID_IAIMPUICheckBox, (void**)&m_lock);
            if (m_lock) left_ctl(m_lock, 120, 20, 16, 2);
            m_evt_lock.cb = [this](IUnknown*) { NotifyChanged(); };
        }
    }

    if (gb_window_behavior) {
        auto* row = add_row(gb_window_behavior, L"row_dock", 28, 0, &m_row_dock, 406);
        if (row) {
            m_ui_svc->CreateControl(m_form, row, S(L"dock"),
                static_cast<IAIMPUIChangeEvents*>(&m_evt_dock),
                IID_IAIMPUICheckBox, (void**)&m_dock);
            if (m_dock) left_ctl(m_dock, 182, 20, 0, 4);
            m_evt_dock.cb = [this](IUnknown*) { NotifyChanged(); };
        }
        auto* size_row = add_row(gb_window_behavior, L"row_dock_font", 28, 0, &m_row_dock_font, 340);
        if (size_row) {
            add_label(size_row, L"dock_font_lbl", 130, 20, &m_lbl_dock_font);
            if (m_lbl_dock_font) left_ctl(m_lbl_dock_font, 130, 20, 0, 4);
            m_ui_svc->CreateControl(m_form, size_row, S(L"dock_font"),
                static_cast<IAIMPUIChangeEvents*>(&m_evt_dock_font),
                IID_IAIMPUISpinEdit, (void**)&m_dock_font);
            if (m_dock_font) {
                right_ctl(m_dock_font, 104, 24, 0, 2, 2);
                m_dock_font->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_MINVALUE, 12);
                m_dock_font->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_MAXVALUE, 72);
                m_dock_font->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_INCREMENT, 1);
            }
            m_evt_dock_font.cb = [this](IUnknown*) { NotifyChanged(); };
        }
    }

    // ---- Lyric colors: unplayed and played RGB palettes ----
    auto* gb_color = add_gb(m_tab_styles, L"GroupLyricColors", L"Lyric Colors",
                            &m_gb_color);
    if (gb_color) {
        m_evt_gradient_midpoint.cb = [this](IUnknown*) { NotifyChanged(); };
        auto add_color_row = [&](const wchar_t* name, int first, IAIMPUIWinControl** out) {
            auto* row = add_row(gb_color, name, 49, 6, out, 442);
            if (!row) return;
            const wchar_t* ids[] = { L"unplayed_1", L"unplayed_2", L"unplayed_outline",
                                     L"played_1", L"played_2", L"played_outline" };
            for (int i = first; i < first + 3; ++i) {
                auto& input = m_lyric_colors[i];
                IAIMPString* id = S(ids[i]);
                IAIMPUIWinControl* column = nullptr;
                m_ui_svc->CreateControl(m_form, row, id, nullptr,
                                        IID_IAIMPUIPanel, (void**)&column);
                id->Release();
                if (!column) continue;
                column->SetValueAsInt32(AIMPUI_PANEL_PROPID_BORDERS, 0);
                left_ctl(column, 108, 49, i == first ? 0 : 6);

                IAIMPString* label_id = S((std::wstring(ids[i]) + L"_label").c_str());
                m_ui_svc->CreateControl(m_form, column, label_id, nullptr,
                                        IID_IAIMPUILabel, (void**)&input.label);
                label_id->Release();
                if (input.label) top_ctl(input.label, 108, 20);

                IAIMPUIWinControl* rgb_row = nullptr;
                if (add_row(column, (std::wstring(ids[i]) + L"_color_row").c_str(), 26, 2, &rgb_row)) {
                    CreateColorInput(rgb_row, ids[i], input, 108);
                    rgb_row->Release();
                }
                column->Release();
            }
            const int index = first / 3;
            IAIMPUIWinControl* column = nullptr;
            const auto id = std::wstring(name) + L"_midpoint";
            IAIMPString* column_id = S(id.c_str());
            m_ui_svc->CreateControl(m_form, row, column_id, nullptr,
                                    IID_IAIMPUIPanel, (void**)&column);
            column_id->Release();
            if (!column) return;
            column->SetValueAsInt32(AIMPUI_PANEL_PROPID_BORDERS, 0);
            left_ctl(column, 100, 49, 6);

            IAIMPString* label_id = S((id + L"_label").c_str());
            m_ui_svc->CreateControl(m_form, column, label_id, nullptr,
                                    IID_IAIMPUILabel, (void**)&m_gradient_labels[index]);
            label_id->Release();
            if (m_gradient_labels[index]) top_ctl(m_gradient_labels[index], 100, 20);

            IAIMPString* edit_id = S((id + L"_value").c_str());
            m_ui_svc->CreateControl(m_form, column, edit_id, &m_evt_gradient_midpoint,
                                    IID_IAIMPUISpinEdit, (void**)&m_gradient_midpoints[index]);
            edit_id->Release();
            if (auto* edit = m_gradient_midpoints[index]) {
                top_ctl(edit, 100, 24, 3);
                edit->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_MINVALUE, 1);
                edit->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_MAXVALUE, 99);
                edit->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_INCREMENT, 1);
            }
            column->Release();
        };
        add_color_row(L"unplayed_colors", 0, &m_row_colors);
        add_color_row(L"played_colors", 3, &m_row_colors_end);
    }

    // ---- Styles tab: lyric display ----
    m_evt_effects.cb = [this](IUnknown*) {
        UpdateEffectsEnabled();
        NotifyChanged();
    };
    auto add_effect_control = [&](IAIMPUIWinControl* parent, const wchar_t* name,
                                  const IID& iid, IAIMPUIWinControl** control) {
        IAIMPString* id = S(name);
        m_ui_svc->CreateControl(m_form, parent, id, &m_evt_effects, iid, (void**)control);
        id->Release();
    };
    const auto add_effect_button = [&](IAIMPUIWinControl* row, const wchar_t* name, EffectKind kind,
                                       bool remove, ChangeEvents& events, IAIMPUIWinControl** control) {
        auto* id = S(name);
        events.cb = [this, kind, remove](IUnknown*) {
            if (remove) DeleteEffect(kind);
            else ImportEffects(kind);
        };
        m_ui_svc->CreateControl(m_form, row, id, &events,
            IID_IAIMPUIButton, reinterpret_cast<void**>(control));
        id->Release();
        if (*control) left_ctl(*control, 46, 24, remove ? 4 : 14, 1, 1);
    };
    auto* display = add_gb(m_tab_styles, L"LyricDisplay", L"Lyric Display",
                           &m_lyric_display_group);
    if (display) {
        IAIMPUIWinControl* mode_row = nullptr;
        if (add_row(display, L"display_mode_row", 26, 3, &mode_row, 442)) {
            add_label(mode_row, L"display_mode_label", 130, 22, &m_display_mode_label);
            add_effect_control(mode_row, L"display_mode", IID_IAIMPUIComboBox, &m_display_mode);
            if (m_display_mode) {
                left_ctl(m_display_mode, 190, 24, 8, 1);
                m_display_mode->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_STYLE, AIMPUI_COMBOBOX_STYLE_LIST);
            }
            add_effect_button(mode_row, L"import_display_effect", EffectKind::Display, false,
                              m_evt_import_display, &m_import_display);
            add_effect_button(mode_row, L"delete_display_effect", EffectKind::Display, true,
                              m_evt_delete_display, &m_delete_display);
            mode_row->Release();
        }

        add_effect_control(display, L"highlight_enabled", IID_IAIMPUICheckBox, &m_highlight);
        if (m_highlight) top_ctl(m_highlight, 300, 22, 3);

        IAIMPUIWinControl* reveal_row = nullptr;
        if (add_row(display, L"glyph_reveal_row", 26, 3, &reveal_row, 442)) {
            add_label(reveal_row, L"glyph_reveal_label", 130, 22, &m_glyph_reveal_label);
            add_effect_control(reveal_row, L"glyph_reveal", IID_IAIMPUIComboBox, &m_glyph_reveal);
            if (m_glyph_reveal) {
                left_ctl(m_glyph_reveal, 190, 24, 8, 1);
                m_glyph_reveal->SetValueAsInt32(AIMPUI_COMBOBOX_PROPID_STYLE, AIMPUI_COMBOBOX_STYLE_LIST);
            }
            add_effect_button(reveal_row, L"import_reveal_effect", EffectKind::Reveal, false,
                              m_evt_import_reveal, &m_import_reveal);
            add_effect_button(reveal_row, L"delete_reveal_effect", EffectKind::Reveal, true,
                              m_evt_delete_reveal, &m_delete_reveal);
            reveal_row->Release();
        }

        add_effect_control(display, L"glow_enabled", IID_IAIMPUICheckBox, &m_glow);
        if (m_glow) top_ctl(m_glow, 300, 22, 3);
        const wchar_t* glow_ids[] = {L"base_glow", L"played_glow"};
        for (int i = 0; i < 2; ++i) {
            const std::wstring id = glow_ids[i];
            IAIMPUIWinControl* row = nullptr;
            if (!add_row(display, (id + L"_row").c_str(), 26, 3, &row, 442)) continue;
            auto& input = m_glow_colors[i];
            input.allow_empty = true;
            add_label(row, (id + L"_label").c_str(), 108, 22, &input.label);
            CreateColorInput(row, id.c_str(), input, 100, 8);
            add_label(row, (id + L"_range_label").c_str(), 76, 22, &m_glow_range_labels[i]);
            if (auto* label = m_glow_range_labels[i]) left_ctl(label, 76, 22, 14, 2);
            add_effect_control(row, (id + L"_range").c_str(), IID_IAIMPUISpinEdit, &m_glow_ranges[i]);
            if (auto* spin = m_glow_ranges[i]) {
                left_ctl(spin, 76, 24, 6, 1);
                spin->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_MINVALUE, 0);
                spin->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_MAXVALUE, kMaxGlowRadius);
                spin->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_INCREMENT, 1);
            }
            row->Release();
        }
    }

    if (add_row(m_tab_styles, L"save_style_row", 24, 8, &profile_row, 442)) {
        constexpr int width = 176;
        add_song_control(profile_row, StyleName, IID_IAIMPUIEdit, width, false);
        add_song_control(profile_row, SaveStyle, IID_IAIMPUIButton, width, true);
        for (const auto id : {StyleName, SaveStyle})
            if (auto* control = m_song_style_controls[id]) left_ctl(control, width, 22, 5, 1, 1);
        profile_row->Release();
    }

    // ---- About tab ----
    auto* gb_about = add_gb(m_tab_about, L"GroupAcknowledgements", L"Acknowledgements",
                            &m_gb_about);
    if (gb_about) {
        m_ui_svc->CreateControl(m_form, gb_about, S(L"about_description"),
                                nullptr, IID_IAIMPUILabel,
                                (void**)&m_lbl_about);
        if (m_lbl_about) {
            top_ctl(m_lbl_about, 340, 42);
            m_lbl_about->SetValueAsInt32(AIMPUI_LABEL_PROPID_WORDWRAP, 1);
            m_lbl_about->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGNVERT,
                                         AIMPUI_ALIGN_NEAR);
        }
    }

    const auto add_about_text = [&](IAIMPUIWinControl* group, const wchar_t* id,
                                    int height, IAIMPUIWinControl** out) {
        auto* name = S(id);
        m_ui_svc->CreateControl(m_form, group, name, nullptr, IID_IAIMPUILabel,
                                reinterpret_cast<void**>(out));
        name->Release();
        if (!*out) return;
        top_ctl(*out, 442, height);
        (*out)->SetValueAsInt32(AIMPUI_LABEL_PROPID_WORDWRAP, 1);
        (*out)->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGNVERT, AIMPUI_ALIGN_NEAR);
    };
    if (auto* group = add_gb(m_tab_about, L"GroupBundleAuthoring", L"Lyric Bundle Authoring",
                             &m_gb_bundle_authoring)) {
        add_about_text(group, L"about_bundle_authoring", 52, &m_lbl_bundle_authoring);
        add_about_text(group, L"about_bundle_guide", 24, &m_lbl_bundle_guide);
        if (m_lbl_bundle_guide) {
            m_lbl_bundle_guide->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTCOLOR, 0xFF0000);
            m_lbl_bundle_guide->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTSTYLE, AIMPUI_FLAGS_FONT_UNDERLINE);
            auto* url = S(kBundleGuideUrl);
            m_lbl_bundle_guide->SetValueAsObject(AIMPUI_LABEL_PROPID_URL, url);
            url->Release();
        }
    }
    if (auto* group = add_gb(m_tab_about, L"GroupDisclaimer", L"Disclaimer", &m_gb_disclaimer))
        add_about_text(group, L"about_disclaimer", 62, &m_lbl_disclaimer);

    auto* row_footer = add_row(m_tab_about, L"row_footer", 24, 8,
                               &m_row_footer);
    if (row_footer) {
        m_ui_svc->CreateControl(m_form, row_footer, S(L"link_src"), nullptr,
                                IID_IAIMPUILabel, (void**)&m_lbl_src);
        if (m_lbl_src) {
            left_ctl(m_lbl_src, 100, 20, 0, 2);
            m_lbl_src->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTALIGNVERT,
                                       AIMPUI_ALIGN_CENTER);
            m_lbl_src->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTCOLOR,
                                       0xFF0000);   // blue
            m_lbl_src->SetValueAsInt32(AIMPUI_LABEL_PROPID_TEXTSTYLE,
                                       AIMPUI_FLAGS_FONT_UNDERLINE);
            m_lbl_src->SetValueAsObject(AIMPUI_LABEL_PROPID_URL,
                S(kAboutSourceUrl));
        }
    }

    ApplyLocalization();
    InitControls();
    SearchSongs(true);

    return ((IAIMPUIWinControl*)m_form)->GetHandle();
}

void OptionsFrame::DestroyFrame() {
    auto rel = [](IUnknown** p) { if (*p) { (*p)->Release(); *p = nullptr; } };
    rel((IUnknown**)&m_font_sz);
    rel((IUnknown**)&m_opacity); rel((IUnknown**)&m_pin); rel((IUnknown**)&m_lock);
    rel((IUnknown**)&m_show_trans);
    rel((IUnknown**)&m_show_background);
    rel((IUnknown**)&m_background_opacity);
    for (auto& input : m_lyric_colors) input.ReleaseControls();
    for (auto& label : m_gradient_labels) rel((IUnknown**)&label);
    for (auto& edit : m_gradient_midpoints) rel((IUnknown**)&edit);
    m_background_color.ReleaseControls();
    rel((IUnknown**)&m_btn_font);
    rel((IUnknown**)&m_lbl_size);
    rel((IUnknown**)&m_lbl_opacity); rel((IUnknown**)&m_lbl_opacity_val); rel((IUnknown**)&m_row_opacity);
    rel((IUnknown**)&m_opacity_next);
    rel((IUnknown**)&m_lbl_opacity_next); rel((IUnknown**)&m_lbl_opacity_next_val); rel((IUnknown**)&m_row_opacity_next);
    rel((IUnknown**)&m_row_colors); rel((IUnknown**)&m_row_colors_end);
    rel((IUnknown**)&m_row_checks);
    rel((IUnknown**)&m_row_window_checks);
    rel((IUnknown**)&m_dock_font); rel((IUnknown**)&m_lbl_dock_font); rel((IUnknown**)&m_row_dock_font);
    rel((IUnknown**)&m_dock); rel((IUnknown**)&m_row_dock);
    rel((IUnknown**)&m_row_background); rel((IUnknown**)&m_row_background_opacity);
    rel((IUnknown**)&m_lbl_background_opacity);
    rel((IUnknown**)&m_lbl_background_opacity_val);
    rel((IUnknown**)&m_gb_font); rel((IUnknown**)&m_gb_disp);
    rel((IUnknown**)&m_gb_color);
    rel((IUnknown**)&m_gb_window);
    rel((IUnknown**)&m_gb_window_behavior);
    rel((IUnknown**)&m_gb_about);
    rel((IUnknown**)&m_lbl_about);
    rel((IUnknown**)&m_lbl_bundle_guide);
    rel((IUnknown**)&m_lbl_bundle_authoring);
    rel((IUnknown**)&m_gb_bundle_authoring);
    rel((IUnknown**)&m_lbl_disclaimer);
    rel((IUnknown**)&m_gb_disclaimer);
    rel((IUnknown**)&m_row_footer);
    rel((IUnknown**)&m_lbl_src);
    rel((IUnknown**)&m_tab_window); rel((IUnknown**)&m_tab_styles);
    rel((IUnknown**)&m_display_mode);
    rel((IUnknown**)&m_highlight);
    rel((IUnknown**)&m_glyph_reveal);
    rel((IUnknown**)&m_glyph_reveal_label);
    rel((IUnknown**)&m_glow);
    rel((IUnknown**)&m_import_display);
    rel((IUnknown**)&m_import_reveal);
    rel((IUnknown**)&m_delete_display);
    rel((IUnknown**)&m_delete_reveal);
    for (auto& input : m_glow_colors) input.ReleaseControls();
    for (auto*& control : m_glow_range_labels) rel((IUnknown**)&control);
    for (auto*& control : m_glow_ranges) rel((IUnknown**)&control);
    rel((IUnknown**)&m_display_mode_label);
    rel((IUnknown**)&m_lyric_display_group);
    ReleaseSongStyleControls();
    rel((IUnknown**)&m_tab_about); rel((IUnknown**)&m_page_control);
    if (m_form) { static_cast<IUnknown*>(m_form)->Release(); m_form = nullptr; }
    rel((IUnknown**)&m_ui_svc);
    rel((IUnknown**)&m_opt_svc);
}

void OptionsFrame::Notification(int ID) {
    switch (ID) {
    case AIMP_SERVICE_OPTIONSDIALOG_NOTIFICATION_LOAD:
        // Re-sync controls with the config-loaded theme each time the
        // dialog opens. Re-read the config first so the page always shows
        // the persisted values even if the startup read happened too early.
        if (m_plugin) m_plugin->LoadAimpConfig();
        InitControls();
        ApplyLocalization();
        break;

    case AIMP_SERVICE_OPTIONSDIALOG_NOTIFICATION_LOCALIZATION:
        ApplyLocalization();
        break;

    case AIMP_SERVICE_OPTIONSDIALOG_NOTIFICATION_SAVE:
        Apply();
        break;

    case AIMP_SERVICE_OPTIONSDIALOG_NOTIFICATION_RESET: {
        const LyricTheme defaults;
        if (m_font_sz) m_font_sz->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_VALUE, 32);
        if (m_opacity) m_opacity->SetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUE, 100);
        UpdateOpacityLabel();
        if (m_opacity_next) m_opacity_next->SetValueAsInt32(AIMPUI_SLIDER_PROPID_VALUE, 100);
        UpdateOpacityNextLabel();
        if (m_show_background) m_show_background->SetValueAsInt32(
            AIMPUI_CHECKBOX_PROPID_STATE,
            defaults.background_enabled ? AIMPUI_CHECKSTATE_CHECKED : AIMPUI_CHECKSTATE_UNCHECKED);
        if (m_background_opacity) m_background_opacity->SetValueAsInt32(
            AIMPUI_SLIDER_PROPID_VALUE, 45);
        UpdateBackgroundOpacityLabel();
        if (m_show_trans) m_show_trans->SetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, AIMPUI_CHECKSTATE_CHECKED);
        if (m_dock_font) m_dock_font->SetValueAsInt32(AIMPUI_SPINEDIT_PROPID_VALUE, 30);
        if (m_dock) m_dock->SetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, AIMPUI_CHECKSTATE_UNCHECKED);
        if (m_pin) m_pin->SetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, AIMPUI_CHECKSTATE_CHECKED);
        if (m_lock) m_lock->SetValueAsInt32(AIMPUI_CHECKBOX_PROPID_STATE, AIMPUI_CHECKSTATE_UNCHECKED);
        SetLyricColors(defaults);
        SetGradientMidpoints(defaults);
        m_background_color.color = defaults.background;
        RefreshColorInput(m_background_color);
        m_font_name  = L"\u5FAE\u8F6F\u96C5\u9ED1";
        m_font_weight = DWRITE_FONT_WEIGHT_REGULAR;
        m_font_style = DWRITE_FONT_STYLE_NORMAL;
        m_font_face_label.clear();
        InitEffects(defaults);
        UpdateFontCaption();
        NotifyChanged();
        break;
    }
    }
}
