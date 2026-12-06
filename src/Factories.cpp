#include <stdexcept>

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
