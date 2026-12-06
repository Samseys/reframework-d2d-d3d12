#pragma once

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>

#include <dwrite.h>
#include <dwrite_3.h>
#include <wrl.h>

#include "LruCache.hpp"
#include "ShapedText.hpp"

class D2DFont {
public:
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    D2DFont(ComPtr<IDWriteFactory5> dwrite, const std::string& family, int size, bool bold, bool italic);
    D2DFont(ComPtr<IDWriteFactory5> dwrite, std::filesystem::path filepath, const std::string& family, int size, bool bold, bool italic);

    // Game thread (measure) and render thread (draw).
    std::shared_ptr<const ShapedText> shape(const std::string& text);
    std::tuple<float, float> measure(const std::string& text);

private:
    ComPtr<IDWriteFactory5> m_dwrite{};
    ComPtr<IDWriteFontFile> m_fontFile{};
    ComPtr<IDWriteFontCollection1> m_fontCollection{};
    ComPtr<IDWriteTextFormat> m_format{};
    std::mutex m_shaped_mutex{}; // guards m_shaped only
    LruCache<std::string, std::shared_ptr<const ShapedText>> m_shaped{100};
};