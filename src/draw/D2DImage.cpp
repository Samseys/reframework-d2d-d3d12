#include <stdexcept>

#include "Factories.hpp"

#include "draw/D2DImage.hpp"

namespace {
std::vector<uint8_t> decode(IWICImagingFactory* wic, const std::filesystem::path& filepath, UINT& width, UINT& height) {
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder{};

    if (FAILED(wic->CreateDecoderFromFilename(filepath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder))) {
        throw std::runtime_error{"Failed to create WIC decoder"};
    }

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame{};

    if (FAILED(decoder->GetFrame(0, &frame))) {
        throw std::runtime_error{"Failed to get frame from WIC decoder"};
    }

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter{};

    if (FAILED(wic->CreateFormatConverter(&converter))) {
        throw std::runtime_error{"Failed to create WIC format converter"};
    }

    if (FAILED(converter->Initialize(
            frame.Get(), GUID_WICPixelFormat32bppPRGBA, WICBitmapDitherTypeNone, nullptr, 0.0f, WICBitmapPaletteTypeMedianCut))) {
        throw std::runtime_error{"Failed to initialize WIC format converter"};
    }

    if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0) {
        throw std::runtime_error{"Failed to get image size"};
    }

    std::vector<uint8_t> pixels((size_t)width * height * 4);

    if (FAILED(converter->CopyPixels(nullptr, width * 4, (UINT)pixels.size(), pixels.data()))) {
        throw std::runtime_error{"Failed to copy pixels from WIC"};
    }
    return pixels;
}
} // namespace

D2DImage::D2DImage(ComPtr<IWICImagingFactory> wic, std::filesystem::path filepath) {
    UINT width{}, height{};
    auto pixels = decode(wic.Get(), filepath, width, height);

    m_width = width;
    m_height = height;

    // A file that changed size since can't fill the texture.
    auto reload = [filepath, width, height]() -> std::vector<uint8_t> {
        try {
            UINT w{}, h{};
            auto pixels = decode(wic_factory(), filepath, w, h);
            if (w == width && h == height) {
                return pixels;
            }
        } catch (const std::exception&) {
        }
        return {};
    };
    m_texture = std::make_shared<CpuTexture>(CpuTexture::Format::RGBA8, (int)width, (int)height, std::move(pixels), reload);

    s_live_bytes += bytes();
    ++s_live_count;
}

D2DImage::~D2DImage() {
    s_live_bytes -= bytes();
    --s_live_count;
}
