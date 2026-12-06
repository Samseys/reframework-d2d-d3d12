#pragma once

#include <dwrite_3.h>

// Process-wide, so fonts don't depend on the renderer, which a device reset replaces.
IDWriteFactory5* dwrite_factory();
