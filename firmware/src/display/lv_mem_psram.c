#include "lv_mem_psram.h"
#include <esp_heap_caps.h>

// See lv_mem_psram.h. All LVGL calls run on the UI task, but the counter is
// read from the console (input task), hence volatile.

#define CAPS_PSRAM    (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define CAPS_INTERNAL (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

static volatile uint32_t fallbacks = 0;

void *lv_psram_malloc(size_t size) {
    void *p = heap_caps_malloc(size, CAPS_PSRAM);
    if (!p) {
        p = heap_caps_malloc(size, CAPS_INTERNAL);
        if (p) fallbacks++;
    }
    return p;
}

void *lv_psram_realloc(void *ptr, size_t size) {
    // heap_caps_realloc(NULL, n) allocates; (p, 0) frees and returns NULL.
    // A failed realloc leaves ptr untouched, so the internal retry is safe.
    void *p = heap_caps_realloc(ptr, size, CAPS_PSRAM);
    if (!p && size) {
        p = heap_caps_realloc(ptr, size, CAPS_INTERNAL);
        if (p) fallbacks++;
    }
    return p;
}

void lv_psram_free(void *ptr) {
    heap_caps_free(ptr);
}

uint32_t lv_psram_fallback_count(void) {
    return fallbacks;
}
