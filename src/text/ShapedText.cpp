#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <string>

#include "Factories.hpp"
#include "Wine.hpp"
#include "text/ShapedText.hpp"
#include "text/Utf16.hpp"
#include "text/WindowsTables.hpp"

using Microsoft::WRL::ComPtr;

namespace {
struct FontRun {
    UINT32 position{};
    UINT32 length{};
    IDWriteFontFace* face{};
    float em_size{};
    DWRITE_MEASURING_MODE measuring_mode{};
};

void add_face(ShapedText& text, IDWriteFontFace* face) {
    if (std::none_of(text.faces.begin(), text.faces.end(), [face](const auto& f) { return f.Get() == face; })) {
        text.faces.emplace_back(face);
    }
}

// An emoji sequence drawn as one inline object. With no glyphs, a hidden selector.
class JoinedSequence final : public IDWriteInlineObject {
public:
    JoinedSequence(IDWriteFontFace* face, float em_size, DWRITE_MEASURING_MODE measuring_mode, std::vector<UINT16> glyphs,
        std::vector<float> advances, std::vector<DWRITE_GLYPH_OFFSET> offsets)
        : m_face{face}, m_em_size{em_size}, m_measuring_mode{measuring_mode}, m_glyphs{std::move(glyphs)},
          m_advances{std::move(advances)}, m_offsets{std::move(offsets)} {
        DWRITE_FONT_METRICS metrics{};
        face->GetMetrics(&metrics);
        const float scale = em_size / metrics.designUnitsPerEm;
        m_baseline = metrics.ascent * scale;
        m_height = (metrics.ascent + metrics.descent) * scale;
        for (auto advance : m_advances) {
            m_width += advance;
        }
    }

    float baseline() const { return m_baseline; }

    void append_to(ShapedText& text, float origin_x, float baseline) const {
        add_face(text, m_face.Get());
        float pen = origin_x;
        for (size_t i = 0; i < m_glyphs.size(); i++) {
            ShapedText::Glyph g{};
            g.face = m_face.Get();
            g.em_size = m_em_size;
            g.index = m_glyphs[i];
            g.measuring_mode = m_measuring_mode;
            g.x = pen + m_offsets[i].advanceOffset;
            g.baseline = baseline;
            g.rise = m_offsets[i].ascenderOffset;
            text.glyphs.push_back(g);
            pen += m_advances[i];
        }
    }

