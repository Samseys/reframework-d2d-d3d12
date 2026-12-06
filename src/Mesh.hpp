#pragma once

#include <cstdint>
#include <vector>

// Plain C++, no D3D: the tessellator and its tests build on any platform.

struct Point {
    float x{};
    float y{};
};

struct Vertex {
    float x{};
    float y{};
    float u{};
    float v{};
    uint32_t color{}; // RGBA8 with R in the low byte, straight alpha
};

class Mesh {
public:
    struct Batch {
        uint64_t texture{}; // opaque here: the renderer's GPU descriptor handle
        uint32_t first_index{};
        uint32_t index_count{};
    };

    void clear();

    void set_texture(uint64_t texture);

    uint32_t add_vertex(Point position, Point uv, uint32_t color);
    void add_triangle(uint32_t a, uint32_t b, uint32_t c);

    void add_quad(const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& d);

    const std::vector<Vertex>& vertices() const { return m_vertices; }
    const std::vector<uint32_t>& indices() const { return m_indices; }
    const std::vector<Batch>& batches() const { return m_batches; }

private:
    std::vector<Vertex> m_vertices{};
    std::vector<uint32_t> m_indices{};
    std::vector<Batch> m_batches{};
};
