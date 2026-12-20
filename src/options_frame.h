#pragma once

#define NOMINMAX
#include <windows.h>
#include <unknwn.h>

#include "apiCore.h"
#include "apiGUI.h"
#include "apiMUI.h"
#include "apiObjects.h"
#include "apiOptions.h"

#include "song_styles.h"
#include <filesystem>
#include <functional>

class AimpLyricPlugin;
class OnlineBundleBrowser;

// Reusable event adapter: forwards IAIMPUIChangeEvents to a lambda
class ChangeEvents : public IAIMPUIChangeEvents {
public:
    std::function<void(IUnknown*)> cb;
    HRESULT WINAPI QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IAIMPUIChangeEvents)
            { *ppv = static_cast<IAIMPUIChangeEvents*>(this); return S_OK; }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG WINAPI AddRef() override  { return 1; }
    ULONG WINAPI Release() override { return 1; }
    void WINAPI OnChanged(IUnknown* Sender) override { if (cb) cb(Sender); }
};

// Preset color schemes (main color + gradient end). When a preset is
// selected both lines share the same gradient colors.
struct LyricColorPreset {
    const wchar_t* name;
    D2D1_COLOR_F   color1;   // top
    D2D1_COLOR_F   color2;   // bottom (gradient end)
};
// Defined once in options_frame.cpp so every TU (plugin.cpp, options_frame.cpp)
// shares the same colors - a per-TU static copy would go stale on rebuilds.
extern const LyricColorPreset kLyricColorPresets[];
extern const int kLyricPresetCount;
static const int kLyricCustomIndex = 6;   // custom scheme (user's own colors)

// Settings page embedded in AIMP's Preferences dialog
class OptionsFrame : public IAIMPOptionsDialogFrame {
public:
    OptionsFrame(IAIMPCore* core, AimpLyricPlugin* plugin, LyricsWindow* lyrics);
    LyricsWindow* GetLyrics() const { return m_lyrics; }
    void RefreshSongBundleControls();

    // IUnknown
    HRESULT WINAPI QueryInterface(REFIID riid, void** ppv) override;
    ULONG   WINAPI AddRef() override;
    ULONG   WINAPI Release() override;

