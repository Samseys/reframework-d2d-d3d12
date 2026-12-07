#include <algorithm>
#include <cmath>
#include <numbers>

#include "draw/Tessellator.hpp"

namespace {
constexpr float PI = std::numbers::pi_v<float>;

// Direct2D's default miter limit: a corner moves at most 10 times as far as its edges.
constexpr float MAX_INVERSE_LENGTH2 = 100.0f;

uint32_t transparent(uint32_t color) {
    return color & 0x00FFFFFF;
}

uint32_t scale_alpha(uint32_t color, float factor) {
    const auto alpha = (uint32_t)((color >> 24) * factor + 0.5f);
    return (color & 0x00FFFFFF) | (alpha << 24);
}

Point operator+(Point a, Point b) {
    return {a.x + b.x, a.y + b.y};
}

Point operator-(Point a, Point b) {
    return {a.x - b.x, a.y - b.y};
}

Point operator*(Point a, float s) {
    return {a.x * s, a.y * s};
}

bool is_zero(Point p) {
    return p.x == 0.0f && p.y == 0.0f;
}

// Shoelace formula. Positive for the winding whose edge normals (below) point outward.
float twice_area(std::span<const Point> points) {
    float area = 0.0f;
    for (size_t i = 0; i < points.size(); i++) {
        const auto& p = points[i];
        const auto& q = points[(i + 1) % points.size()];
        area += p.x * q.y - q.x * p.y;
    }
    return area;
}

// Positive when a, b, c turn the same way as a polygon with a positive twice_area.
float cross(Point a, Point b, Point c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// The unit normal on the right of a -> b (y down), 0 when a == b.
Point edge_normal(Point a, Point b) {
    const auto d = b - a;
    const auto length2 = d.x * d.x + d.y * d.y;
    if (length2 <= 0.0f) {
        return {};
    }
    const auto inverse = 1.0f / std::sqrt(length2);
    return {d.y * inverse, -d.x * inverse};
}

bool in_triangle(Point p, Point a, Point b, Point c, float orientation) {
    return cross(a, b, p) * orientation >= 0.0f && cross(b, c, p) * orientation >= 0.0f && cross(c, a, p) * orientation >= 0.0f;
}

bool same(Point a, Point b) {
    return a.x == b.x && a.y == b.y;
}
} // namespace

int Tessellator::circle_segments(float radius) {
    if (radius <= 0.0f) {
        return 4;
    }
    const auto error = std::min(MAX_ERROR, radius);
    const auto segments = (int)std::ceil(PI / std::acos(1.0f - error / radius));
    return std::clamp((segments + 1) / 2 * 2, 4, 512);
}

int Tessellator::arc_segments(float radius, float sweep) {
    return std::max(1, (int)std::ceil(circle_segments(radius) * std::abs(sweep) / (2.0f * PI)));
}

void Tessellator::add_arc(std::vector<Point>& points, Point center, Point radius, float start, float end, int segments) {
    if (segments <= 0) {
        segments = arc_segments(std::max(radius.x, radius.y), end - start);
    }
    for (int i = 0; i <= segments; i++) {
        const auto a = start + (end - start) * ((float)i / segments);
        points.push_back({center.x + std::cos(a) * radius.x, center.y + std::sin(a) * radius.y});
    }
}

void Tessellator::compute_normals(std::span<const Point> points, bool closed, float orientation) {
    const auto n = points.size();
    m_normals.assign(n, {});

    for (size_t i = 0; i < n; i++) {
        const auto before = (i > 0 || closed) ? edge_normal(points[(i + n - 1) % n], points[i]) : Point{};
        const auto after = (i + 1 < n || closed) ? edge_normal(points[i], points[(i + 1) % n]) : Point{};

        // A missing or zero-length edge leaves the other one's normal as it is.
        auto normal = is_zero(before) ? after : before;
        if (!is_zero(before) && !is_zero(after)) {
            normal = (before + after) * 0.5f;
            const auto length2 = normal.x * normal.x + normal.y * normal.y;
            normal = length2 > 0.0f ? normal * std::min(1.0f / length2, MAX_INVERSE_LENGTH2) : after;
        }
        m_normals[i] = normal * orientation;
    }
}

void Tessellator::fill(Mesh& mesh, std::span<const Point> points, uint32_t color, Triangulation triangulation) {
    const auto n = points.size();
    if (n < 3) {
        return;
    }
    const auto area = twice_area(points);
    if (area == 0.0f) {
        return;
    }
    const auto orientation = area > 0.0f ? 1.0f : -1.0f;
    compute_normals(points, true, orientation);

    // Inner vertex 2i, outer 2i + 1, half a pixel each side of the edge.
    const auto first = (uint32_t)mesh.vertices().size();
    for (size_t i = 0; i < n; i++) {
        mesh.add_vertex(points[i] - m_normals[i] * 0.5f, {}, color);
        mesh.add_vertex(points[i] + m_normals[i] * 0.5f, {}, transparent(color));
    }
    const auto inner = [first](size_t i) { return first + (uint32_t)i * 2; };
    const auto outer = [first](size_t i) { return first + (uint32_t)i * 2 + 1; };

    switch (triangulation) {
    case Triangulation::Fan:
        for (size_t i = 1; i + 1 < n; i++) {
            mesh.add_triangle(inner(0), inner(i), inner(i + 1));
        }
        break;
    case Triangulation::Strip:
        for (size_t i = 0; i + 1 < n / 2; i++) {
            mesh.add_triangle(inner(i), inner(i + 1), inner(n - 2 - i));
            mesh.add_triangle(inner(i), inner(n - 2 - i), inner(n - 1 - i));
        }
        break;
    case Triangulation::Ears:
        triangulate_ears(mesh, points, first, orientation);
        break;
    }

    for (size_t i = 0; i < n; i++) {
        const auto j = (i + 1) % n;
        mesh.add_triangle(inner(i), inner(j), outer(j));
        mesh.add_triangle(outer(j), outer(i), inner(i));
    }
}

// Ear clipping. Quadratic or worse: for small polygons.
void Tessellator::triangulate_ears(Mesh& mesh, std::span<const Point> points, uint32_t first_vertex, float orientation) {
    const auto inner = [first_vertex](uint32_t i) { return first_vertex + i * 2; };

    m_remaining.resize(points.size());
    for (uint32_t i = 0; i < m_remaining.size(); i++) {
        m_remaining[i] = i;
    }

    const auto is_ear = [&](uint32_t a, uint32_t b, uint32_t c) {
        const auto pa = points[a], pb = points[b], pc = points[c];
        if (cross(pa, pb, pc) * orientation <= 0.0f) {
            return false;
        }
        return std::none_of(m_remaining.begin(), m_remaining.end(), [&](uint32_t v) {
            const auto p = points[v];
            return !same(p, pa) && !same(p, pb) && !same(p, pc) && in_triangle(p, pa, pb, pc, orientation);
        });
    };

    size_t start = 0;
    while (m_remaining.size() > 3) {
        const auto count = m_remaining.size();
        auto corner = start % count;
        for (size_t tried = 0; tried < count; tried++) {
            const auto k = (start + tried) % count;
            if (is_ear(m_remaining[(k + count - 1) % count], m_remaining[k], m_remaining[(k + 1) % count])) {
                corner = k;
                break;
            }
        }
        // With no ear found (a self-intersecting or degenerate polygon) the first corner goes anyway, so this ends.
        mesh.add_triangle(inner(m_remaining[(corner + count - 1) % count]), inner(m_remaining[corner]),
            inner(m_remaining[(corner + 1) % count]));
        m_remaining.erase(m_remaining.begin() + corner);
        start = corner;
    }
    mesh.add_triangle(inner(m_remaining[0]), inner(m_remaining[1]), inner(m_remaining[2]));
}

void Tessellator::stroke(Mesh& mesh, std::span<const Point> points, uint32_t color, float thickness, bool closed) {
    if (closed && points.size() > 2 && same(points.front(), points.back())) {
        points = points.first(points.size() - 1);
    }
    const auto n = points.size();
    if (n < 2 || thickness <= 0.0f) {
        return;
    }

    // Thinner than a pixel: a 1 px line, fainter.
    if (thickness < 1.0f) {
        color = scale_alpha(color, thickness);
        thickness = 1.0f;
    }
    const auto solid = (thickness - 1.0f) * 0.5f;
    const auto edge = solid + 1.0f;

    compute_normals(points, closed, 1.0f);

    // Four vertices across each point: transparent, solid, solid, transparent.
    const auto first = (uint32_t)mesh.vertices().size();
    for (size_t i = 0; i < n; i++) {
        mesh.add_vertex(points[i] + m_normals[i] * edge, {}, transparent(color));
        mesh.add_vertex(points[i] + m_normals[i] * solid, {}, color);
        mesh.add_vertex(points[i] - m_normals[i] * solid, {}, color);
        mesh.add_vertex(points[i] - m_normals[i] * edge, {}, transparent(color));
    }
    const auto vertex = [first](size_t point, uint32_t across) { return first + (uint32_t)point * 4 + across; };

    const auto segments = closed ? n : n - 1;
    for (size_t i = 0; i < segments; i++) {
        const auto j = (i + 1) % n;
        for (uint32_t k = 0; k < 3; k++) {
            mesh.add_triangle(vertex(i, k), vertex(j, k), vertex(j, k + 1));
            mesh.add_triangle(vertex(j, k + 1), vertex(i, k + 1), vertex(i, k));
        }
    }
}

void Tessellator::rect(Mesh& mesh, Point p0, Point p1, uint32_t color, Point uv0, Point uv1) {
    mesh.add_quad({p0.x, p0.y, uv0.x, uv0.y, color}, {p1.x, p0.y, uv1.x, uv0.y, color}, {p1.x, p1.y, uv1.x, uv1.y, color},
        {p0.x, p1.y, uv0.x, uv1.y, color});
}
