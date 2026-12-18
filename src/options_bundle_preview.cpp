#include "options_frame.h"

#include <array>
#include <commctrl.h>

namespace {

constexpr UINT_PTR kBundlePreviewHostSubclass = 1;
constexpr int kPreviewLineMs = 2600;

LRESULT CALLBACK PreviewHostProc(HWND host, UINT msg, WPARAM wp, LPARAM lp,
                                  UINT_PTR subclass, DWORD_PTR context) {
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(host, PreviewHostProc, subclass);
    } else if (msg == WM_SIZE) {
        const auto child = reinterpret_cast<HWND>(context);
        if (IsWindow(child) && GetParent(child) == host) {
            RECT bounds{};
            GetClientRect(host, &bounds);
            MoveWindow(child, 0, 0, bounds.right, bounds.bottom, TRUE);
        }
    }
    return DefSubclassProc(host, msg, wp, lp);
}

LyricData MakePreviewLyrics(const std::array<std::wstring, 3>& samples) {
    LyricData result;
    result.timed_lines = static_cast<int>(samples.size());
    for (size_t i = 0; i < samples.size(); ++i) {
        LyricLine line;
        line.text = samples[i];
        line.time_ms = static_cast<int>(i) * kPreviewLineMs;
        for (uint32_t j = 0; j < line.text.size(); ++j) {
            const int begin = static_cast<int>(2000 * j / line.text.size());
            const int end = static_cast<int>(2000 * (j + 1) / line.text.size());
            line.words.push_back({begin, j, 1, end});
        }
        result.lines.push_back(std::move(line));
    }
    return result;
}

} // namespace

void OptionsFrame::PreviewBundle(size_t id) {
    if (id && id == m_bundle_preview_id) return;
    m_bundle_preview_id = 0;
    if (!id || id > m_bundle_preview_paths.size() || !m_bundle_preview_panel || !m_lyrics) {
        m_bundle_preview.reset();
        return;
    }

    std::wstring name;
    LyricTheme theme;
    EffectPack pack;
    if (m_bundle_preview) m_bundle_preview->Hide();
    if (!ImportSongStyleBundle(m_bundle_preview_paths[id - 1].c_str(), name, theme, pack)) return;
    auto registry = m_lyrics->GetEffects();
    if (!registry.Add(pack)) return;

    if (!m_bundle_preview) {
        const HWND host = m_bundle_preview_panel->GetHandle();
        if (!host) return;
        auto preview = std::make_unique<LyricsWindow>();
        if (!preview->CreatePreview(host) ||
            !SetWindowSubclass(host, PreviewHostProc, kBundlePreviewHostSubclass,
                               reinterpret_cast<DWORD_PTR>(preview->Hwnd())))
            return;
        m_bundle_preview = std::move(preview);
    }

    m_bundle_preview->SetEffects(std::move(registry));
    m_bundle_preview->SetTheme(theme);
    m_bundle_preview->SetLyrics(MakePreviewLyrics({
        Tr(L"BundlePreviewLineOne", L"The evening light moves softly"),
        Tr(L"BundlePreviewLineTwo", L"A quiet song follows the breeze"),
        Tr(L"BundlePreviewLineThree", L"Let the last note shine")
    }));
    m_bundle_preview_id = id;
    m_bundle_preview->StartPreview(3 * kPreviewLineMs);
}