    // IAIMPOptionsDialogFrame
    HRESULT WINAPI GetName(IAIMPString** S) override;
    HWND    WINAPI CreateFrame(HWND ParentWnd) override;
    void    WINAPI DestroyFrame() override;
    void    WINAPI Notification(int ID) override;

private:
    ~OptionsFrame();
    // Reads the merged localization via IAIMPServiceMUI; falls back to
    // the default English string when no translation exists.
    std::wstring Tr(const wchar_t* key, const wchar_t* fallback);
    // (Re)initializes all controls from the current (config-loaded) theme.
    void InitControls();
    void InitStyleControls(const LyricTheme& theme);
    LyricTheme ReadStyle();
    void RefreshSongStyles();
    void SearchSongs(bool reload);
    int SelectedSong() const;
    void SyncSongAssignment();
    void ReleaseSongStyleControls();
    void RunSongStyleAction(int action);
    void ExportStyleReference(HWND owner);
    void CreateBundleAnalysisTable(IAIMPUIWinControl* host);
    void DestroyBundleAnalysisTable();
    void LocalizeBundleAnalysisTable();
    static LRESULT CALLBACK BundleTableProc(HWND host, UINT message, WPARAM wp, LPARAM lp,
                                           UINT_PTR subclass, DWORD_PTR context);
    void PreviewBundle(size_t id);
    void UpdateBundlePreviewLabels();
    void UpdateBundleResultVisibility();
    void SetOnlineBundleMode(bool online);
    void UpdateBundleModeCaption();
    void OpenBundleAnalysis();
    void AnalyzeBundles(const std::vector<std::filesystem::path>& paths);
    std::vector<std::filesystem::path> SelectBundleFiles(HWND owner);
    void ImportLocalBundles();
    void UpdateLocalBundleImportCaption();
    void ImportSongStyleFiles(HWND owner, std::vector<std::filesystem::path> paths);
    static LRESULT CALLBACK SongStyleDropProc(HWND window, UINT message, WPARAM wp,
                                             LPARAM lp, UINT_PTR subclass, DWORD_PTR context);
    bool SaveNamedStyle(std::wstring name, const LyricTheme& theme, const EffectRegistry* effects = nullptr);
    void EditStyle(const std::wstring& name, const LyricTheme& theme);
    void LocalizeSongStyles();
    void InitEffects(const LyricTheme& theme);
    void LocalizeEffects();
    void RefreshEffectChoices(const LyricTheme& theme);
    void ImportEffects(EffectKind kind);
    void DeleteEffect(EffectKind kind);
    void UpdateEffectsEnabled();
    void ApplyEffects(LyricTheme& theme);
    // Sets localized captions on all controls.
    void ApplyLocalization();
    // Shows the selected font family on the button.
    void UpdateFontCaption();
    void SetLyricColors(const LyricTheme& theme);
    void SetGradientMidpoints(const LyricTheme& theme);
    void RefreshColorInputs();
    struct ColorInput;
    void RefreshColorInput(ColorInput& input);
    void OnColorInputChanged(ColorInput& input);
    void CreateColorInput(IAIMPUIWinControl* parent, const wchar_t* name,
                          ColorInput& input, int edit_width, int left_margin = 0);
    // Shows the slider value as a percentage label ("60%").
    void UpdateOpacityLabel();
    // Same for the second (upcoming) line's opacity slider.
    void UpdateOpacityNextLabel();
    // Same for the optional window background's opacity slider.
    void UpdateBackgroundOpacityLabel();
    void ApplyWindowBehavior();
    void Apply();
    void NotifyChanged();
    IAIMPString* S(const wchar_t* s);

    LONG m_ref = 1;
    IAIMPCore*      m_core    = nullptr;
    AimpLyricPlugin* m_plugin = nullptr;
    LyricsWindow*   m_lyrics  = nullptr;
    IAIMPServiceUI*          m_ui_svc  = nullptr;
    IAIMPServiceMUI*         m_mui     = nullptr;
    IAIMPUIForm*             m_form    = nullptr;
    IAIMPServiceOptionsDialog* m_opt_svc = nullptr;

