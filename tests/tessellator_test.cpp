#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <vector>

#include "draw/Tessellator.hpp"

namespace {
int g_failures = 0;

void check(bool ok, const char* what, int line) {
    if (!ok) {
        std::printf("FAIL line %d: %s\n", line, what);
        g_failures++;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

bool near(float a, float b, float tolerance = 1e-3f) {
    return std::abs(a - b) <= tolerance;
}

constexpr uint32_t WHITE = 0xFFFFFFFF;

uint32_t alpha(const Vertex& v) {
    return v.color >> 24;
}

float signed_area(const Vertex& a, const Vertex& b, const Vertex& c) {
    return ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) / 2.0f;
}

float polygon_area(const std::vector<Point>& points) {
    float area = 0.0f;
    for (size_t i = 0; i < points.size(); i++) {
        const auto& p = points[i];
        const auto& q = points[(i + 1) % points.size()];
        area += p.x * q.y - q.x * p.y;
    }
    return std::abs(area) / 2.0f;
}

struct Interior {
    int triangles{};
    float area{};       // sum of the triangles' areas
    bool same_winding{}; // none flipped, so none overlap another's back
};

// The fill's inside: the triangles with only opaque vertices.
Interior interior(const Mesh& mesh) {
    Interior result{};
    int positive = 0, negative = 0;
    const auto& v = mesh.vertices();
    const auto& idx = mesh.indices();
    for (size_t i = 0; i < idx.size(); i += 3) {
        const auto& a = v[idx[i]];
        const auto& b = v[idx[i + 1]];
        const auto& c = v[idx[i + 2]];
        if (alpha(a) == 0 || alpha(b) == 0 || alpha(c) == 0) {
            continue;
        }
        const auto area = signed_area(a, b, c);
        result.triangles++;
        result.area += std::abs(area);
        (area >= 0.0f ? positive : negative)++;
    }
    result.same_winding = positive == 0 || negative == 0;
    return result;
}

// The fill's inner outline: its even vertices.
std::vector<Point> inner_outline(const Mesh& mesh) {
    std::vector<Point> points{};
    for (size_t i = 0; i < mesh.vertices().size(); i += 2) {
        points.push_back({mesh.vertices()[i].x, mesh.vertices()[i].y});
    }
    return points;
}

void test_circle_segments() {
    CHECK(Tessellator::circle_segments(0.0f) == 4);
    CHECK(Tessellator::circle_segments(1.0f) >= 4);
    int previous = 0;
    for (float r : {1.0f, 5.0f, 20.0f, 100.0f, 1000.0f, 100000.0f}) {
        const auto segments = Tessellator::circle_segments(r);
        CHECK(segments % 2 == 0);
        CHECK(segments >= previous);
        CHECK(segments <= 512);
        previous = segments;
    }
    // The polygon's flat sides stay within MAX_ERROR of a 100 px circle.
    const auto segments = Tessellator::circle_segments(100.0f);
    const auto sagitta = 100.0f * (1.0f - std::cos(std::numbers::pi_v<float> / segments));
    CHECK(sagitta <= Tessellator::MAX_ERROR);
}

void test_square_fill(bool reversed) {
    std::vector<Point> square{{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    if (reversed) {
        std::reverse(square.begin(), square.end());
    }
    Mesh mesh{};
    Tessellator{}.fill(mesh, square, WHITE, Tessellator::Triangulation::Fan);

    CHECK(mesh.vertices().size() == 8);
    CHECK(mesh.indices().size() == (2 + 8) * 3);

    // Inner vertices half a pixel inside, outer half a pixel outside, whatever the winding.
    float min_inner = 1e9f, max_inner = -1e9f, min_outer = 1e9f, max_outer = -1e9f;
    for (const auto& v : mesh.vertices()) {
        auto& lo = alpha(v) == 0 ? min_outer : min_inner;
        auto& hi = alpha(v) == 0 ? max_outer : max_inner;
        lo = std::min({lo, v.x, v.y});
        hi = std::max({hi, v.x, v.y});
    }
    CHECK(near(min_inner, 0.5f) && near(max_inner, 9.5f));
    CHECK(near(min_outer, -0.5f) && near(max_outer, 10.5f));

    const auto inside = interior(mesh);
    CHECK(inside.triangles == 2);
    CHECK(near(inside.area, 81.0f));
}

void test_concave_fill() {
    // An L shape: the corner at (5, 5) is concave, so a fan would cover outside it.
    const std::vector<Point> l_shape{{0, 0}, {10, 0}, {10, 5}, {5, 5}, {5, 10}, {0, 10}};
    Mesh mesh{};
    Tessellator{}.fill(mesh, l_shape, WHITE, Tessellator::Triangulation::Ears);

    const auto inside = interior(mesh);
    CHECK(inside.triangles == 4);
    CHECK(inside.same_winding);
    CHECK(near(inside.area, polygon_area(inner_outline(mesh)), 1e-2f));
}

void test_ring_segment_fill() {
    // The strip pairs points, so both arcs get the outer one's segments.
    std::vector<Point> points{};
    const auto segments = Tessellator::arc_segments(40.0f, 4.0f);
    Tessellator::add_arc(points, {50, 50}, {40, 40}, 0.0f, 4.0f, segments);
    Tessellator::add_arc(points, {50, 50}, {20, 20}, 4.0f, 0.0f, segments);
    CHECK(points.size() == (size_t)(segments + 1) * 2);

    Mesh mesh{};
    Tessellator{}.fill(mesh, points, WHITE, Tessellator::Triangulation::Strip);

    const auto inside = interior(mesh);
    CHECK(inside.same_winding);
    CHECK(near(inside.area, polygon_area(inner_outline(mesh)), 0.5f));
}

void test_large_pie_fill() {
    // More than half a circle is concave at the center, but every point sees the center: a fan from it works.
    std::vector<Point> points{{0, 0}};
    Tessellator::add_arc(points, {0, 0}, {30, 30}, 0.0f, 5.0f);
    Mesh mesh{};
    Tessellator{}.fill(mesh, points, WHITE, Tessellator::Triangulation::Fan);

    const auto inside = interior(mesh);
    CHECK(inside.same_winding);
    CHECK(near(inside.area, polygon_area(inner_outline(mesh)), 0.5f));
}

void test_line_stroke() {
    const std::vector<Point> line{{0, 0}, {10, 0}};
    Mesh mesh{};
    Tessellator{}.stroke(mesh, line, WHITE, 3.0f, false);

    CHECK(mesh.vertices().size() == 8);
    CHECK(mesh.indices().size() == 3 * 6);
    // Solid 1 px each side of the line, fading to nothing 1 px further: half coverage at 1.5 px, half the thickness.
    for (const auto& v : mesh.vertices()) {
        CHECK(near(std::abs(v.y), alpha(v) == 0 ? 2.0f : 1.0f));
    }
}

void test_thin_stroke() {
    const std::vector<Point> line{{0, 0}, {10, 0}};
    Mesh mesh{};
    Tessellator{}.stroke(mesh, line, WHITE, 0.5f, false);
    for (const auto& v : mesh.vertices()) {
        CHECK(alpha(v) == 0 || alpha(v) == 128);
    }
}

void test_closed_stroke() {
    const std::vector<Point> square{{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    Mesh mesh{};
    Tessellator{}.stroke(mesh, square, WHITE, 1.0f, true);

    CHECK(mesh.indices().size() == 4 * 3 * 6);
    // Mitered corners: the outer fringe reaches 1 px out on both axes.
    float lo = 1e9f, hi = -1e9f;
    for (const auto& v : mesh.vertices()) {
        lo = std::min({lo, v.x, v.y});
        hi = std::max({hi, v.x, v.y});
    }
    CHECK(near(lo, -1.0f) && near(hi, 11.0f));

    // The last point repeating the first changes nothing.
    std::vector<Point> repeated = square;
    repeated.push_back(square.front());
    Mesh mesh2{};
    Tessellator{}.stroke(mesh2, repeated, WHITE, 1.0f, true);
    CHECK(mesh2.indices().size() == mesh.indices().size());
}

void test_duplicate_points() {
    // A rounded rect whose straight sides have length 0 repeats points; the fringe stays 0.5 px out.
    const std::vector<Point> points{{0, 0}, {10, 0}, {10, 0}, {10, 10}, {0, 10}};
    Mesh mesh{};
    Tessellator{}.fill(mesh, points, WHITE, Tessellator::Triangulation::Fan);
    for (const auto& v : mesh.vertices()) {
        CHECK(v.x >= -0.5f - 1e-3f && v.x <= 10.5f + 1e-3f && v.y >= -0.5f - 1e-3f && v.y <= 10.5f + 1e-3f);
    }
}

void test_batches() {
    Mesh mesh{};
    mesh.set_texture(1);
    Tessellator::rect(mesh, {0, 0}, {1, 1}, WHITE);
    Tessellator::rect(mesh, {0, 0}, {1, 1}, WHITE);
    mesh.set_texture(2);
    mesh.set_texture(2);
    Tessellator::rect(mesh, {0, 0}, {1, 1}, WHITE);
    mesh.set_texture(3);
    mesh.set_texture(1); // nothing drawn with 3: the batch is reused
    Tessellator::rect(mesh, {0, 0}, {1, 1}, WHITE);

    const auto& batches = mesh.batches();
    CHECK(batches.size() == 3);
    CHECK(batches[0].texture == 1 && batches[0].first_index == 0 && batches[0].index_count == 12);
    CHECK(batches[1].texture == 2 && batches[1].first_index == 12 && batches[1].index_count == 6);
    CHECK(batches[2].texture == 1 && batches[2].first_index == 18 && batches[2].index_count == 6);
}
} // namespace

int main() {
    test_circle_segments();
    test_square_fill(false);
    test_square_fill(true);
    test_concave_fill();
    test_ring_segment_fill();
    test_large_pie_fill();
    test_line_stroke();
    test_thin_stroke();
    test_closed_stroke();
    test_duplicate_points();
    test_batches();

    if (g_failures == 0) {
        std::printf("all passed\n");
    }
    return g_failures == 0 ? 0 : 1;
}
