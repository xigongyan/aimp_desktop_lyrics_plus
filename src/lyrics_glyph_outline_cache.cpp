#include "lyrics_glyph_outline_cache.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <new>
#include <wrl/client.h>

namespace lyrics_render {
namespace {

using Microsoft::WRL::ComPtr;

constexpr size_t kCacheEntries = 256;
constexpr UINT32 kMaxCachedGlyphs = 8;

HRESULT CreateOutline(ID2D1Factory* factory, const DWRITE_GLYPH_RUN& run, UINT32 start,
                      UINT32 count, ID2D1PathGeometry** geometry) {
    ComPtr<ID2D1PathGeometry> path;
    HRESULT result = factory->CreatePathGeometry(&path);
    if (FAILED(result)) return result;

    ComPtr<ID2D1GeometrySink> sink;
    result = path->Open(&sink);
    if (FAILED(result)) return result;

    result = run.fontFace->GetGlyphRunOutline(
        run.fontEmSize, run.glyphIndices + start,
        run.glyphAdvances ? run.glyphAdvances + start : nullptr,
        run.glyphOffsets ? run.glyphOffsets + start : nullptr,
        count, run.isSideways, (run.bidiLevel & 1) != 0, sink.Get());
    const HRESULT close_result = sink->Close();
    if (FAILED(result)) return result;
    if (FAILED(close_result)) return close_result;
    return path.CopyTo(geometry);
}

void HashBytes(uint64_t& hash, const void* data, size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ULL;
    }
}

struct OutlineKey {
    IDWriteFontFace* face;
    FLOAT em_size;
    UINT32 count;
    bool sideways;
    bool rtl;
    const UINT16* indices;
    const FLOAT* advances;
    const DWRITE_GLYPH_OFFSET* offsets;

    uint64_t Hash() const {
        uint64_t hash = 14695981039346656037ULL;
        HashBytes(hash, &face, sizeof(face));
        HashBytes(hash, &em_size, sizeof(em_size));
        HashBytes(hash, &count, sizeof(count));
        const unsigned flags = sideways | (rtl << 1) | ((advances != nullptr) << 2) |
                               ((offsets != nullptr) << 3);
        HashBytes(hash, &flags, sizeof(flags));
        HashBytes(hash, indices, count * sizeof(*indices));
        if (advances) HashBytes(hash, advances, count * sizeof(*advances));
        if (offsets) HashBytes(hash, offsets, count * sizeof(*offsets));
        return hash;
    }
};

struct OutlineEntry {
    ComPtr<IDWriteFontFace> face;
    ComPtr<ID2D1PathGeometry> geometry;
    uint64_t hash = 0;
    FLOAT em_size = 0;
    UINT32 count = 0;
    bool sideways = false;
    bool rtl = false;
    bool has_advances = false;
    bool has_offsets = false;
    std::array<UINT16, kMaxCachedGlyphs> indices{};
    std::array<FLOAT, kMaxCachedGlyphs> advances{};
    std::array<DWRITE_GLYPH_OFFSET, kMaxCachedGlyphs> offsets{};

    bool Matches(const OutlineKey& key, uint64_t key_hash) const {
        return geometry && hash == key_hash && face.Get() == key.face &&
               std::memcmp(&em_size, &key.em_size, sizeof(em_size)) == 0 &&
               count == key.count && sideways == key.sideways && rtl == key.rtl &&
               has_advances == (key.advances != nullptr) && has_offsets == (key.offsets != nullptr) &&
               std::memcmp(indices.data(), key.indices, count * sizeof(indices[0])) == 0 &&
               (!has_advances || std::memcmp(advances.data(), key.advances, count * sizeof(advances[0])) == 0) &&
               (!has_offsets || std::memcmp(offsets.data(), key.offsets, count * sizeof(offsets[0])) == 0);
    }

    void Store(const OutlineKey& key, uint64_t key_hash, ID2D1PathGeometry* path) {
        face = key.face;
        geometry = path;
        hash = key_hash;
        em_size = key.em_size;
        count = key.count;
        sideways = key.sideways;
        rtl = key.rtl;
        has_advances = key.advances != nullptr;
        has_offsets = key.offsets != nullptr;
        std::memcpy(indices.data(), key.indices, count * sizeof(indices[0]));
        if (has_advances) std::memcpy(advances.data(), key.advances, count * sizeof(advances[0]));
        if (has_offsets) std::memcpy(offsets.data(), key.offsets, count * sizeof(offsets[0]));
    }
};

} // namespace

struct GlyphOutlineCache::Storage {
    ComPtr<ID2D1Factory> factory;
    std::array<OutlineEntry, kCacheEntries> entries;
};

GlyphOutlineCache::GlyphOutlineCache() = default;
GlyphOutlineCache::~GlyphOutlineCache() = default;

HRESULT GlyphOutlineCache::Get(ID2D1Factory* factory, const DWRITE_GLYPH_RUN& run, UINT32 start,
                               UINT32 count, ID2D1PathGeometry** geometry) {
    if (count > kMaxCachedGlyphs)
        return CreateOutline(factory, run, start, count, geometry);
    if (m_storage && m_storage->factory.Get() != factory) Clear();
    if (!m_storage) {
        m_storage.reset(new (std::nothrow) Storage);
        if (m_storage) m_storage->factory = factory;
    }
    if (!m_storage)
        return CreateOutline(factory, run, start, count, geometry);

    const OutlineKey key{run.fontFace, run.fontEmSize, count, run.isSideways != FALSE,
                         (run.bidiLevel & 1) != 0, run.glyphIndices + start,
                         run.glyphAdvances ? run.glyphAdvances + start : nullptr,
                         run.glyphOffsets ? run.glyphOffsets + start : nullptr};
    const auto hash = key.Hash();
    auto& entry = m_storage->entries[static_cast<size_t>(hash >> 32) % kCacheEntries];
    if (entry.Matches(key, hash)) return entry.geometry.CopyTo(geometry);

    ComPtr<ID2D1PathGeometry> path;
    const HRESULT result = CreateOutline(factory, run, start, count, &path);
    if (FAILED(result)) return result;
    entry.Store(key, hash, path.Get());
    return path.CopyTo(geometry);
}

void GlyphOutlineCache::Clear() {
    m_storage.reset();
}

} // namespace lyrics_render
