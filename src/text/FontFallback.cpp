#include <algorithm>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>

#include <wrl.h>

#include "Factories.hpp"
#include "Wine.hpp"
#include "text/FontFallback.hpp"
#include "text/Utf16.hpp"
#include "text/WindowsTables.hpp"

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
        if (running_under_wine()) {
            m_windows = windows_fallback();
        }
    }

    HRESULT STDMETHODCALLTYPE MapCharacters(IDWriteTextAnalysisSource* source, UINT32 position, UINT32 length,
        IDWriteFontCollection* base_collection, const wchar_t* base_family, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style,
        DWRITE_FONT_STRETCH stretch, UINT32* mapped_length, IDWriteFont** mapped_font, FLOAT* scale) noexcept override {
        // Only Wine needs the rest.
        const wchar_t* text{};
        UINT32 available{};
        if (!running_under_wine() || FAILED(source->GetTextAtPosition(position, &text, &available)) || text == nullptr ||
            available == 0) {
            return m_system->MapCharacters(
                source, position, length, base_collection, base_family, weight, style, stretch, mapped_length, mapped_font, scale);
        }
        available = std::min(available, length);
        const auto text_available = available;
        UINT32 units{};
        const auto first = next_character(text, available, units);
        const auto base_font = requested_font(base_collection, base_family, weight, style, stretch);

        // Where Windows draws unmapped and private-use characters and leading selectors.
        const auto last_resort = [&] {
            return base_font != nullptr ? base_font : installed_font(windows_family_for(L' '), weight, style, stretch);
        };
        if (is_variation_selector(first) || (is_private_use(first) && !has_character(base_font.Get(), first))) {
            if (auto font = last_resort(); font != nullptr) {
                const bool selectors = is_variation_selector(first);
                *mapped_length = run_length(text, available, units, [&](UINT32 c) {
                    return selectors ? is_variation_selector(c) : is_private_use(c) && !has_character(font.Get(), c);
                });
                *mapped_font = font.Detach();
                *scale = 1.0f;
                return S_OK;
            }
        }

        // Windows' picks first; Wine's fallback names other fonts.
        if (m_windows != nullptr && !has_character(base_font.Get(), first)) {
            auto hr = m_windows->MapCharacters(
                source, position, length, base_collection, base_family, weight, style, stretch, mapped_length, mapped_font, scale);
            if (SUCCEEDED(hr) && *mapped_font != nullptr) {
                *mapped_length = run_length(text, std::min(available, *mapped_length), units,
                    [&](UINT32 c) { return !has_character(base_font.Get(), c); });
                *mapped_length = with_attached(text, text_available, *mapped_length, *mapped_font);
                return hr;
            }
        }

        auto hr = m_system->MapCharacters(
            source, position, length, base_collection, base_family, weight, style, stretch, mapped_length, mapped_font, scale);
        if (FAILED(hr)) {
            return hr;
        }
        auto system_font = *mapped_font;
        available = std::min(available, *mapped_length);

        // End the system font's run at the first character it lacks, so DirectWrite asks again from there.
        if (has_character(system_font, first)) {
            *mapped_length = run_length(text, available, units, [&](UINT32 c) { return has_character(system_font, c); });
            *mapped_length = with_attached(text, text_available, *mapped_length, system_font);
            return hr;
        }

        // Wine's run for an unmapped character covers the rest of the text, so end it early.
        auto font = installed_font_for(first, weight, style, stretch);
        if (font != nullptr) {
            *mapped_length = run_length(text, available, units, [&](UINT32 c) {
                return has_character(font.Get(), c) && !has_character(system_font, c) && !has_character(base_font.Get(), c);
            });
            *mapped_length = with_attached(text, text_available, *mapped_length, font.Get());
        } else if (font = last_resort(); font != nullptr) {
            *mapped_length = units;
        } else {
            if (system_font == nullptr) {
                *mapped_length = units;
            }
            return hr;
        }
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
    // In UTF-16 units, up to the first character after the first that fails keep.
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

    static bool is_private_use(UINT32 c) {
        return (c >= 0xE000 && c <= 0xF8FF) || c >= 0xF0000;
    }

    static bool is_variation_selector(UINT32 c) {
        return (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0100 && c <= 0xE01EF);
    }

    // Windows draws marks, joiners and selectors in the previous character's font if it has them (selectors always).
    static UINT32 with_attached(const wchar_t* text, UINT32 available, UINT32 length, IDWriteFont* font) {
        while (length < available) {
            UINT32 units{};
            const auto c = next_character(text + length, available - length, units);
            if (!attaches_to_previous(c) || (!is_variation_selector(c) && !has_character(font, c))) {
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

    // Wine's builder can't add the system fallback (AddMappings is a stub), so MapCharacters asks that one after.
    static ComPtr<IDWriteFontFallback> windows_fallback() {
        ComPtr<IDWriteFontFallbackBuilder> builder{};
        if (FAILED(dwrite_factory()->CreateFontFallbackBuilder(&builder))) {
            return nullptr;
        }
        for (const auto& range : windows_fallback_ranges) {
            const DWRITE_UNICODE_RANGE characters{range.first, range.last};
            const auto count = std::size(range.families) - std::count(std::begin(range.families), std::end(range.families), nullptr);
            if (FAILED(builder->AddMapping(&characters, 1, const_cast<const wchar_t**>(range.families), static_cast<UINT32>(count)))) {
                return nullptr;
            }
        }
        ComPtr<IDWriteFontFallback> fallback{};
        if (FAILED(builder->CreateFontFallback(&fallback))) {
            return nullptr;
        }
        return fallback;
    }

    static const wchar_t* windows_family_for(UINT32 c) {
        for (const auto& range : windows_fallback_ranges) {
            if (range.first <= c && c <= range.last) {
                return range.families[0];
            }
        }
        return nullptr;
    }

    ComPtr<IDWriteFont> installed_font(const wchar_t* family_name, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style,
        DWRITE_FONT_STRETCH stretch) {
        UINT32 index{};
        BOOL exists{};
        ComPtr<IDWriteFontFamily> family{};
        ComPtr<IDWriteFont> font{};
        if (family_name == nullptr || FAILED(m_installed->FindFamilyName(family_name, &index, &exists)) || !exists ||
            FAILED(m_installed->GetFontFamily(index, &family)) || FAILED(family->GetFirstMatchingFont(weight, stretch, style, &font))) {
            return nullptr;
        }
        return font;
    }

    // Layouts mostly ask for the same font, so the last one is kept. A null collection means the installed fonts.
    ComPtr<IDWriteFont> requested_font(IDWriteFontCollection* collection, const wchar_t* family_name, DWRITE_FONT_WEIGHT weight,
        DWRITE_FONT_STYLE style, DWRITE_FONT_STRETCH stretch) {
        if (collection == nullptr) {
            collection = m_installed.Get();
        }
        if (family_name == nullptr) {
            return nullptr;
        }

        std::scoped_lock _{m_mutex};
        auto& last = m_requested;
        if (last.collection.Get() == collection && last.family == family_name && last.weight == weight && last.style == style &&
            last.stretch == stretch) {
            return last.font;
        }
        UINT32 index{};
        BOOL exists{};
        ComPtr<IDWriteFontFamily> family{};
        ComPtr<IDWriteFont> font{};
        if (FAILED(collection->FindFamilyName(family_name, &index, &exists)) || !exists || FAILED(collection->GetFontFamily(index, &family)) ||
            FAILED(family->GetFirstMatchingFont(weight, stretch, style, &font))) {
            font = nullptr;
        }
        last = {collection, family_name, weight, style, stretch, font};
        return font;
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

    // Not symbol fonts: they draw pictures for private-use characters, which Windows leaves blank.
    ComPtr<IDWriteFontFamily> family_with(UINT32 index, UINT32 c) {
        ComPtr<IDWriteFontFamily> family{};
        ComPtr<IDWriteFont> font{};
        if (FAILED(m_installed->GetFontFamily(index, &family)) ||
            FAILED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font)) ||
            font->IsSymbolFont() || !has_character(font.Get(), c) || !has_outline(font.Get(), c)) {
            return nullptr;
        }
        return family;
    }

    ComPtr<IDWriteFont> installed_font_for(UINT32 c, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style, DWRITE_FONT_STRETCH stretch) {
        std::scoped_lock _{m_mutex};

        ComPtr<IDWriteFontFamily> family{};
        if (auto found = m_family_for.find(c); found != m_family_for.end()) {
            family = found->second;
        } else {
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
    ComPtr<IDWriteFontFallback> m_windows{}; // only under Wine
    ComPtr<IDWriteFontCollection> m_installed{};
    std::mutex m_mutex{}; // layouts are made on both the game and the render thread
    std::unordered_map<UINT32, ComPtr<IDWriteFontFamily>> m_family_for{};
    struct {
        ComPtr<IDWriteFontCollection> collection; // kept alive, so its address can't be reused
        std::wstring family;
        DWRITE_FONT_WEIGHT weight;
        DWRITE_FONT_STYLE style;
        DWRITE_FONT_STRETCH stretch;
        ComPtr<IDWriteFont> font;
    } m_requested{};
};
} // namespace

IDWriteFontFallback* font_fallback() {
    static InstalledFontFallback fallback{};
    return &fallback;
}
