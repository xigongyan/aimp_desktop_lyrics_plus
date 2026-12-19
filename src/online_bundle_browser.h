#pragma once

#include <windows.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <optional>
#include "online_bundle_catalog.h"

class OnlineBundleBrowser {
public:
    using Translate = std::function<std::wstring(const wchar_t*, const wchar_t*)>;
    using BundleAction = std::function<void(const std::filesystem::path&, bool install)>;

    using SaveMirror = std::function<bool(const std::wstring&)>;

    OnlineBundleBrowser(HWND host, Translate translate, BundleAction action, std::function<void()> clear,
                        std::wstring mirror = {}, SaveMirror save = {}, std::wstring mirrors = {});
    ~OnlineBundleBrowser();
    void SetActive(bool active);
    void Localize();
    std::optional<bundle_online::Entry> SelectedEntry() const;

private:
    struct State;
    std::unique_ptr<State> m_state;
};
