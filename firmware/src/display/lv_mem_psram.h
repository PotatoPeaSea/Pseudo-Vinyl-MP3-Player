#pragma once
/**
 * LVGL heap -> PSRAM.
 *
 * lv_conf.h points LV_MEM_CUSTOM_ALLOC/REALLOC/FREE here. Every LVGL object,
 * style, label text and internal draw scratch buffer is then allocated from
 * PSRAM instead of internal SRAM. Without this, LVGL's small allocations
 * (a list button is ~700 bytes) stay internal because of the framework's
 * CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096 rule, and every song-list button
 * eats into the internal block the A2DP handshake needs.
 *
 * If PSRAM is full (or absent) the allocation falls back to internal RAM, so
 * LVGL never sees a NULL it would not have seen before.
 *
 * NOT for the display draw buffer: SPI DMA cannot read PSRAM. That buffer is
 * allocated by display_manager.cpp with MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL
 * and does not go through these functions.
 *
 * Plain C: LVGL's own sources include this through lv_conf.h.
 */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void *lv_psram_malloc(size_t size);
void *lv_psram_realloc(void *ptr, size_t size);
void  lv_psram_free(void *ptr);

/// Number of LVGL allocations that could not get PSRAM and landed in
/// internal RAM instead. Should stay 0; anything else means PSRAM ran out.
uint32_t lv_psram_fallback_count(void);

#ifdef __cplusplus
}
#endif
