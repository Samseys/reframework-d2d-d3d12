#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <dwrite_3.h>
#include <wrl.h>

// Immutable once laid out, so both threads share it without locking; placed is the render thread's alone.
struct ShapedText {
    struct Glyph {
        IDWriteFontFace* face{}; // kept alive by faces
        float em_size{};
        uint16_t index{};
        DWRITE_MEASURING_MODE measuring_mode{};
        float x{};        // the glyph's origin
        float baseline{}; // the baseline of its run
        float rise{};     // how far the glyph is raised above the baseline
    };

    float width{};
    float height{};
    std::vector<Glyph> glyphs{};
    std::vector<Microsoft::WRL::ComPtr<IDWriteFontFace>> faces{};

    // Where GlyphCache last put the glyphs, so redrawing at the same position skips the lookups.
    struct PlacedGlyph {
        int page{};
        float x0{}, y0{}, x1{}, y1{}; // screen rect
        float u0{}, v0{}, u1{}, v1{}; // page rect
    };
    struct Placement {
        float x{}, y{};              // where it was last drawn
        bool valid{};                // glyphs holds the bitmaps for x, y
        uint64_t pages_generation{}; // GlyphCache's when glyphs was recorded
        std::vector<PlacedGlyph> glyphs{};
    };
    mutable Placement placed{};

    static std::shared_ptr<const ShapedText> build(IDWriteTextLayout* layout, const std::wstring& text);
};
