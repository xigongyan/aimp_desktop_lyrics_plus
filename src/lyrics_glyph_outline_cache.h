#pragma once

#include <d2d1.h>
#include <dwrite.h>

#include <memory>

namespace lyrics_render {

class GlyphOutlineCache {
public:
    GlyphOutlineCache();
    ~GlyphOutlineCache();

    HRESULT Get(ID2D1Factory* factory, const DWRITE_GLYPH_RUN& run, UINT32 start,
                UINT32 count, ID2D1PathGeometry** geometry);
    void Clear();

private:
    struct Storage;
    // Direct2D paths are factory resources and survive render-target changes.
    std::unique_ptr<Storage> m_storage;
};

} // namespace lyrics_render
