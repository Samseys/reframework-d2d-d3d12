#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <tuple>

#include <wincodec.h>
#include <wrl.h>

#include "CpuTexture.hpp"

class D2DImage {
public:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    D2DImage(ComPtr<IWICImagingFactory> wic, std::filesystem::path filepath);

    const std::shared_ptr<CpuTexture>& texture() const { return m_texture; }

    auto size() const { return std::make_tuple(m_width, m_height); }

private:
    uint32_t m_width{};
    uint32_t m_height{};
    std::shared_ptr<CpuTexture> m_texture{};
};
