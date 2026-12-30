#pragma once
/**
 * Pseudo Vinyl MP3 Player — Hardware Configuration
 *
 * Pins and per-board features live in one header per board; the PlatformIO
 * environment picks it with -DBOARD_PCB_V3 or -DBOARD_ESP32CAM. Everything
 * below the includes is shared by both.
 */

// ── Feature Flags ───────────────────────────────────────────
#ifndef BT_ENABLED
#define BT_ENABLED          1
#endif

// Debug run mode, ESP32-CAM only: its touch controller and serial port share
// GPIO 1/3, so DEBUG_MODE turns touch OFF and the serial console on. Build
// esp32cam-debug. PCB v3 has a free UART and always runs the console.
#ifndef DEBUG_MODE
#define DEBUG_MODE          0
#endif

// ── Board ───────────────────────────────────────────────────
#if defined(BOARD_PCB_V3)
#include "board/board_pcb_v3.h"
#elif defined(BOARD_ESP32CAM)
#include "board/board_esp32cam.h"
#else
#error "No board selected: build with pio run -e pcbv3 (or esp32cam)"
#endif

// ── Display: GC9A01 (240×240 round IPS) ─────────────────────
#define DISPLAY_WIDTH       240
#define DISPLAY_HEIGHT      240

// TFT_eSPI takes its pins from build flags, so each board's TFT pins exist
// twice: in its board header and in platformio.ini. Fail the build if they
// ever disagree.
#if TFT_MOSI != PIN_TFT_MOSI || TFT_SCLK != PIN_TFT_SCLK || \
    TFT_CS != PIN_TFT_CS || TFT_DC != PIN_TFT_DC || TFT_RST != PIN_TFT_RST
#error "TFT pins in platformio.ini do not match the board header"
#endif
#if TFT_MISO < 0
#error "TFT_MISO must be a real unused pin, not -1 (docs/HANDOFF.md section 7)"
#endif

// ── Bluetooth ───────────────────────────────────────────────
#define BT_DEVICE_NAME      "Pseudo Vinyl"
// ~58ms of 44.1k stereo PCM. 8KB (46ms) stuttered on hardware; 16KB starved
// the Bluedroid media path (+ resident decoder) and killed the stream
// entirely. 10KB is the compromise — underrun telemetry in the data
// callback measures whether it is enough. Allocated once at boot.
#define BT_RINGBUF_BYTES    (10 * 1024)
// Connected but no media stream for this long while a song is waiting: drop
// and rebuild the link. The library's own media start takes 10-20s.
#define STREAM_HOLD_MAX_MS  30000
// Cap on the discovery list — every entry costs a String on the heap; without
// a cap a busy radio environment grows it unbounded.
#define MAX_BT_DEVICES      8

// ── Audio Defaults ──────────────────────────────────────────
#define DEFAULT_VOLUME      12      // 0-21
#define MAX_VOLUME          21

// ── Library limit ───────────────────────────────────────────
// Hard cap on songs on the whole card: it is scanned once and every playlist
// is a selection from that scan (storage/library.h). A song costs ~100 bytes
// of PSRAM, plus the same again for its .art path; lists on screen cost
// nothing per song. Songs past the cap are not listed anywhere.
#ifndef MAX_SONGS
#define MAX_SONGS           1000
#endif

// Playlists = top-level SD folders, plus a synthesized "All Songs" (root)
// entry. Cheap in RAM (two Strings per entry, no song data).
#define MAX_PLAYLISTS       32

// ── Album Art ───────────────────────────────────────────────
// 240×240 RGB565 (112.5KB) — the display's native resolution. Both
// boards map 4MB of PSRAM, and allocations >4KB land there automatically (see
// docs/MEMORY.md "Board change: WROOM-32 → WROVER N4R8" — same mechanism).
#define ART_MAX_SIDE        240
#define ART_MAX_BYTES       (ART_MAX_SIDE * ART_MAX_SIDE * 2)

// ── Power saving (power/power_manager.h) ────────────────────
// Counted while no sound goes out, no timer runs and no control is used.
// Deep sleep also needs PIN_WAKE from the board header.
#define BLANK_AFTER_MS      (30 * 1000UL)
#define DEEP_SLEEP_AFTER_MS (5 * 60 * 1000UL)
#define BLANK_POLL_MS       50      // UI task loop while the screen is off
#define BLANK_AUDIO_MS      20      // audio task loop, same

// ── UI Constants ────────────────────────────────────────────
#define VINYL_SPIN_SPEED_DEG 1       // Degrees per frame — was 2 (120°/s);
                                      // halved because the bigger per-frame
                                      // jump looked jittery even at a
                                      // confirmed 60Hz redraw (LV_DISP_DEF_REFR_PERIOD)
#define UI_REFRESH_MS        16      // ~60fps LVGL tick
