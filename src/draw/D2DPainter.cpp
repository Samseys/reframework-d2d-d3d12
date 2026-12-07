#include <algorithm>
#include <cmath>
#include <numbers>

#include "text/GlyphCache.hpp"

#include "draw/D2DPainter.hpp"

namespace {
constexpr auto PI = std::numbers::pi_v<float>;

using Triangulation = Tessellator::Triangulation;

uint32_t to_rgba(unsigned int argb) {
    const auto a = (argb >> 24) & 0xFF;
    const auto r = (argb >> 16) & 0xFF;
    const auto g = (argb >> 8) & 0xFF;
    const auto b = argb & 0xFF;
    return r | (g << 8) | (b << 16) | (a << 24);
}

float to_radians(float degrees) {
    return degrees * (PI / 180.0f);
}

// Same clamping as the Direct2D version.
bool normalize_angles(float& startAngle, float& sweepAngle) {
    if (startAngle < 0) {
        startAngle += 360.0f;
    }
    startAngle = std::clamp(startAngle, 0.0f, 360.0f);
    sweepAngle = std::clamp(sweepAngle, 0.0f, 360.0f);
    return sweepAngle != 0.0f;
}

// Clockwise covers [start, start + sweep], counterclockwise [start - sweep, start] (radians, y down).
std::pair<float, float> arc_range(float startAngle, float sweepAngle, bool clockwise) {
    const auto a0 = clockwise ? startAngle : startAngle - sweepAngle;
    return {to_radians(a0), to_radians(a0 + sweepAngle)};
}
} // namespace

D2DPainter::D2DPainter(int width, int height)
    : m_width{width}
    , m_height{height} {
    m_white_texture = std::make_shared<CpuTexture>(CpuTexture::Format::R8, 1, 1, std::vector<uint8_t>{255});
}

void D2DPainter::begin(Mesh& mesh, GpuTextures& textures) {
    m_mesh = &mesh;
    m_textures = &textures;
    m_white = textures.get(m_white_texture).ptr;
    D2DFont::start_update();
    GlyphCache::get().start_update();
}

void D2DPainter::end() {
    m_mesh = nullptr;
    m_textures = nullptr;
}

void D2DPainter::add_ellipse(float centerX, float centerY, float radiusX, float radiusY, int segments) {
    Tessellator::add_arc(m_points, {centerX, centerY}, {radiusX, radiusY}, 0.0f, 2.0f * PI, segments);
    m_points.pop_back(); // the same as the first
}

void D2DPainter::add_rounded_rect(float x, float y, float w, float h, float radiusX, float radiusY) {
    const auto rx = std::clamp(radiusX, 0.0f, w / 2.0f);
    const auto ry = std::clamp(radiusY, 0.0f, h / 2.0f);

    if (rx <= 0.0f || ry <= 0.0f) {
        m_points.insert(m_points.end(), {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}});
        return;
    }

    const Point radius{rx, ry};
    Tessellator::add_arc(m_points, {x + rx, y + ry}, radius, PI, PI * 1.5f);
    Tessellator::add_arc(m_points, {x + w - rx, y + ry}, radius, PI * 1.5f, PI * 2.0f);
    Tessellator::add_arc(m_points, {x + w - rx, y + h - ry}, radius, 0.0f, PI * 0.5f);
    Tessellator::add_arc(m_points, {x + rx, y + h - ry}, radius, PI * 0.5f, PI);
}

void D2DPainter::stroke(unsigned int color, float thickness, bool closed) {
    m_mesh->set_texture(m_white);
    m_tessellator.stroke(*m_mesh, m_points, to_rgba(color), thickness, closed);
    m_points.clear();
}

void D2DPainter::fill(unsigned int color, Triangulation triangulation) {
    m_mesh->set_texture(m_white);
    m_tessellator.fill(*m_mesh, m_points, to_rgba(color), triangulation);
    m_points.clear();
}

void D2DPainter::text(std::shared_ptr<D2DFont>& font, const std::string& text, float x, float y, unsigned int color) {
    auto shaped = font->shape(text);
    GlyphCache::get().draw(*shaped, *m_mesh, *m_textures, x, y, to_rgba(color));
}

void D2DPainter::fill_rect(float x, float y, float w, float h, unsigned int color) {
    m_mesh->set_texture(m_white);
    Tessellator::rect(*m_mesh, {x, y}, {x + w, y + h}, to_rgba(color));
}

void D2DPainter::outline_rect(float x, float y, float w, float h, float thickness, unsigned int color) {
    add_rounded_rect(x, y, w, h, 0.0f, 0.0f);
    stroke(color, thickness, true);
}

void D2DPainter::rounded_rect(float x, float y, float w, float h, float radiusX, float radiusY, float thickness, unsigned int color) {
    add_rounded_rect(x, y, w, h, radiusX, radiusY);
    stroke(color, thickness, true);
}

void D2DPainter::fill_rounded_rect(float x, float y, float w, float h, float radiusX, float radiusY, unsigned int color) {
    if (radiusX <= 0.0f || radiusY <= 0.0f) {
        return fill_rect(x, y, w, h, color);
    }
    add_rounded_rect(x, y, w, h, radiusX, radiusY);
    fill(color, Triangulation::Fan);
}

