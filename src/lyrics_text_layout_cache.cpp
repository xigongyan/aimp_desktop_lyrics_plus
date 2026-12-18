#include "lyrics_text_layout_cache.h"

namespace lyrics_render {

HRESULT TextLayoutCache::Get(IDWriteFactory* factory, IDWriteTextFormat* format,
                             const std::wstring& text, float width, float height,
                             IDWriteTextLayout** layout) {
    for (const auto& entry : m_entries) {
        if (entry.format.Get() == format && entry.width == width && entry.height == height &&
            entry.text == text && entry.layout)
            return entry.layout.CopyTo(layout);
    }

    Microsoft::WRL::ComPtr<IDWriteTextLayout> created;
    const HRESULT result = factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                                       format, width, height, &created);
    if (FAILED(result)) return result;

    auto& entry = m_entries[m_next];
    entry.text = text;
    entry.width = width;
    entry.height = height;
    entry.format = format;
    entry.layout = created;
    m_next = (m_next + 1) % m_entries.size();
    return created.CopyTo(layout);
}

void TextLayoutCache::Clear() {
    for (auto& entry : m_entries) entry = {};
    m_next = 0;
}

} // namespace lyrics_render
