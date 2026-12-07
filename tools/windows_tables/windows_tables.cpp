// Measures Windows' font fallback and attaching characters for src/text/WindowsTables.hpp. Run on Windows.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <windows.h>

#include <dwrite_3.h>
#include <icu.h>
#include <wrl.h>

using Microsoft::WRL::ComPtr;

constexpr UINT32 first_character = 0x20;
constexpr UINT32 end_character = 0x40000; // planes 0-3
constexpr size_t max_families = 3;

// Not installed, so the fallback maps every character.
constexpr auto missing_family = L"RFA No Such Font";

class Source : public IDWriteTextAnalysisSource {
public:
    explicit Source(const std::wstring& text) : m_text{text} {}

    HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 position, const WCHAR** text, UINT32* length) noexcept override {
        *text = position < m_text.size() ? m_text.c_str() + position : nullptr;
        *length = position < m_text.size() ? static_cast<UINT32>(m_text.size()) - position : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 position, const WCHAR** text, UINT32* length) noexcept override {
        *text = position > 0 ? m_text.c_str() : nullptr;
        *length = position;
        return S_OK;
    }
    DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() noexcept override {
        return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
    }
    HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32, UINT32* length, const WCHAR** name) noexcept override {
        *name = L"en-us"; // the plugin's text formats use en-us
        *length = static_cast<UINT32>(m_text.size());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32, UINT32* length, IDWriteNumberSubstitution** substitution) noexcept override {
        *substitution = nullptr;
        *length = static_cast<UINT32>(m_text.size());
        return S_OK;
    }

    // Lives on the stack, so no reference counting.
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) noexcept override {
        if (riid == __uuidof(IDWriteTextAnalysisSource) || riid == __uuidof(IUnknown)) {
            *object = this;
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return 1; }
    ULONG STDMETHODCALLTYPE Release() noexcept override { return 1; }

private:
    std::wstring m_text;
};

std::wstring utf16(UINT32 c) {
    if (c < 0x10000) {
        return std::wstring(1, static_cast<wchar_t>(c));
    }
    c -= 0x10000;
    return {static_cast<wchar_t>(0xD800 + (c >> 10)), static_cast<wchar_t>(0xDC00 + (c & 0x3FF))};
}

std::string utf8(const std::wstring& text) {
    const auto size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::string hex(UINT32 c) {
    char text[16]{};
    snprintf(text, sizeof(text), "0x%04X", c);
    return text;
}

// RtlGetVersion, since GetVersionEx reports the version the exe is manifested for.
std::string windows_name() {
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    const auto rtl_get_version =
        reinterpret_cast<LONG(WINAPI*)(OSVERSIONINFOW*)>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
    rtl_get_version(&version);
    wchar_t display_version[64]{};
    DWORD size = sizeof(display_version);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion", RRF_RT_REG_SZ, nullptr,
        display_version, &size);
    return std::string{version.dwBuildNumber >= 22000 ? "Windows 11 " : "Windows 10 "} + utf8(display_version);
}

std::wstring family_name(IDWriteFont* font) {
    ComPtr<IDWriteFontFamily> family{};
    ComPtr<IDWriteLocalizedStrings> names{};
    wchar_t name[128]{};
    if (font == nullptr || FAILED(font->GetFontFamily(&family)) || FAILED(family->GetFamilyNames(&names)) ||
        FAILED(names->GetString(0, name, 128))) {
        return {};
    }
    return name;
}

std::map<UINT32, std::wstring> fallback_picks(IDWriteFontFallback* fallback, IDWriteFontCollection* installed) {
    std::map<UINT32, std::wstring> picks{};
    for (UINT32 c = first_character; c < end_character; c++) {
        if (c >= 0xD800 && c <= 0xDFFF) {
            continue;
        }
        const auto text = utf16(c);
        Source source{text};
        UINT32 mapped{};
        ComPtr<IDWriteFont> font{};
        float scale{};
        fallback->MapCharacters(&source, 0, static_cast<UINT32>(text.size()), installed, missing_family, DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, &mapped, &font, &scale);
        if (auto family = family_name(font.Get()); !family.empty()) {
            picks[c] = family;
        }
    }
    return picks;
}

