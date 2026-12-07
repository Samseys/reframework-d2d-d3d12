#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

#include "Factories.hpp"
#include "Wine.hpp"
#include "draw/Tessellator.hpp"

#include "text/GlyphCache.hpp"

using Microsoft::WRL::ComPtr;

size_t GlyphCache::KeyHash::operator()(const Key& k) const {
    auto h = std::hash<const void*>{}(k.face);
    h = h * 31 + std::hash<float>{}(k.em_size);
    h = h * 31 + k.index;
    h = h * 31 + k.subpixel;
    return h;
}

namespace {
struct Bitmap {
    int left{}, top{}, width{}, height{};
    std::vector<unsigned char> alpha{};
};

// The glyph's coverage with its origin subpixel / steps of a pixel right of pixel (0, 0).
Bitmap rasterize(const DWRITE_GLYPH_RUN& run, DWRITE_RENDERING_MODE1 mode, DWRITE_MEASURING_MODE measuring_mode,
    DWRITE_GRID_FIT_MODE grid_fit, int subpixel, int steps) {
    Bitmap b{};
    ComPtr<IDWriteGlyphRunAnalysis> analysis{};
    RECT bounds{};
    if (FAILED(dwrite_factory()->CreateGlyphRunAnalysis(&run, nullptr, mode, measuring_mode, grid_fit, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE,
            (float)subpixel / steps, 0.0f, &analysis)) ||
        FAILED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds))) {
        return b;
    }
    const int w = std::max<int>(bounds.right - bounds.left, 0);
    const int h = std::max<int>(bounds.bottom - bounds.top, 0);
    b.alpha.resize((size_t)w * h);
    if (w == 0 || h == 0 ||
        FAILED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &bounds, b.alpha.data(), (UINT32)b.alpha.size()))) {
        return {};
    }
    b.left = bounds.left;
    b.top = bounds.top;
    b.width = w;
    b.height = h;
    return b;
}

// Wine rounds the origin to a whole pixel, whatever its fraction. So rasterize steps times wider, with the origin at 0, and
// average the steps wide columns that each pixel covers once the glyph is shifted by subpixel of them.
Bitmap rasterize_wide(const DWRITE_GLYPH_RUN& run, DWRITE_RENDERING_MODE1 mode, DWRITE_MEASURING_MODE measuring_mode,
    DWRITE_GRID_FIT_MODE grid_fit, int subpixel, int steps) {
    const DWRITE_MATRIX wide{(float)steps, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    ComPtr<IDWriteGlyphRunAnalysis> analysis{};
    RECT bounds{};
    if (FAILED(dwrite_factory()->CreateGlyphRunAnalysis(
            &run, &wide, mode, measuring_mode, grid_fit, DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, 0.0f, 0.0f, &analysis)) ||
        FAILED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds))) {
        return {};
    }
    const int wide_w = std::max<int>(bounds.right - bounds.left, 0);
    const int h = std::max<int>(bounds.bottom - bounds.top, 0);
    std::vector<unsigned char> hi((size_t)wide_w * h);
    if (wide_w == 0 || h == 0 || FAILED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &bounds, hi.data(), (UINT32)hi.size()))) {
        return {};
    }

    // Wide column j lands at x = (j + subpixel) / steps.
    const int first = (int)std::floor((float)(bounds.left + subpixel) / steps);
    const int last = (int)std::floor((float)(bounds.right - 1 + subpixel) / steps);
    Bitmap b{};
    b.left = first;
    b.top = bounds.top;
    b.width = last - first + 1;
    b.height = h;
    b.alpha.resize((size_t)b.width * h);
    for (int row = 0; row < h; row++) {
        for (int x = first; x <= last; x++) {
            int sum = 0;
            for (int k = 0; k < steps; k++) {
                const int j = x * steps + k - subpixel - bounds.left;
                if (j >= 0 && j < wide_w) {
                    sum += hi[(size_t)row * wide_w + j];
                }
            }
            b.alpha[(size_t)row * b.width + (x - first)] = (unsigned char)((sum + steps / 2) / steps);
        }
    }
    return b;
}
} // namespace

