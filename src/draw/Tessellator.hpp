#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "draw/Mesh.hpp"

// Every edge gets a 1 px anti-aliasing fringe, centered on it.
class Tessellator {
public:
    enum class Triangulation {
        Fan,   // from the first point: convex polygons, and pies, whose first point is the center
        Strip, // the second half of the points runs back along the first: ring segments
        Ears,  // any simple polygon; slower, for small ones
    };

    // Even, between 4 and 512, with the curve within MAX_ERROR of the polygon.
    static int circle_segments(float radius);

    // Radians, y down, both ends included. segments 0: from the radius.
    static void add_arc(std::vector<Point>& points, Point center, Point radius, float start, float end, int segments = 0);

    static int arc_segments(float radius, float sweep);

    // Either winding; consecutive duplicates are fine.
    void fill(Mesh& mesh, std::span<const Point> points, uint32_t color, Triangulation triangulation);
    void stroke(Mesh& mesh, std::span<const Point> points, uint32_t color, float thickness, bool closed);

    // No fringe, so edges on pixel boundaries stay crisp, as with Direct2D.
    static void rect(Mesh& mesh, Point p0, Point p1, uint32_t color, Point uv0 = {0.0f, 0.0f}, Point uv1 = {1.0f, 1.0f});

    static constexpr float MAX_ERROR = 0.3f;

private:
    // m_normals[i]: the direction point i moves for a 1 px outward offset; longer at corners so both edges move 1 px.
    void compute_normals(std::span<const Point> points, bool closed, float orientation);
    void triangulate_ears(Mesh& mesh, std::span<const Point> points, uint32_t first_vertex, float orientation);

    std::vector<Point> m_normals{};
    std::vector<uint32_t> m_remaining{};
};
