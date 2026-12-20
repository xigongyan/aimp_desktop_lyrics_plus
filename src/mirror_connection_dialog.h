#pragma once

#include "online_bundle_catalog.h"

#include <windows.h>
#include <functional>

using MirrorTranslate = std::function<std::wstring(const wchar_t*, const wchar_t*)>;
using StoreMirror = std::function<bool(const std::wstring&, const std::wstring&,
    const bundle_online::MirrorProfile&, const bundle_online::Credentials&)>;

void EditMirrorDialog(HWND owner, const MirrorTranslate& translate, const StoreMirror& save,
                      const std::wstring& previous_url, const bundle_online::MirrorProfile& initial);