struct FallbackRange {
    UINT32 first;
    UINT32 last;
    std::vector<std::wstring> families;
};

class FallbackRanges {
public:
    FallbackRanges(const std::map<UINT32, std::wstring>& picks, IDWriteFontCollection* installed) : m_picks{picks}, m_installed{installed} {}

    // A range takes another family when that doesn't change what its earlier families pick.
    std::vector<FallbackRange> make() {
        std::vector<FallbackRange> ranges{};
        for (const auto& [c, want] : m_picks) {
            if (!ranges.empty()) {
                auto& current = ranges.back();
                const auto picked = pick(current.families, c);
                if (picked == want) {
                    current.last = c;
                    continue;
                }
                if (picked.empty() && current.families.size() < max_families &&
                    std::find(current.families.begin(), current.families.end(), want) == current.families.end()) {
                    current.families.push_back(want);
                    current.last = c;
                    continue;
                }
            }
            ranges.push_back({c, c, {want}});
        }
        return ranges;
    }

    std::vector<UINT32> wrong(const std::vector<FallbackRange>& ranges) {
        std::vector<UINT32> result{};
        for (const auto& [c, want] : m_picks) {
            const auto range = std::prev(std::upper_bound(ranges.begin(), ranges.end(), c, [](UINT32 value, const FallbackRange& range) {
                return value < range.first;
            }));
            if (pick(range->families, c) != want) {
                result.push_back(c);
            }
        }
        return result;
    }

    std::vector<std::wstring> missing() {
        std::vector<std::wstring> result{};
        for (const auto& [c, family] : m_picks) {
            if (font(family) == nullptr && std::find(result.begin(), result.end(), family) == result.end()) {
                result.push_back(family);
            }
        }
        return result;
    }

private:
    // A family that isn't installed has exactly what Windows picked it for.
    std::wstring pick(const std::vector<std::wstring>& families, UINT32 c) {
        for (const auto& family : families) {
            BOOL has = FALSE;
            if (auto f = font(family); f != nullptr) {
                f->HasCharacter(c, &has);
            } else {
                const auto picked = m_picks.find(c);
                has = picked != m_picks.end() && picked->second == family;
            }
            if (has) {
                return family;
            }
        }
        return {};
    }

    IDWriteFont* font(const std::wstring& family_name) {
        if (auto found = m_fonts.find(family_name); found != m_fonts.end()) {
            return found->second.Get();
        }
        UINT32 index{};
        BOOL exists{};
        ComPtr<IDWriteFontFamily> family{};
        ComPtr<IDWriteFont> font{};
        if (FAILED(m_installed->FindFamilyName(family_name.c_str(), &index, &exists)) || !exists ||
            FAILED(m_installed->GetFontFamily(index, &family)) ||
            FAILED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font))) {
            font = nullptr;
        }
        return m_fonts.emplace(family_name, font).first->second.Get();
    }

    const std::map<UINT32, std::wstring>& m_picks;
    IDWriteFontCollection* m_installed;
    std::map<std::wstring, ComPtr<IDWriteFont>> m_fonts{};
};

void write_fallback(std::ostream& out, const std::vector<FallbackRange>& ranges, const std::vector<UINT32>& wrong) {
    std::string exceptions{};
    for (const auto c : wrong) {
        char name[16]{};
        snprintf(name, sizeof(name), "U+%04X", c);
        exceptions += (exceptions.empty() ? " Wrong for " : ", ") + std::string{name};
    }
    out << "// Windows' font fallback, for Wine, whose own picks other fonts." << exceptions << (wrong.empty() ? "\n" : ".\n");
    out << "struct FallbackRange {\n    UINT32 first;\n    UINT32 last;\n";
    out << "    const wchar_t* families[" << max_families << "];\n};\n\n";
    out << "inline constexpr FallbackRange windows_fallback_ranges[] = {\n";
    for (const auto& range : ranges) {
        std::string names{};
        for (const auto& family : range.families) {
            names += (names.empty() ? "" : ", ") + std::string{"L\""} + utf8(family) + "\"";
        }
        out << "    {" << hex(range.first) << ", " << hex(range.last) << ", {" << names << "}},\n";
    }
    out << "};\n";
}

