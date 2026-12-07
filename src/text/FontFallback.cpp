#include <algorithm>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

#include <wrl.h>

#include "Factories.hpp"
#include "text/FontFallback.hpp"

using Microsoft::WRL::ComPtr;

namespace {
class InstalledFontFallback : public IDWriteFontFallback {
public:
    InstalledFontFallback() {
        if (FAILED(dwrite_factory()->GetSystemFontFallback(&m_system))) {
            throw std::runtime_error{"Failed to get the DWrite system font fallback"};
        }
        if (FAILED(dwrite_factory()->GetSystemFontCollection(&m_installed))) {
            throw std::runtime_error{"Failed to get the DWrite system font collection"};
        }
    }

    HRESULT STDMETHODCALLTYPE MapCharacters(IDWriteTextAnalysisSource* source, UINT32 position, UINT32 length,
        IDWriteFontCollection* base_collection, const wchar_t* base_family, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style,
        DWRITE_FONT_STRETCH stretch, UINT32* mapped_length, IDWriteFont** mapped_font, FLOAT* scale) noexcept override {
        auto hr = m_system->MapCharacters(
            source, position, length, base_collection, base_family, weight, style, stretch, mapped_length, mapped_font, scale);
        if (FAILED(hr)) {
            return hr;
        }

        const wchar_t* text{};
        UINT32 available{};
        if (FAILED(source->GetTextAtPosition(position, &text, &available)) || text == nullptr || available == 0) {
            return hr;
        }
        available = std::min(available, *mapped_length);
        auto system_font = *mapped_font;

        UINT32 units{};
        const auto first = next_character(text, available, units);

        // End the system font's run at the first character it lacks (Wine gives "♀" and the variation selector after
        // it to a font without the selector), so DirectWrite asks again from there.
        if (has_character(system_font, first)) {
            *mapped_length = run_length(text, available, units, [&](UINT32 c) { return has_character(system_font, c); });
            return hr;
        }

        auto font = installed_font_for(first, weight, style, stretch);
        if (font == nullptr) {
            return hr;
        }

        *mapped_length =
            run_length(text, available, units, [&](UINT32 c) { return has_character(font.Get(), c) && !has_character(system_font, c); });
        if (system_font != nullptr) {
            system_font->Release();
        }
        *mapped_font = font.Detach();
        *scale = 1.0f;
        return S_OK;
    }

    // A process-wide singleton, so no reference counting.
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (riid == __uuidof(IDWriteFontFallback) || riid == __uuidof(IUnknown)) {
            *object = this;
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

private:
    static UINT32 next_character(const wchar_t* text, UINT32 available, UINT32& units) {
        if (IS_HIGH_SURROGATE(text[0]) && available > 1 && IS_LOW_SURROGATE(text[1])) {
            units = 2;
            return 0x10000 + ((text[0] - 0xD800) << 10) + (text[1] - 0xDC00);
        }
        units = 1;
        return text[0];
    }

    // UTF-16 units from the start of text up to the first character, after the first one, that fails keep.
    template <typename Keep> static UINT32 run_length(const wchar_t* text, UINT32 available, UINT32 first_units, Keep keep) {
        auto length = first_units;
        while (length < available) {
            UINT32 units{};
            if (!keep(next_character(text + length, available - length, units))) {
                break;
            }
            length += units;
        }
        return length;
    }

    static bool has_character(IDWriteFont* font, UINT32 c) {
        BOOL has{};
        return font != nullptr && SUCCEEDED(font->HasCharacter(c, &has)) && has;
    }

    // Outlines only: bitmap-only colour fonts (Noto Color Emoji) can't be drawn. Empty glyphs report no format.
    static bool has_outline(IDWriteFont* font, UINT32 c) {
        ComPtr<IDWriteFontFace> face{};
        ComPtr<IDWriteFontFace4> face4{};
        UINT16 glyph{};
        DWRITE_GLYPH_IMAGE_FORMATS formats{};
        if (FAILED(font->CreateFontFace(&face)) || FAILED(face.As(&face4)) || FAILED(face4->GetGlyphIndices(&c, 1, &glyph)) ||
            FAILED(face4->GetGlyphImageFormats(glyph, 0, UINT32_MAX, &formats))) {
            return true; // can't tell, so don't rule it out
        }
        const auto outlines = DWRITE_GLYPH_IMAGE_FORMATS_TRUETYPE | DWRITE_GLYPH_IMAGE_FORMATS_CFF;
        const auto bitmaps = DWRITE_GLYPH_IMAGE_FORMATS_PNG | DWRITE_GLYPH_IMAGE_FORMATS_JPEG | DWRITE_GLYPH_IMAGE_FORMATS_TIFF |
                             DWRITE_GLYPH_IMAGE_FORMATS_PREMULTIPLIED_B8G8R8A8;
        return (formats & outlines) != 0 || (formats & bitmaps) == 0;
    }

    ComPtr<IDWriteFontFamily> family_with(UINT32 index, UINT32 c) {
        ComPtr<IDWriteFontFamily> family{};
        ComPtr<IDWriteFont> font{};
        if (FAILED(m_installed->GetFontFamily(index, &family)) ||
            FAILED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font)) ||
            !has_character(font.Get(), c) || !has_outline(font.Get(), c)) {
            return nullptr;
        }
        return family;
    }

    // The Segoe UI fonts Windows would use if they are installed, else the first family that has the character.
    ComPtr<IDWriteFont> installed_font_for(UINT32 c, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style, DWRITE_FONT_STRETCH stretch) {
        std::scoped_lock _{m_mutex};

        ComPtr<IDWriteFontFamily> family{};
        if (auto found = m_family_for.find(c); found != m_family_for.end()) {
            family = found->second;
        } else {
            for (auto name : {L"Segoe UI Emoji", L"Segoe UI Symbol", L"Segoe UI"}) {
                UINT32 index{};
                BOOL exists{};
                if (family == nullptr && SUCCEEDED(m_installed->FindFamilyName(name, &index, &exists)) && exists) {
                    family = family_with(index, c);
                }
            }
            for (UINT32 i = 0; i < m_installed->GetFontFamilyCount() && family == nullptr; ++i) {
                family = family_with(i, c);
            }
            m_family_for[c] = family;
        }

        ComPtr<IDWriteFont> font{};
        if (family == nullptr || FAILED(family->GetFirstMatchingFont(weight, stretch, style, &font))) {
            return nullptr;
        }
        return font;
    }

    ComPtr<IDWriteFontFallback> m_system{};
    ComPtr<IDWriteFontCollection> m_installed{};
    std::mutex m_mutex{}; // layouts are made on both the game and the render thread
    std::unordered_map<UINT32, ComPtr<IDWriteFontFamily>> m_family_for{};
};
} // namespace

IDWriteFontFallback* font_fallback() {
    static InstalledFontFallback fallback{};
    return &fallback;
}
