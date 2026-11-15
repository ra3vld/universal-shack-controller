// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdlib>
#include <cstdint>
#include <vector>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
namespace usc {
// PPA/DMA destinations start on a cache line. / Буферы PPA/DMA выровнены по кэшу.
template<class T> struct PixelAllocator {
    using value_type = T;
    PixelAllocator() = default;
    template<class U> PixelAllocator(const PixelAllocator<U> &) {}
    T *allocate(size_t count) {
        size_t bytes = (count * sizeof(T) + 63) & ~size_t(63);
#ifdef ESP_PLATFORM
        void *p = heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
        void *p = std::aligned_alloc(64, bytes);
#endif
        if (!p) std::abort();
        return static_cast<T *>(p);
    }
    void deallocate(T *p, size_t) { std::free(p); }
    template<class U> bool operator==(const PixelAllocator<U> &) const { return true; }
};
using PixelBuffer = std::vector<uint16_t, PixelAllocator<uint16_t>>;
} // namespace usc
