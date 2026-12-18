#pragma once

#include <dwrite.h>
#include <wrl/client.h>

#include <array>
#include <string>

namespace lyrics_render {

class TextLayoutCache {
public:
    HRESULT Get(IDWriteFactory* factory, IDWriteTextFormat* format, const std::wstring& text,
                float width, float height, IDWriteTextLayout** layout);
    void Clear();

private:
    struct Entry {
        Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        std::wstring text;
        float width = 0;
        float height = 0;
    };
    std::array<Entry, 8> m_entries;
    size_t m_next = 0;
};

} // namespace lyrics_render
