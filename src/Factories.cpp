#include <stdexcept>

#include <objbase.h>
#include <wrl.h>

#include "Factories.hpp"

using Microsoft::WRL::ComPtr;

IDWriteFactory5* dwrite_factory() {
    static ComPtr<IDWriteFactory5> factory = [] {
        ComPtr<IDWriteFactory5> f{};
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), &f))) {
            throw std::runtime_error{"Failed to create DWrite factory"};
        }
        return f;
    }();
    return factory.Get();
}

IWICImagingFactory* wic_factory() {
    static ComPtr<IWICImagingFactory> factory = [] {
        // Keep an MTA alive instead of initializing COM on the game's threads. Threads without COM then join it, so
        // the render thread can decode images again after a device reset.
        CO_MTA_USAGE_COOKIE cookie{};
        CoIncrementMTAUsage(&cookie);

        ComPtr<IWICImagingFactory> f{};
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory1, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) {
            throw std::runtime_error{"Failed to create WIC factory"};
        }
        return f;
    }();
    return factory.Get();
}
