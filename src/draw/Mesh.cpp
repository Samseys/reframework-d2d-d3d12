#include "draw/Mesh.hpp"

void Mesh::clear() {
    m_vertices.clear();
    m_indices.clear();
    m_batches.clear();
}

void Mesh::set_texture(uint64_t texture) {
    if (!m_batches.empty()) {
        auto& last = m_batches.back();
        if (last.texture == texture) {
            return;
        }
        if (last.index_count == 0) {
            last.texture = texture;
            return;
        }
    }
    m_batches.push_back({texture, (uint32_t)m_indices.size(), 0});
}

uint32_t Mesh::add_vertex(Point position, Point uv, uint32_t color) {
    m_vertices.push_back({position.x, position.y, uv.x, uv.y, color});
    return (uint32_t)m_vertices.size() - 1;
}

void Mesh::add_quad(const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& d) {
    if (m_batches.empty()) {
        set_texture(0);
    }
    const auto first = (uint32_t)m_vertices.size();
    m_vertices.insert(m_vertices.end(), {a, b, c, d});
    m_indices.insert(m_indices.end(), {first, first + 1, first + 2, first + 2, first + 3, first});
    m_batches.back().index_count += 6;
}

void Mesh::add_triangle(uint32_t a, uint32_t b, uint32_t c) {
    if (m_batches.empty()) {
        set_texture(0);
    }
    m_indices.insert(m_indices.end(), {a, b, c});
    m_batches.back().index_count += 3;
}