    // AIMP controls (IAIMPPropertyList / IAIMPUIWinControl)
    IAIMPUIPageControl* m_page_control = nullptr;
    IAIMPUITabSheet*    m_tab_window = nullptr;
    IAIMPUITabSheet*    m_tab_styles = nullptr;
    IAIMPUITabSheet*    m_tab_song_styles = nullptr;
    IAIMPUITabSheet*    m_tab_bundle_analysis = nullptr;
    IAIMPUILabel* m_bundle_analysis_hint = nullptr;
    IAIMPUIWinControl* m_bundle_local_drop_panel = nullptr;
    IAIMPUIWinControl* m_bundle_online_panel = nullptr;
    IAIMPUIWinControl* m_bundle_mode_button = nullptr;
    ChangeEvents m_bundle_mode_events;
    std::unique_ptr<OnlineBundleBrowser> m_bundle_browser;
    bool m_bundle_online_mode = false;
    IAIMPUIWinControl* m_bundle_analysis_open = nullptr;
    IAIMPUIWinControl* m_bundle_local_import = nullptr;
    ChangeEvents m_bundle_local_import_events;
    std::vector<std::filesystem::path> m_bundle_local_files;
    HWND m_bundle_analysis_results = nullptr;
    IAIMPUIWinControl* m_bundle_preview_panel = nullptr;
    IAIMPUILabel* m_bundle_preview_hint = nullptr;
    IAIMPUILabel* m_bundle_preview_heading = nullptr;
    IAIMPUILabel* m_bundle_result_heading = nullptr;
    IAIMPUILabel* m_bundle_result_hint = nullptr;
    std::wstring m_bundle_preview_name;
    bool m_bundle_preview_failed = false;
    std::unique_ptr<LyricsWindow> m_bundle_preview;
    std::vector<std::filesystem::path> m_bundle_preview_paths;
    size_t m_bundle_preview_id = 0;
    HWND m_bundle_analysis_drop_window = nullptr;
    ChangeEvents m_bundle_analysis_open_events;
    IAIMPUIWinControl* m_song_style_controls[22] = {};
    ChangeEvents m_song_style_events[22];
    IAIMPUIWinControl* m_song_bundle_notice_row = nullptr;
    std::vector<SongEntry> m_songs;
    std::vector<std::wstring> m_song_search_labels;
    std::vector<int> m_song_results;
    bool m_song_catalogue_loaded = false;
    std::vector<std::wstring> m_style_names;
    bool m_refreshing_song_styles = false;
    LyricTheme m_editor_source;
    std::wstring m_editing_style;
    IAIMPUIWinControl* m_lyric_display_group = nullptr;
    IAIMPUIWinControl* m_display_mode_label = nullptr;
    IAIMPUIWinControl* m_display_mode = nullptr;
    IAIMPUIWinControl* m_highlight = nullptr;
    IAIMPUIWinControl* m_glyph_reveal = nullptr;
    IAIMPUIWinControl* m_glyph_reveal_label = nullptr;
    IAIMPUIWinControl* m_glow = nullptr;
    IAIMPUIWinControl* m_import_display = nullptr;
    IAIMPUIWinControl* m_import_reveal = nullptr;
    ChangeEvents m_evt_import_display;
    ChangeEvents m_evt_import_reveal;
    IAIMPUIWinControl* m_delete_display = nullptr;
    IAIMPUIWinControl* m_delete_reveal = nullptr;
    ChangeEvents m_evt_delete_display;
    ChangeEvents m_evt_delete_reveal;
    std::vector<std::wstring> m_display_effect_ids;
    std::vector<std::wstring> m_reveal_effect_ids;
    ChangeEvents m_evt_effects;
    IAIMPUITabSheet*    m_tab_about = nullptr;
    IAIMPUIWinControl* m_font_sz  = nullptr;  // SpinEdit
    IAIMPUIWinControl* m_opacity  = nullptr;  // Slider
    IAIMPUIWinControl* m_pin      = nullptr;  // CheckBox
    IAIMPUIWinControl* m_dock = nullptr;
    IAIMPUIWinControl* m_dock_font = nullptr;
    IAIMPUIWinControl* m_lbl_dock_font = nullptr;
    IAIMPUIWinControl* m_row_dock = nullptr;
    IAIMPUIWinControl* m_row_dock_font = nullptr;
    IAIMPUIWinControl* m_lock     = nullptr;  // CheckBox
    IAIMPUIWinControl* m_show_trans = nullptr; // CheckBox (show translation)
    IAIMPUIWinControl* m_show_background = nullptr; // CheckBox (window background)
    IAIMPUIWinControl* m_background_opacity = nullptr; // Slider (background opacity)
    struct ColorInput {
        IAIMPUIWinControl* label = nullptr;
        IAIMPUIWinControl* edit = nullptr;
        ChangeEvents events;
        D2D1_COLOR_F color = {};
        bool allow_empty = false;
        void ReleaseControls();
    };
    ColorInput m_lyric_colors[6];
    ColorInput m_glow_colors[2];
    IAIMPUIWinControl* m_glow_range_labels[2] = {};
    IAIMPUIWinControl* m_glow_ranges[2] = {};
    IAIMPUIWinControl* m_gradient_labels[2] = {};
    IAIMPUIWinControl* m_gradient_midpoints[2] = {};
    ChangeEvents m_evt_gradient_midpoint;
    ColorInput m_background_color;
    bool m_refreshing_color_inputs = false;
    IAIMPUIWinControl* m_btn_font = nullptr;  // Button (font dialog)
    IAIMPUIWinControl* m_lbl_size = nullptr;  // Label ("Size")
    IAIMPUIWinControl* m_lbl_opacity = nullptr;      // Label ("Opacity")
    IAIMPUIWinControl* m_lbl_opacity_val = nullptr;  // Label ("60%")
    IAIMPUIWinControl* m_row_opacity = nullptr;      // Panel (opacity row)
    IAIMPUIWinControl* m_opacity_next = nullptr;     // Slider (second line)
    IAIMPUIWinControl* m_lbl_opacity_next = nullptr;      // Label ("Second Line Opacity")
    IAIMPUIWinControl* m_lbl_opacity_next_val = nullptr;  // Label ("45%")
    IAIMPUIWinControl* m_row_opacity_next = nullptr;      // Panel (second opacity row)
    IAIMPUIWinControl* m_row_colors = nullptr;       // Panel (all 3 color rows)
    IAIMPUIWinControl* m_row_colors_end = nullptr;   // Panel (gradient end colors row)
    IAIMPUIWinControl* m_row_checks = nullptr;       // Panel (show translation row)
    IAIMPUIWinControl* m_row_window_checks = nullptr; // Panel (pin/lock row)
    IAIMPUIWinControl* m_row_background = nullptr;   // Panel (background checkbox/color)
    IAIMPUIWinControl* m_row_background_opacity = nullptr; // Panel (background opacity)
    IAIMPUIWinControl* m_lbl_background_opacity = nullptr;
    IAIMPUIWinControl* m_lbl_background_opacity_val = nullptr;
    IAIMPUIWinControl* m_gb_font  = nullptr;  // GroupBox (Font)
    IAIMPUIWinControl* m_gb_disp  = nullptr;  // GroupBox (Display)
    IAIMPUIWinControl* m_gb_color = nullptr;  // GroupBox (Styles)
    IAIMPUIWinControl* m_gb_window = nullptr; // GroupBox (Background)
    IAIMPUIWinControl* m_gb_window_behavior = nullptr; // GroupBox (Window behavior)
    IAIMPUIWinControl* m_gb_about = nullptr; // GroupBox (acknowledgements)
    IAIMPUIWinControl* m_lbl_about = nullptr; // Label (acknowledgements)
    IAIMPUIWinControl* m_gb_bundle_authoring = nullptr;
    IAIMPUIWinControl* m_lbl_bundle_authoring = nullptr;
    IAIMPUIWinControl* m_lbl_bundle_guide = nullptr;
    IAIMPUIWinControl* m_gb_disclaimer = nullptr;
    IAIMPUIWinControl* m_lbl_disclaimer = nullptr;
    IAIMPUIWinControl* m_row_footer = nullptr;  // Panel (footer links row)
    IAIMPUIWinControl* m_lbl_src   = nullptr;  // Label (Source Code link)

    // Event adapters
    ChangeEvents m_evt_font, m_evt_opacity, m_evt_opacity_next;
    ChangeEvents m_evt_pin, m_evt_dock, m_evt_dock_font, m_evt_lock, m_evt_show_trans;
    ChangeEvents m_evt_font_btn;
    ChangeEvents m_evt_show_background;
    ChangeEvents m_evt_background_opacity;

    std::wstring  m_font_name  = L"\u5FAE\u8F6F\u96C5\u9ED1"; // Microsoft YaHei
    std::wstring m_font_face_label;
    DWRITE_FONT_STYLE m_font_style = DWRITE_FONT_STYLE_NORMAL;
    DWRITE_FONT_WEIGHT m_font_weight = DWRITE_FONT_WEIGHT_REGULAR;
};
