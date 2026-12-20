#pragma once
#include <cstddef>
#include <cstdlib>
#include <new>
#include <esp_heap_caps.h>

/**
 * std::allocator that puts the container's storage in PSRAM, falling back to
 * internal RAM if PSRAM is full or absent. Used for the song library so it
 * stays out of internal SRAM however small it is (plain malloc keeps anything
 * under 4KB internal on this framework).
 */
template <typename T>
struct PsramAllocator {
    using value_type = T;

    PsramAllocator() noexcept = default;
    template <typename U>
    PsramAllocator(const PsramAllocator<U> &) noexcept {}

    T *allocate(std::size_t n) {
        std::size_t bytes = n * sizeof(T);
        void *p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!p) p = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!p) std::abort();   // same outcome as std::allocator with -fno-exceptions
        return static_cast<T *>(p);
    }
    void deallocate(T *p, std::size_t) noexcept { heap_caps_free(p); }

    template <typename U>
    bool operator==(const PsramAllocator<U> &) const noexcept { return true; }
    template <typename U>
    bool operator!=(const PsramAllocator<U> &) const noexcept { return false; }
};
