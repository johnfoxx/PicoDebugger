#pragma once
#include <cstdint>

namespace picodbg {
inline uint32_t atomic(uint32_t old, uint32_t value, uint32_t offset) {
    switch (offset >> 12) {
    case 0: return value;
    case 1: return old ^ value;
    case 2: return old | value;
    default: return old & ~value;
    }
}
}
