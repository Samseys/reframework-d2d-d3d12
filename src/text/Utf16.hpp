#pragma once

#include <cstddef>

#include <windows.h>

// The character at the start of text, and how many UTF-16 units it takes.
inline UINT32 next_character(const wchar_t* text, size_t available, UINT32& units) {
    if (IS_HIGH_SURROGATE(text[0]) && available > 1 && IS_LOW_SURROGATE(text[1])) {
        units = 2;
        return 0x10000 + ((text[0] - 0xD800) << 10) + (text[1] - 0xDC00);
    }
    units = 1;
    return text[0];
}
