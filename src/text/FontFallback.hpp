#pragma once

#include <dwrite_3.h>

// DirectWrite's system fallback, then any installed font with the character: Wine's names fonts Proton doesn't ship.
IDWriteFontFallback* font_fallback();
