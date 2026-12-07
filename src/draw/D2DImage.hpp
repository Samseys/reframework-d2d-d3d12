#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <tuple>

#include <wincodec.h>
#include <wrl.h>

#include "draw/CpuTexture.hpp"

class D2DImage {
public:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    D2DImage(ComPtr<IWICImagingFactory> wic, std::filesystem::path filepath);
    ~D2DImage();

    const std::shared_ptr<CpuTexture>& texture() const { return m_texture; }

    auto size() const { return std::make_tuple(m_width, m_height); }

    // GPU memory: the RAM copy is freed after the upload.
    int64_t bytes() const { return (int64_t)m_width * m_height * 4; }

    // Lua's collector can't see these. Atomic: images can die on the render thread.
    static inline std::atomic<int64_t> s_live_bytes{};
    static inline std::atomic<int> s_live_count{};

private:
    uint32_t m_width{};
    uint32_t m_height{};
    std::shared_ptr<CpuTexture> m_texture{};
};
