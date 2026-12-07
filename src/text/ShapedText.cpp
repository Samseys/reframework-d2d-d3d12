#include <algorithm>
#include <stdexcept>

#include "text/ShapedText.hpp"

namespace {
class GlyphCollector : public IDWriteTextRenderer {
public:
    explicit GlyphCollector(ShapedText& text)
        : m_text{text} {}

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT baseline_x, FLOAT baseline_y, DWRITE_MEASURING_MODE measuring_mode,
        const DWRITE_GLYPH_RUN* run, const DWRITE_GLYPH_RUN_DESCRIPTION*, IUnknown*) noexcept override {
        auto face = run->fontFace;
        if (std::none_of(m_text.faces.begin(), m_text.faces.end(), [face](const auto& f) { return f.Get() == face; })) {
            m_text.faces.emplace_back(face);
        }

        // RTL runs advance leftward.
        const bool rtl = (run->bidiLevel & 1) != 0;
        float pen = baseline_x;

        for (UINT32 i = 0; i < run->glyphCount; i++) {
            const float advance = run->glyphAdvances != nullptr ? run->glyphAdvances[i] : 0.0f;
            const float offset_x = run->glyphOffsets != nullptr ? run->glyphOffsets[i].advanceOffset : 0.0f;
            const float offset_y = run->glyphOffsets != nullptr ? run->glyphOffsets[i].ascenderOffset : 0.0f;

            ShapedText::Glyph g{};
            g.face = face;
            g.em_size = run->fontEmSize;
            g.index = run->glyphIndices[i];
            g.measuring_mode = measuring_mode;
            g.x = rtl ? pen - advance - offset_x : pen + offset_x;
            g.baseline = baseline_y;
            g.rise = offset_y;
            m_text.glyphs.push_back(g);

            pen += rtl ? -advance : advance;
        }
        return S_OK;
    }

    // d2d has no underline, strikethrough or inline objects.
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) noexcept override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) noexcept override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* disabled) noexcept override {
        *disabled = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) noexcept override {
        *transform = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixels_per_dip) noexcept override {
        *pixels_per_dip = 1.0f;
        return S_OK;
    }

    // Lives on the stack for one Draw() call, so no reference counting.
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (riid == __uuidof(IDWriteTextRenderer) || riid == __uuidof(IDWritePixelSnapping) || riid == __uuidof(IUnknown)) {
            *object = this;
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

private:
    ShapedText& m_text;
};
} // namespace

std::shared_ptr<const ShapedText> ShapedText::build(IDWriteTextLayout* layout) {
    auto text = std::make_shared<ShapedText>();

    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics))) {
        throw std::runtime_error{"Failed to measure dwrite text layout"};
    }
    text->width = metrics.width;
    text->height = metrics.height;

    GlyphCollector collector{*text};
    if (FAILED(layout->Draw(nullptr, &collector, 0.0f, 0.0f))) {
        throw std::runtime_error{"Failed to walk dwrite text layout"};
    }

    return text;
}
