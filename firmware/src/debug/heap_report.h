#pragma once

/**
 * One-line heap report: internal SRAM (what Bluedroid / the A2DP handshake
 * use) and PSRAM (where LVGL and the song library live) side by side.
 *
 *   [Heap] <tag>: int free=… largest=… | psram free=… largest=… | lv_fallback=N
 *
 * "int largest" is the number that matters for A2DP: the handshake needs a
 * ~50KB contiguous internal block. ESP.getFreeHeap()/getMaxAllocHeap() report
 * internal RAM only, so the older log lines show the same "int" figures.
 */
namespace HeapReport {
    void print(const char *tag);
}
