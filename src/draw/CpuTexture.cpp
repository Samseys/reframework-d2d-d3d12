#include <algorithm>
#include <utility>

#include "draw/CpuTexture.hpp"

CpuTexture::CpuTexture(Format format, int width, int height, std::vector<uint8_t> pixels, Loader loader)
    : m_id{s_next_id++}
    , m_format{format}
    , m_width{width}
    , m_height{height}
    , m_pixels{std::move(pixels)}
    , m_loader{std::move(loader)} {
}

CpuTexture::~CpuTexture() {
    std::scoped_lock _{s_released_mutex};
    s_released.push_back(m_id);
}

void CpuTexture::mark_dirty(const Rect& rect) {
    if (m_dirty.width == 0) {
        m_dirty = rect;
        return;
    }
    const auto right = std::max(m_dirty.x + m_dirty.width, rect.x + rect.width);
    const auto bottom = std::max(m_dirty.y + m_dirty.height, rect.y + rect.height);
    m_dirty.x = std::min(m_dirty.x, rect.x);
    m_dirty.y = std::min(m_dirty.y, rect.y);
    m_dirty.width = right - m_dirty.x;
    m_dirty.height = bottom - m_dirty.y;
}

bool CpuTexture::load_pixels() {
    const auto size = (size_t)m_width * m_height * bytes_per_pixel();
    if (m_pixels.size() == size) {
        return true;
    }
    if (m_loader) {
        m_pixels = m_loader();
    }
    return m_pixels.size() == size;
}

void CpuTexture::drop_pixels() {
    if (m_loader) {
        m_pixels = {};
    }
}

std::vector<uint64_t> CpuTexture::take_released() {
    std::scoped_lock _{s_released_mutex};
    return std::exchange(s_released, {});
}
