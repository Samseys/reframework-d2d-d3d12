#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include <dwrite_3.h>
#include <wrl.h>

#include "d3d12/GpuTextures.hpp"
#include "draw/CpuTexture.hpp"
#include "draw/Mesh.hpp"
#include "text/ShapedText.hpp"

class GlyphCache {
public:
    static GlyphCache& get();

    void start_update() { m_update++; }

    void draw(const ShapedText& text, Mesh& mesh, GpuTextures& textures, float x, float y, uint32_t color);

private:
    static constexpr int PAGE_SIZE = 1024;
    static constexpr int MAX_PAGES = 4; // 4 MB in RAM and on the GPU: one byte per pixel
    static constexpr int SUBPIXEL_STEPS = 4;

    struct Key {
        IDWriteFontFace* face{}; // includes the font's bold/oblique simulation
        float em_size{};
        uint16_t index{};
        uint8_t subpixel{};

        bool operator==(const Key&) const = default;
    };

    struct KeyHash {
        size_t operator()(const Key& k) const;
    };

    struct Glyph {
        int page{-1}; // -1: nothing to draw (a space, or too large for a page)
        int left{};   // bitmap position relative to the glyph's pixel-aligned origin
        int top{};
        int width{};
        int height{};
        Point uv0{};
        Point uv1{};
    };

    GlyphCache() = default;

    const Glyph& glyph(IDWriteFontFace* face, float em_size, uint16_t index, int subpixel, DWRITE_MEASURING_MODE measuring_mode);
    bool allocate(int w, int h, int& page, int& x, int& y);
    void add_page();
    void reuse_oldest_page();
    void start_page(int page);
    void place(const ShapedText& text, float x, float y);

    std::unordered_map<Key, Glyph, KeyHash> m_glyphs{};
    std::vector<Microsoft::WRL::ComPtr<IDWriteFontFace>> m_faces{}; // keeps the faces in the keys alive
    std::vector<std::shared_ptr<CpuTexture>> m_pages{};
    std::vector<uint64_t> m_page_last_drawn{}; // update number, per page
    uint64_t m_update{};
    uint64_t m_pages_generation{}; // pages reused so far, which invalidates placed texts
    int m_current_page{-1};        // the page new glyphs are packed into
    int m_shelf_x{};
    int m_shelf_y{};
    int m_shelf_height{};
};
