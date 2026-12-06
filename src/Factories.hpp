#pragma once

#include <dwrite_3.h>
#include <wincodec.h>

// Process-wide, so fonts and images don't depend on the renderer, which a device reset replaces.
IDWriteFactory5* dwrite_factory();
IWICImagingFactory* wic_factory();
