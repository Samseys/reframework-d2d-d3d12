#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

// Outlives the renderer: after a device reset the next one uploads the pixels again.
class CpuTexture {
public:
    // Premultiplied. R8 is glyph coverage.
    enum class Format { RGBA8, R8 };

    // Reloads pixels freed after their upload. Empty when it can't.
    using Loader = std::function<std::vector<uint8_t>()>;

    struct Rect {
        int x{};
        int y{};
        int width{};
        int height{};
    };

    CpuTexture(Format format, int width, int height, std::vector<uint8_t> pixels, Loader loader = {});
    ~CpuTexture();

    CpuTexture(const CpuTexture&) = delete;
    CpuTexture& operator=(const CpuTexture&) = delete;

    uint64_t id() const { return m_id; }
    Format format() const { return m_format; }
    int width() const { return m_width; }
    int height() const { return m_height; }
    int bytes_per_pixel() const { return m_format == Format::RGBA8 ? 4 : 1; }

    uint8_t* pixels_at(int x, int y) { return m_pixels.data() + ((size_t)y * m_width + x) * bytes_per_pixel(); }
    const uint8_t* pixels_at(int x, int y) const { return m_pixels.data() + ((size_t)y * m_width + x) * bytes_per_pixel(); }

    // Zero width when nothing changed since the last upload.
    void mark_dirty(const Rect& rect);
    const Rect& dirty() const { return m_dirty; }
    void clear_dirty() { m_dirty = {}; }

    bool load_pixels();
    void drop_pixels();

    // From any thread. Ids are never reused.
    static std::vector<uint64_t> take_released();

private:
    static inline std::atomic<uint64_t> s_next_id{1};
    static inline std::mutex s_released_mutex{};
    static inline std::vector<uint64_t> s_released{};

    uint64_t m_id{};
    Format m_format{};
    int m_width{};
    int m_height{};
    std::vector<uint8_t> m_pixels{};
    Loader m_loader{};
    Rect m_dirty{};
};
