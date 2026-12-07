#pragma once

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "draw/D2DImage.hpp"
#include "text/D2DFont.hpp"

class DrawList {
public:
    enum class CommandType { TEXT, FILL_RECT, OUTLINE_RECT, ROUNDED_RECT, FILL_ROUNDED_RECT, QUAD, FILL_QUAD, LINE, IMAGE, FILL_CIRCLE, CIRCLE, PIE, OUTLINE_PIE, RING, OUTLINE_RING };

    struct Command {
        CommandType type;
        union {
            struct {
                float x{};
                float y{};
                unsigned int color{};
            } text;
            struct {
                float x{};
                float y{};
                float w{};
                float h{};
                unsigned int color{};
            } fill_rect;
            struct {
                float x{};
                float y{};
                float w{};
                float h{};
                float thickness{};
                unsigned int color{};
            } outline_rect;
            struct {
                float x{};
                float y{};
                float w{};
                float h{};
                float rX{};
                float rY{};
                float thickness{};
                unsigned int color{};
            } rounded_rect;
            struct {
                float x{};
                float y{};
                float w{};
                float h{};
                float rX{};
                float rY{};
                unsigned int color{};
            } fill_rounded_rect;
            struct {
                float x1{};
                float y1{};
                float x2{};
                float y2{};
                float x3{};
                float y3{};
                float x4{};
                float y4{};
                float thickness{};
                unsigned int color{};
            } quad;
            struct {
                float x1{};
                float y1{};
                float x2{};
                float y2{};
                float x3{};
                float y3{};
                float x4{};
                float y4{};
                unsigned int color{};
            } fill_quad;
            struct {
                float x1{};
                float y1{};
                float x2{};
                float y2{};
                float thickness{};
                unsigned int color{};
            } line;
            struct {
                float x{};
                float y{};
                float w{};
                float h{};
				float alpha{1.0f};
            } image;
            struct {
                float x{};
                float y{};
                float radiusX{};
                float radiusY{};
                unsigned int color{};
            } fill_circle;
            struct {
                float x{};
                float y{};
                float radiusX{};
                float radiusY{};
                float thickness{};
                unsigned int color{};
            } circle;
            struct {
                float x{};
                float y{};
                float r{};
                float startAngle{};
                float sweepAngle{};
                unsigned int color{};
                bool clockwise{};
            } pie;
            struct {
                float x{};
                float y{};
                float r{};
                float startAngle{};
                float sweepAngle{};
                float thickness{};
                unsigned int color{};
                bool clockwise{};
            } outline_pie;
            struct {
                float x{};
                float y{};
                float outerRadius{};
                float innerRadius{};
                float startAngle{};
                float sweepAngle{};
                unsigned int color{};
                bool clockwise{};
            } ring;
            struct {
                float x{};
                float y{};
                float outerRadius{};
                float innerRadius{};
                float startAngle{};
                float sweepAngle{};
                float thickness{};
                unsigned int color{};
                bool clockwise{};
            } outline_ring;
        };
        std::string str{};
        std::shared_ptr<D2DFont> font_resource{};
        std::shared_ptr<D2DImage> image_resource{};

        // Zeroes the parameters, padding included, so equal commands have equal bytes.
        Command();

        bool operator==(const Command& other) const;
    };

    struct Recorder {
        std::vector<Command> commands;

        void text(std::shared_ptr<D2DFont>& font, std::string text, float x, float y, unsigned int color);
        void fill_rect(float x, float y, float w, float h, unsigned int color);
        void outline_rect(float x, float y, float w, float h, float thickness, unsigned int color);
        void rounded_rect(float x, float y, float w, float h, float rX, float rY, float thickness, unsigned int color);
        void fill_rounded_rect(float x, float y, float w, float h, float rX, float rY, unsigned int color);
        void quad(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4, float thickness, unsigned int color);
        void fill_quad(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4, unsigned int color);
        void line(float x1, float y1, float x2, float y2, float thickness, unsigned int color);
        void image(std::shared_ptr<D2DImage>& image, float x, float y, float w, float h, float alpha = 1.0f);
        void fill_circle(float x, float y, float radiusX, float radiusY, unsigned int color);
        void circle(float x, float y, float radiusX, float radiusY, float thickness, unsigned int color);
        void pie(float x, float y, float r, float startAngle, float sweepAngle, unsigned int color, bool clockwise);
        void outline_pie(float x, float y, float r, float startAngle, float sweepAngle, float thickness, unsigned int color, bool clockwise);
        void ring(float x, float y, float outerRadius, float innerRadius, float startAngle, float sweepAngle, unsigned int color, bool clockwise);
        void outline_ring(float x, float y, float outerRadius, float innerRadius, float startAngle, float sweepAngle, float thickness,
            unsigned int color, bool clockwise);
    };

    // Each thread swaps its own list with the ready slot, so the lock is only held for a swap.

    // Game thread. Replaces a frame that wasn't taken yet.
    void publish(Recorder& recorder) {
        std::scoped_lock _{m_ready_mux};
        std::swap(m_ready, recorder.commands);
        m_has_ready = true;
    }

    // Render thread. False when nothing new was published.
    bool take(std::vector<Command>& commands) {
        std::scoped_lock _{m_ready_mux};
        if (!m_has_ready) {
            return false;
        }
        std::swap(m_ready, commands);
        m_has_ready = false;
        return true;
    }

    void clear() {
        std::scoped_lock _{m_ready_mux};
        m_ready.clear();
        m_has_ready = false;
    }

private:
    std::vector<Command> m_ready{};
    bool m_has_ready{};
    std::mutex m_ready_mux{};
};
