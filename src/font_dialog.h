#pragma once

#include <windows.h>
#include <dwrite.h>
#include <string>

struct FontChoice {
    std::wstring name;
    DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_REGULAR;
    DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL;
    std::wstring face_label;
};

struct FontDialogText {
    std::wstring title = L"Font";
    std::wstring preview = L"Sample lyrics";
    std::wstring regular = L"Regular";
    std::wstring bold = L"Bold";
    std::wstring italic = L"Italic";
    std::wstring bold_italic = L"Bold Italic";
    std::wstring accept = L"OK";
    std::wstring cancel = L"Cancel";
};

bool ShowFontDialog(HWND owner, FontChoice& choice, int preview_size,
                    const FontDialogText& text = {});
