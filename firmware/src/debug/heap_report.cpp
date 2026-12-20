#include "heap_report.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include "../display/lv_mem_psram.h"

void HeapReport::print(const char *tag) {
    Serial.printf("[Heap] %s: int free=%u largest=%u | psram free=%u largest=%u | lv_fallback=%u\n",
                  tag,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
                  (unsigned)lv_psram_fallback_count());
}