    // Never called: GlyphCollector draws it.
    HRESULT STDMETHODCALLTYPE Draw(void*, IDWriteTextRenderer*, FLOAT, FLOAT, BOOL, BOOL, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetMetrics(DWRITE_INLINE_OBJECT_METRICS* metrics) noexcept override {
        *metrics = {m_width, m_height, m_baseline, FALSE};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOverhangMetrics(DWRITE_OVERHANG_METRICS* overhangs) noexcept override {
        *overhangs = {};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetBreakConditions(DWRITE_BREAK_CONDITION* before, DWRITE_BREAK_CONDITION* after) noexcept override {
        *before = DWRITE_BREAK_CONDITION_NEUTRAL;
        *after = DWRITE_BREAK_CONDITION_NEUTRAL;
        return S_OK;
    }

    // The layout holds a reference.
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (riid == __uuidof(IDWriteInlineObject) || riid == __uuidof(IUnknown)) {
            AddRef();
            *object = this;
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_references; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto left = --m_references;
        if (left == 0) {
            delete this;
        }
        return left;
    }

private:
    std::atomic<ULONG> m_references{1};
    ComPtr<IDWriteFontFace> m_face{};
    float m_em_size{};
    DWRITE_MEASURING_MODE m_measuring_mode{};
    std::vector<UINT16> m_glyphs{};
    std::vector<float> m_advances{};
    std::vector<DWRITE_GLYPH_OFFSET> m_offsets{};
    float m_width{};
    float m_height{};
    float m_baseline{};
};

struct Line {
    float top{};
    float bottom{};
    float baseline{};
};

std::vector<Line> lines_of(IDWriteTextLayout* layout) {
    UINT32 count{};
    layout->GetLineMetrics(nullptr, 0, &count);
    std::vector<DWRITE_LINE_METRICS> metrics(count);
    if (FAILED(layout->GetLineMetrics(metrics.data(), count, &count))) {
        return {};
    }
    std::vector<Line> lines{};
    float top = 0.0f;
    for (const auto& line : metrics) {
        lines.push_back({top, top + line.height, top + line.baseline});
        top += line.height;
    }
    return lines;
}

class GlyphCollector : public IDWriteTextRenderer {
public:
    GlyphCollector(ShapedText& text, std::vector<FontRun>* runs, const std::vector<Line>& lines)
        : m_text{text}, m_runs{runs}, m_lines{lines} {}

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT baseline_x, FLOAT baseline_y, DWRITE_MEASURING_MODE measuring_mode,
        const DWRITE_GLYPH_RUN* run, const DWRITE_GLYPH_RUN_DESCRIPTION* description, IUnknown*) noexcept override {
        auto face = run->fontFace;
        add_face(m_text, face);
        if (m_runs != nullptr && run->glyphCount > 0) {
            m_runs->push_back({description->textPosition, description->stringLength, face, run->fontEmSize, measuring_mode});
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

    // Wine puts inline objects at the top of their line, so move them to its baseline.
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT origin_x, FLOAT origin_y, IDWriteInlineObject* object, BOOL, BOOL,
        IUnknown*) noexcept override {
        const auto sequence = static_cast<JoinedSequence*>(object);
        // The layout snaps baselines to whole pixels.
        auto baseline = origin_y + sequence->baseline();
        for (const auto& line : m_lines) {
            if (line.top <= baseline && baseline < line.bottom) {
                baseline = std::round(line.baseline);
                break;
            }
        }
        sequence->append_to(m_text, origin_x, baseline);
        return S_OK;
    }

    // d2d has no underline or strikethrough.
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) noexcept override {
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
    std::vector<FontRun>* m_runs;
    const std::vector<Line>& m_lines;
};

void collect(IDWriteTextLayout* layout, ShapedText& text, std::vector<FontRun>* runs, const std::vector<Line>& lines = {}) {
    GlyphCollector collector{text, runs, lines};
    if (FAILED(layout->Draw(nullptr, &collector, 0.0f, 0.0f))) {
        throw std::runtime_error{"Failed to walk dwrite text layout"};
    }
}

UINT32 character_at(const std::wstring& text, size_t position, UINT32& units) {
    return next_character(text.data() + position, text.size() - position, units);
}

bool is_selector(UINT32 c) {
    return c == 0xFE0E || c == 0xFE0F;
}

constexpr UINT32 joiner = 0x200D;

bool is_tag(UINT32 c) {
    return c >= 0xE0020 && c <= 0xE007F;
}

// Not letters: Arabic and Indic text takes joiners too, and Wine already shapes it.
bool starts_sequence(UINT32 c) {
    return (c >= 0x203C && c < 0x3300) || (c >= 0x1F000 && c < 0x20000) || (c >= '0' && c <= '9') || c == '#' || c == '*';
}

bool continues_sequence(UINT32 previous, UINT32 c) {
    return previous == joiner || c == joiner || is_selector(c) || c == 0x20E3 || (c >= 0x1F3FB && c <= 0x1F3FF) || is_tag(c);
}

bool shape(IDWriteFontFace* face, float em_size, const std::wstring& text, std::vector<UINT16>& glyphs, std::vector<float>& advances,
    std::vector<DWRITE_GLYPH_OFFSET>& offsets) {
    ComPtr<IDWriteTextAnalyzer> analyzer{};
    if (FAILED(dwrite_factory()->CreateTextAnalyzer(&analyzer))) {
        return false;
    }

    const auto length = static_cast<UINT32>(text.size());
    const UINT32 max_glyphs = length * 3 / 2 + 16;
    std::vector<UINT16> clusters(length);
    std::vector<DWRITE_SHAPING_TEXT_PROPERTIES> text_props(length);
    std::vector<DWRITE_SHAPING_GLYPH_PROPERTIES> glyph_props(max_glyphs);
    glyphs.resize(max_glyphs);
    UINT32 count{};

    // Emoji are the Common script, analysis 0.
    const DWRITE_SCRIPT_ANALYSIS script{};
    if (FAILED(analyzer->GetGlyphs(text.c_str(), length, face, FALSE, FALSE, &script, nullptr, nullptr, nullptr, nullptr, 0, max_glyphs,
            clusters.data(), text_props.data(), glyphs.data(), glyph_props.data(), &count))) {
        return false;
    }
    glyphs.resize(count);
    advances.resize(count);
    offsets.resize(count);
    if (FAILED(analyzer->GetGlyphPlacements(text.c_str(), clusters.data(), text_props.data(), length, glyphs.data(),
            glyph_props.data(), count, face, em_size, FALSE, FALSE, &script, nullptr, nullptr, nullptr, 0, advances.data(),
            offsets.data()))) {
        return false;
    }

    // Windows draws leftover joiners and tags as nothing; the font's own glyphs can be visible.
    const UINT32 space_character = L' ';
    UINT16 space{};
    face->GetGlyphIndices(&space_character, 1, &space);
    for (UINT32 k = 0; k < length;) {
        UINT32 units{};
        const auto c = character_at(text, k, units);
        UINT16 glyph{};
        if ((c == joiner || is_tag(c)) && SUCCEEDED(face->GetGlyphIndices(&c, 1, &glyph)) && glyph != 0) {
            for (UINT32 i = 0; i < count; i++) {
                if (glyphs[i] == glyph) {
                    glyphs[i] = space;
                    advances[i] = 0.0f;
                }
            }
        }
        k += units;
    }
    return true;
}

// Selectors don't count: Windows drops them when the font lacks them.
bool has_all(IDWriteFontFace* face, const std::wstring& text, UINT32 start, UINT32 end) {
    for (auto k = start; k < end;) {
        UINT32 units{};
        const auto c = character_at(text, k, units);
        UINT16 glyph{};
        if (!is_selector(c) && (FAILED(face->GetGlyphIndices(&c, 1, &glyph)) || glyph == 0)) {
            return false;
        }
        k += units;
    }
    return true;
}

// Like Windows: shaped in the first character's font if it has the whole sequence. Fonts' sequences omit selectors.
ComPtr<JoinedSequence> join(const std::vector<FontRun>& runs, const std::wstring& text, UINT32 start, UINT32 end) {
    const auto first = std::find_if(
        runs.begin(), runs.end(), [start](const FontRun& run) { return run.position <= start && start < run.position + run.length; });
    if (first == runs.end() || !has_all(first->face, text, start, end)) {
        return nullptr;
    }

    std::wstring sequence{};
    for (auto k = start; k < end;) {
        UINT32 units{};
        if (!is_selector(character_at(text, k, units))) {
            sequence.append(text, k, units);
        }
        k += units;
    }

    std::vector<UINT16> glyphs{};
    std::vector<float> advances{};
    std::vector<DWRITE_GLYPH_OFFSET> offsets{};
    if (!shape(first->face, first->em_size, sequence, glyphs, advances, offsets)) {
        return nullptr;
    }
    ComPtr<JoinedSequence> joined{};
    joined.Attach(new JoinedSequence{
        first->face, first->em_size, first->measuring_mode, std::move(glyphs), std::move(advances), std::move(offsets)});
    return joined;
}

// Wine splits emoji sequences at joiners, so each becomes one inline object.
bool join_sequences(IDWriteTextLayout* layout, const std::vector<FontRun>& runs, const std::wstring& text) {
    bool joined = false;
    for (UINT32 p = 0; p < text.size();) {
        UINT32 units{};
        auto previous = character_at(text, p, units);
        if (!starts_sequence(previous)) {
            p += units;
            continue;
        }
        auto end = p + units;
        while (end < text.size()) {
            UINT32 next_units{};
            const auto c = character_at(text, end, next_units);
            if (!continues_sequence(previous, c)) {
                break;
            }
            previous = c;
            end += next_units;
        }

        if (end > p + units) {
            if (auto sequence = join(runs, text, p, end); sequence != nullptr) {
                layout->SetInlineObject(sequence.Get(), {p, end - p});
                joined = true;
            }
        }
        p = end;
    }
    return joined;
}

bool is_variation_selector(UINT32 c) {
    return (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0100 && c <= 0xE01EF);
}

std::wstring family_of(IDWriteFontFace* face) {
    ComPtr<IDWriteFontFace3> face3{};
    ComPtr<IDWriteLocalizedStrings> names{};
    UINT32 length{};
    if (FAILED(face->QueryInterface(IID_PPV_ARGS(&face3))) || FAILED(face3->GetFamilyNames(&names)) ||
        FAILED(names->GetStringLength(0, &length))) {
        return {};
    }
    std::wstring name(length + 1, L'\0');
    if (FAILED(names->GetString(0, name.data(), length + 1))) {
        return {};
    }
    name.resize(length);
    return name;
}

// Wine maps the marks after an inline object again, so keep them in its font.
void keep_marks_after(IDWriteTextLayout* layout, IDWriteFontFace* face, const std::wstring& text, UINT32 position) {
    auto end = position;
    while (end < text.size()) {
        UINT32 units{};
        const auto c = character_at(text, end, units);
        UINT16 glyph{};
        if (!attaches_to_previous(c) || is_variation_selector(c) || FAILED(face->GetGlyphIndices(&c, 1, &glyph)) || glyph == 0) {
            break;
        }
        end += units;
    }
    if (const auto family = family_of(face); end > position && !family.empty()) {
        layout->SetFontFamilyName(family.c_str(), {position, end - position});
    }
}

bool is_line_break(UINT32 c) {
    return (c >= 0x0A && c <= 0x0D) || c == 0x85 || c == 0x2028 || c == 0x2029;
}

// Windows draws a selector the font lacks as nothing after a character, Wine as a box.
bool hide_selectors(IDWriteTextLayout* layout, const std::vector<FontRun>& runs, const std::wstring& text) {
    bool hidden = false;
    bool follows_character = false;
    for (UINT32 p = 0; p < text.size();) {
        UINT32 units{};
        const auto c = character_at(text, p, units);
        if (!attaches_to_previous(c)) {
            follows_character = !is_line_break(c);
        }
        const auto run = std::find_if(runs.begin(), runs.end(), [p](const FontRun& r) { return r.position <= p && p < r.position + r.length; });
        ComPtr<IDWriteInlineObject> object{};
        DWRITE_TEXT_RANGE range{};
        UINT16 glyph{};
        if (is_variation_selector(c) && follows_character && run != runs.end() && SUCCEEDED(layout->GetInlineObject(p, &object, &range)) &&
            object == nullptr && SUCCEEDED(run->face->GetGlyphIndices(&c, 1, &glyph)) && glyph == 0) {
            ComPtr<JoinedSequence> nothing{};
            nothing.Attach(new JoinedSequence{run->face, run->em_size, run->measuring_mode, {}, {}, {}});
            layout->SetInlineObject(nothing.Get(), {p, units});
            keep_marks_after(layout, run->face, text, p + units);
            hidden = true;
        }
        p += units;
    }
    return hidden;
}

} // namespace

std::shared_ptr<const ShapedText> ShapedText::build(IDWriteTextLayout* layout, const std::wstring& text_string) {
    auto text = std::make_shared<ShapedText>();

    // Only Wine needs these.
    const bool wine = running_under_wine();
    std::vector<FontRun> runs{};
    collect(layout, *text, wine ? &runs : nullptr);
    const bool joined = wine && join_sequences(layout, runs, text_string);
    const bool hidden = wine && hide_selectors(layout, runs, text_string);
    if (joined || hidden) {
        text->glyphs.clear();
        collect(layout, *text, nullptr, lines_of(layout));
    }

    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics))) {
        throw std::runtime_error{"Failed to measure dwrite text layout"};
    }
    text->width = metrics.width;
    text->height = metrics.height;

    return text;
}