GlyphCache& GlyphCache::get() {
    static GlyphCache cache{};
    return cache;
}

void GlyphCache::draw(const ShapedText& text, Mesh& mesh, GpuTextures& textures, float x, float y, uint32_t color) {
    const auto& placed = text.placed;
    if (placed.x != x || placed.y != y || placed.pages_generation != m_pages_generation || !placed.valid) {
        place(text, x, y);
    }

    // Glyphs of a text mostly share a page: its texture is looked up when the page changes.
    int page = -1;
    uint64_t texture = 0;

    for (const auto& pg : placed.glyphs) {
        if (pg.page != page) {
            page = pg.page;
            texture = textures.get(m_pages[page]).ptr;
            m_page_last_drawn[page] = m_update;
            mesh.set_texture(texture);
        }
        if (texture != 0) {
            Tessellator::rect(mesh, {pg.x0, pg.y0}, {pg.x1, pg.y1}, color, {pg.u0, pg.v0}, {pg.u1, pg.v1});
        }
    }
}

// Rasterize every glyph first, so the page lookup uploads them.
void GlyphCache::place(const ShapedText& text, float x, float y) {
    auto& placed = text.placed;

    // A page reused while placing may have held this text's earlier glyphs: place them again. Twice means the atlas
    // is too small for this update.
    for (int attempt = 0; attempt < 2; attempt++) {
        const auto generation = m_pages_generation;
        placed.glyphs.clear();

        for (const auto& sg : text.glyphs) {
            const float origin_x = x + sg.x;
            const float origin_y = std::round(y + sg.baseline) - sg.rise;

            const float pixel_x = std::floor(origin_x);
            const int subpixel = std::clamp((int)((origin_x - pixel_x) * SUBPIXEL_STEPS), 0, SUBPIXEL_STEPS - 1);

            const auto& g = glyph(sg.face, sg.em_size, sg.index, subpixel, sg.measuring_mode);
            if (g.page < 0) {
                continue;
            }
            m_page_last_drawn[g.page] = m_update;

            const float x0 = pixel_x + g.left;
            const float y0 = std::round(origin_y) + g.top;
            placed.glyphs.push_back({g.page, x0, y0, x0 + g.width, y0 + g.height, g.uv0.x, g.uv0.y, g.uv1.x, g.uv1.y});
        }

        placed.x = x;
        placed.y = y;
        placed.pages_generation = generation;
        placed.valid = generation == m_pages_generation;
        if (placed.valid) {
            return;
        }
    }
}

const GlyphCache::Glyph& GlyphCache::glyph(
    IDWriteFontFace* face, float em_size, uint16_t index, int subpixel, DWRITE_MEASURING_MODE measuring_mode) {
    const Key key{face, em_size, index, (uint8_t)subpixel};
    if (auto it = m_glyphs.find(key); it != m_glyphs.end()) {
        return it->second;
    }

    Glyph g{};

    // Render the glyph alone, with its origin at the sub-pixel position inside pixel (0, 0).
    FLOAT advance = 0.0f;
    DWRITE_GLYPH_OFFSET offset{};
    DWRITE_GLYPH_RUN single{};
    single.fontFace = face;
    single.fontEmSize = em_size;
    single.glyphCount = 1;
    single.glyphIndices = &index;
    single.glyphAdvances = &advance;
    single.glyphOffsets = &offset;

    // Direct2D's mode for this size, but always one that gives a grayscale bitmap.
    DWRITE_RENDERING_MODE1 mode = DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC;
    DWRITE_GRID_FIT_MODE grid_fit = DWRITE_GRID_FIT_MODE_DEFAULT;
    ComPtr<IDWriteFontFace3> face3{};
    if (SUCCEEDED(face->QueryInterface(IID_PPV_ARGS(&face3)))) {
        face3->GetRecommendedRenderingMode(
            em_size, 96.0f, 96.0f, nullptr, FALSE, DWRITE_OUTLINE_THRESHOLD_ANTIALIASED, measuring_mode, nullptr, &mode, &grid_fit);
    }
    if (mode == DWRITE_RENDERING_MODE1_DEFAULT || mode == DWRITE_RENDERING_MODE1_OUTLINE || mode == DWRITE_RENDERING_MODE1_ALIASED) {
        mode = DWRITE_RENDERING_MODE1_NATURAL_SYMMETRIC;
    }
    const auto bitmap = running_under_wine() ? rasterize_wide(single, mode, measuring_mode, grid_fit, subpixel, SUBPIXEL_STEPS)
                                             : rasterize(single, mode, measuring_mode, grid_fit, subpixel, SUBPIXEL_STEPS);
    const int w = bitmap.width;
    const int h = bitmap.height;
    int page{}, x{}, y{};

    if (w > 0 && h > 0 && allocate(w, h, page, x, y)) {
        auto& tex = *m_pages[page];
        for (int row = 0; row < h; row++) {
            std::memcpy(tex.pixels_at(x, y + row), &bitmap.alpha[(size_t)row * w], w);
        }
        tex.mark_dirty({x, y, w, h});

        g.page = page;
        g.left = bitmap.left;
        g.top = bitmap.top;
        g.width = w;
        g.height = h;
        g.uv0 = {(float)x / PAGE_SIZE, (float)y / PAGE_SIZE};
        g.uv1 = {(float)(x + w) / PAGE_SIZE, (float)(y + h) / PAGE_SIZE};
    }

    // After allocate(), which may release unused faces.
    if (std::none_of(m_faces.begin(), m_faces.end(), [face](const auto& f) { return f.Get() == face; })) {
        m_faces.emplace_back(face);
    }
    return m_glyphs.emplace(key, g).first->second;
}