void D2DPainter::quad(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4, float thickness, unsigned int color) {
    m_points.insert(m_points.end(), {{x1, y1}, {x2, y2}, {x3, y3}, {x4, y4}});
    stroke(color, thickness, true);
}

void D2DPainter::fill_quad(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4, unsigned int color) {
    // Direct2D fills any quad, so don't assume it is convex.
    m_points.insert(m_points.end(), {{x1, y1}, {x2, y2}, {x3, y3}, {x4, y4}});
    fill(color, Triangulation::Ears);
}

void D2DPainter::line(float x1, float y1, float x2, float y2, float thickness, unsigned int color) {
    m_points.insert(m_points.end(), {{x1, y1}, {x2, y2}});
    stroke(color, thickness, false);
}

void D2DPainter::image(std::shared_ptr<D2DImage>& image, float x, float y, float alpha) {
    auto [w, h] = image->size();
    this->image(image, x, y, (float)w, (float)h, alpha);
}

void D2DPainter::image(std::shared_ptr<D2DImage>& image, float x, float y, float w, float h, float alpha) {
    const auto texture = m_textures->get(image->texture());
    if (texture.ptr == 0) {
        return;
    }
    const auto a = (unsigned int)(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
    m_mesh->set_texture(texture.ptr);
    Tessellator::rect(*m_mesh, {x, y}, {x + w, y + h}, to_rgba((a << 24) | 0xFFFFFF));
}

void D2DPainter::fill_circle(float centerX, float centerY, float radius, unsigned int color) {
    fill_circle(centerX, centerY, radius, radius, color);
}

void D2DPainter::fill_circle(float centerX, float centerY, float radiusX, float radiusY, unsigned int color) {
    add_ellipse(centerX, centerY, radiusX, radiusY, Tessellator::circle_segments(std::max(radiusX, radiusY)));
    fill(color, Triangulation::Fan);
}

void D2DPainter::circle(float centerX, float centerY, float radius, float thickness, unsigned int color) {
    circle(centerX, centerY, radius, radius, thickness, color);
}

void D2DPainter::circle(float centerX, float centerY, float radiusX, float radiusY, float thickness, unsigned int color) {
    add_ellipse(centerX, centerY, radiusX, radiusY, Tessellator::circle_segments(std::max(radiusX, radiusY)));
    stroke(color, thickness, true);
}

void D2DPainter::pie(float centerX, float centerY, float radius, float startAngle, float sweepAngle, float thickness,
    unsigned int color, bool clockwise) {
    if (!normalize_angles(startAngle, sweepAngle)) {
        return;
    }
    if (sweepAngle == 360.0f) {
        if (thickness == 0) {
            return fill_circle(centerX, centerY, radius, color);
        }
        return circle(centerX, centerY, radius, thickness, color);
    }

    // The center first: a fan from it covers any sweep.
    const auto [a0, a1] = arc_range(startAngle, sweepAngle, clockwise);
    m_points.push_back({centerX, centerY});
    Tessellator::add_arc(m_points, {centerX, centerY}, {radius, radius}, a0, a1);

    if (thickness == 0) {
        fill(color, Triangulation::Fan);
    } else {
        stroke(color, thickness, true);
    }
}

void D2DPainter::ring(float centerX, float centerY, float outerRadius, float innerRadius, float thickness, unsigned int color) {
    const auto segments = Tessellator::circle_segments(outerRadius);

    if (thickness == 0) {
        // Filled: a circle stroked as wide as the ring.
        const auto middle = (outerRadius + innerRadius) / 2.0f;
        add_ellipse(centerX, centerY, middle, middle, segments);
        stroke(color, outerRadius - innerRadius, true);
    } else {
        add_ellipse(centerX, centerY, outerRadius, outerRadius, segments);
        stroke(color, thickness, true);
        add_ellipse(centerX, centerY, innerRadius, innerRadius, Tessellator::circle_segments(innerRadius));
        stroke(color, thickness, true);
    }
}

void D2DPainter::ring(float centerX, float centerY, float outerRadius, float innerRadius, float startAngle, float sweepAngle,
    float thickness, unsigned int color, bool clockwise) {
    if (!normalize_angles(startAngle, sweepAngle)) {
        return;
    }
    if (sweepAngle == 360.0f) {
        return ring(centerX, centerY, outerRadius, innerRadius, thickness, color);
    }

    // Outer arc forward, inner arc back, same point count: the strip pairs them.
    const auto [a0, a1] = arc_range(startAngle, sweepAngle, clockwise);
    const auto segments = Tessellator::arc_segments(outerRadius, a1 - a0);
    Tessellator::add_arc(m_points, {centerX, centerY}, {outerRadius, outerRadius}, a0, a1, segments);
    Tessellator::add_arc(m_points, {centerX, centerY}, {innerRadius, innerRadius}, a1, a0, segments);

    if (thickness == 0) {
        fill(color, Triangulation::Strip);
    } else {
        stroke(color, thickness, true);
    }
}