// What Windows' layout draws in the previous character's font: marks, joiners, skin tones and tags.
std::vector<std::pair<UINT32, UINT32>> attaching_ranges() {
    const auto attaches = [](UINT32 c) {
        const auto category = u_charType(static_cast<UChar32>(c));
        return category == U_NON_SPACING_MARK || category == U_COMBINING_SPACING_MARK || category == U_ENCLOSING_MARK ||
               (c >= 0x200C && c <= 0x200D) || (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xE0020 && c <= 0xE007F);
    };
    std::vector<std::pair<UINT32, UINT32>> ranges{};
    for (UINT32 c = 0; c <= 0x10FFFF; c++) {
        if (!attaches(c)) {
            continue;
        }
        if (!ranges.empty() && ranges.back().second == c - 1) {
            ranges.back().second = c;
        } else {
            ranges.emplace_back(c, c);
        }
    }
    return ranges;
}

std::string unicode_version() {
    UVersionInfo version{};
    char text[U_MAX_VERSION_STRING_LENGTH]{};
    u_getUnicodeVersion(version);
    u_versionToString(version, text);
    return text;
}

void write_attaching(std::ostream& out, const std::vector<std::pair<UINT32, UINT32>>& ranges) {
    out << "// Drawn in the previous character's font when it has them (Unicode " << unicode_version() << ").\n";
    out << "struct CharacterRange {\n    UINT32 first;\n    UINT32 last;\n};\n\n";
    out << "inline constexpr CharacterRange attaching_character_ranges[] = {\n";
    std::string row{};
    for (const auto& [first, last] : ranges) {
        const auto entry = "{" + hex(first) + ", " + hex(last) + "},";
        if (!row.empty() && row.size() + 1 + entry.size() > 116) {
            out << "    " << row << "\n";
            row.clear();
        }
        row += (row.empty() ? "" : " ") + entry;
    }
    out << "    " << row << "\n";
    out << "};\n\n";
    out << "inline bool attaches_to_previous(UINT32 c) {\n"
           "    const auto after = std::upper_bound(std::begin(attaching_character_ranges), std::end(attaching_character_ranges), c,\n"
           "        [](UINT32 value, const CharacterRange& range) { return value < range.first; });\n"
           "    return after != std::begin(attaching_character_ranges) && c <= std::prev(after)->last;\n"
           "}\n";
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        wprintf(L"usage: windows_tables <WindowsTables.hpp>\n");
        return 2;
    }

    ComPtr<IDWriteFactory2> factory{};
    ComPtr<IDWriteFontFallback> fallback{};
    ComPtr<IDWriteFontCollection> installed{};
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory2), &factory)) ||
        FAILED(factory->GetSystemFontFallback(&fallback)) || FAILED(factory->GetSystemFontCollection(&installed))) {
        wprintf(L"could not create DirectWrite\n");
        return 1;
    }
    const auto picks = fallback_picks(fallback.Get(), installed.Get());
    FallbackRanges fallback_ranges{picks, installed.Get()};
    const auto ranges = fallback_ranges.make();
    const auto wrong = fallback_ranges.wrong(ranges);
    const auto attaching = attaching_ranges();

    std::ofstream out{std::filesystem::path{argv[1]}, std::ios::binary};
    out << "#pragma once\n\n#include <algorithm>\n#include <iterator>\n\n#include <windows.h>\n\n";
    out << "// Generated on " << windows_name() << " by tools/windows_tables.\n\n";
    write_fallback(out, ranges, wrong);
    out << "\n";
    write_attaching(out, attaching);

    wprintf(L"fallback: %zu ranges for %zu characters, wrong for", ranges.size(), picks.size());
    for (const auto c : wrong) {
        wprintf(L" %X:%ls", c, picks.at(c).c_str());
    }
    wprintf(wrong.empty() ? L" none\n" : L"\n");
    for (const auto& family : fallback_ranges.missing()) {
        wprintf(L"  no installed font for %ls\n", family.c_str());
    }

    wprintf(L"attaching characters: %zu ranges, Unicode %hs\n", attaching.size(), unicode_version().c_str());
    return 0;
}