// Shelf packing with a 1 px gap. When all pages are full, the least recently drawn one is reused.
bool GlyphCache::allocate(int w, int h, int& page, int& x, int& y) {
    if (w + 1 > PAGE_SIZE || h + 1 > PAGE_SIZE) {
        return false;
    }

    if (m_pages.empty()) {
        add_page();
    }
    if (m_shelf_x + w + 1 > PAGE_SIZE) {
        m_shelf_x = 0;
        m_shelf_y += m_shelf_height + 1;
        m_shelf_height = 0;
    }
    if (m_shelf_y + h + 1 > PAGE_SIZE) {
        if ((int)m_pages.size() < MAX_PAGES) {
            add_page();
        } else {
            reuse_oldest_page();
        }
    }

    page = m_current_page;
    x = m_shelf_x + 1;
    y = m_shelf_y + 1;
    m_shelf_x += w + 1;
    m_shelf_height = std::max(m_shelf_height, h);
    return true;
}

void GlyphCache::add_page() {
    m_pages.push_back(nullptr);
    m_page_last_drawn.push_back(0);
    start_page((int)m_pages.size() - 1);
}

void GlyphCache::reuse_oldest_page() {
    const auto oldest = (int)(std::min_element(m_page_last_drawn.begin(), m_page_last_drawn.end()) - m_page_last_drawn.begin());
    m_pages_generation++;

    // Glyphs with no bitmap (page -1) go too, or they'd pile up with every new font and size.
    std::erase_if(m_glyphs, [oldest](const auto& entry) { return entry.second.page == oldest || entry.second.page < 0; });
    std::erase_if(m_faces, [this](const auto& face) {
        return std::none_of(m_glyphs.begin(), m_glyphs.end(), [&face](const auto& entry) { return entry.first.face == face.Get(); });
    });

    // New texture: glyphs drawn earlier in this update still sample the old one, which GpuTextures keeps alive.
    if (m_page_last_drawn[oldest] == m_update) {
        m_pages[oldest] = nullptr;
    }

    start_page(oldest);
}

// No clear needed: glyphs overwrite their rect and the gaps are never sampled.
void GlyphCache::start_page(int page) {
    if (m_pages[page] == nullptr) {
        m_pages[page] = std::make_shared<CpuTexture>(
            CpuTexture::Format::R8, PAGE_SIZE, PAGE_SIZE, std::vector<uint8_t>((size_t)PAGE_SIZE * PAGE_SIZE));
    }
    m_page_last_drawn[page] = m_update;

    m_current_page = page;
    m_shelf_x = 0;
    m_shelf_y = 0;
    m_shelf_height = 0;
}
