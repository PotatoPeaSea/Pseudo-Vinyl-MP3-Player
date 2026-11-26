#pragma once
/**
 * Pseudo Vinyl MP3 Player — Hardware Configuration
 * Board: AI-Thinker ESP32-CAM (classic ESP32-D0WD, 4MB flash, 4MB PSRAM)
 *        camera REMOVED — it isn't used and its pins aren't broken out.
 *
 * The ESP32-CAM only breaks out ten GPIOs: 0, 1, 2, 3, 4, 12, 13, 14, 15, 16.
 * This pin map is the one from MP3PlayerPCB_v2 (the ESP32-CAM main board),
 * with the PCF8574 + buttons/encoder replaced by the display's CST816S
 * capacitive touch controller on the same I2C pins:
 *
 *   GPIO 2/14/15  onboard microSD (SDMMC 1-bit: D0/CLK/CMD) — fixed IOMUX
 *   GPIO 12       TFT MOSI   (strapping: must be LOW at reset — see below)
 *   GPIO 13       TFT SCLK
 *   GPIO 0        TFT DC     (strapping: needs a 10k pull-up / BOOT button)
 *   GPIO 3 (U0RXD) touch I2C SDA
 *   GPIO 1 (U0TXD) touch I2C SCL
 *   GPIO 4        unused — drives the module's white flash LED; held LOW
 *   GPIO 16       unused — PSRAM chip select on this module, never touch
 *
 * Pin rules for this module:
 *  - GPIO 6-11 are flash, GPIO 16/17 are PSRAM — never use.
 *  - GPIO 12 (MTDI) strapping: HIGH at reset selects 1.8V flash and the
 *    module won't boot. The display's SDA input is high-impedance, so it's
 *    safe as long as nothing on the display side pulls it up.
 *  - GPIO 0 strapping: LOW at reset = download mode. The display's DC input
 *    is high-impedance; keep a pull-up on it (the v2 board has 10k + BOOT).
 *  - GPIO 1/3 are UART0. The touch I2C bus takes them over, so the serial
 *    console is only available in the esp32cam-debug build (touch off), and
 *    in the normal build only until Input::init() hands the pins to I2C
 *    (boot logs still print — see main.cpp).
 *  - No ADC1 pin is broken out, and ADC2 can't be read with the radio on,
 *    so there is no battery-voltage measurement on this board.
 */

// ── Feature Flags ───────────────────────────────────────────
#ifndef BT_ENABLED
#define BT_ENABLED          1
#endif

// Debug run mode: serial console simulates the touch gestures. On the
// ESP32-CAM the touch controller and the serial port share GPIO 1/3, so
// DEBUG_MODE turns touch OFF (see TOUCH_ENABLED). Build esp32cam-debug.
#ifndef DEBUG_MODE
#define DEBUG_MODE          0
#endif

// Touch controller on/off. Defaults to the opposite of DEBUG_MODE because
// both need GPIO 1/3.
#ifndef TOUCH_ENABLED
#define TOUCH_ENABLED       (!DEBUG_MODE)
#endif

// ── Display: GC9A01 (240×240 round IPS), 4-wire SPI ─────────
// NOTE: pins are duplicated in platformio.ini TFT_eSPI build flags —
// keep both in sync!
//
// The panel MUST be wired in SPI mode. 8-bit parallel (8080) needs 8 data
// lines + WR + DC + CS (11+ GPIOs); the ESP32-CAM only has 5 left after
// the SD card, so parallel is not an option on this module.
//
// Routed through the GPIO matrix (12/13 are HSPI's MISO/MOSI IOMUX pins,
// but swapped relative to what we need), so 40MHz is the ceiling — drop
// SPI_FREQUENCY to 27MHz in platformio.ini if the panel shows garbage.
#define DISPLAY_WIDTH       240
#define DISPLAY_HEIGHT      240
#define PIN_TFT_MOSI        12      // SDA / DIN
#define PIN_TFT_SCLK        13      // SCL / CLK
#define PIN_TFT_DC          0       // DC / RS
#define PIN_TFT_CS          -1      // tie CS to GND (no pin to spare)
#define PIN_TFT_RST         -1      // tie RST to 3V3 (or 10k/1uF RC);
                                    // TFT_eSPI sends a software reset
// TFT_MISO is set to 19 in platformio.ini. The display has no MISO; 19 is
// a camera-connector-only pin on the ESP32-CAM, so making it an input is
// harmless. Don't use -1 (see the WROVER-era note in docs/MEMORY.md).
// Backlight: tie BL/LED to 3V3 — no pin for brightness control.

// ── Touch: CST816S capacitive controller (I2C) ──────────────
// Shares GPIO 1/3 with UART0 (see pin rules above). The CST816S is at a
// fixed address. INT and RST are NOT wired to the ESP32: no pin left for
// them (GPIO 4 would light the flash LED whenever the line idles high).
//   - TP_RST: tie to 3V3 (or the same RC reset as the display).
//   - TP_INT: leave unconnected — the firmware polls.
// The bus needs pull-ups: 4.7k from SDA and SCL to 3V3 if the display
// module doesn't already have them (the v2 PCB has them).
#define PIN_TOUCH_SDA       3
#define PIN_TOUCH_SCL       1
#define TOUCH_I2C_ADDR      0x15
#define TOUCH_I2C_HZ        400000  // CST816S max; drop to 100k on long wires
// Orientation fix-ups if taps land in the wrong place (applied in order:
// swap, then invert). Most GC9A01+CST816S modules need none at rotation 0.
#define TOUCH_SWAP_XY       0
#define TOUCH_INVERT_X      0
#define TOUCH_INVERT_Y      0

// Gesture tuning (pixels / ms) — see input_manager.cpp
#define TOUCH_AXIS_LOCK_PX  18      // movement before a touch picks an axis
#define TOUCH_SWIPE_PX      50      // min horizontal travel for a swipe
#define TOUCH_VOL_STEP_PX   14      // vertical drag per volume step
#define TOUCH_LONG_MS       650     // hold time for a long press
#define TOUCH_TOP_ZONE_PX   60      // taps above this y hit the top bar

// ── SD Card (onboard slot, SDMMC peripheral, 1-bit mode) ────
// On classic ESP32 the SDMMC pins are fixed in the IOMUX and NOT
// GPIO-matrix routable; these are also exactly how the ESP32-CAM's onboard
// microSD slot is wired. 1-bit mode leaves D1/D2/D3 (GPIO 4/12/13) free,
// which is what makes room for the display on 12/13.
#define PIN_SD_CLK          14
#define PIN_SD_CMD          15
#define PIN_SD_D0           2

// ── Onboard LEDs ────────────────────────────────────────────
#define PIN_FLASH_LED       4       // white flash LED via transistor; HIGH = on
                                    // (blindingly) — driven LOW at boot

// ── Audio: Bluetooth A2DP only ──────────────────────────────
// No wired I2S output — no pins for it on this module anyway.

// ── Bluetooth ───────────────────────────────────────────────
#define BT_DEVICE_NAME      "Pseudo Vinyl"
// ~58ms of 44.1k stereo PCM. 8KB (46ms) stuttered on hardware; 16KB starved
// the Bluedroid media path (+ resident decoder) and killed the stream
// entirely. 10KB is the compromise — underrun telemetry in the data
// callback measures whether it is enough. Allocated once at boot.
#define BT_RINGBUF_BYTES    (10 * 1024)
// Cap on the discovery list — every entry costs a String on the heap and a
// ~700-byte LVGL button; without a cap a busy radio environment grows it
// unbounded.
#define MAX_BT_DEVICES      8

// ── Audio Defaults ──────────────────────────────────────────
#define DEFAULT_VOLUME      12      // 0-21
#define MAX_VOLUME          21

// ── Library limit ───────────────────────────────────────────
// Hard cap on songs loaded into RAM. Each LVGL list button is ~700 bytes
// (only while the song-list screen is shown); one shared SongInfo vector
// holds the library for the whole app.
#define MAX_SONGS           15

// Playlists = top-level SD folders, plus a synthesized "All Songs" (root)
// entry. Cheap in RAM (two Strings per entry, no song data), capped mainly
// so the Playlists screen's LVGL button list stays bounded like Song List
// and Bluetooth already are.
#define MAX_PLAYLISTS       8

// ── Album Art ───────────────────────────────────────────────
// 240×240 RGB565 (112.5KB) — the display's native resolution. The ESP32-CAM
// has 4MB PSRAM, and allocations >4KB land there automatically (see
// docs/MEMORY.md "Board change: WROOM-32 → WROVER N4R8" — same mechanism).
#define ART_MAX_SIDE        240
#define ART_MAX_BYTES       (ART_MAX_SIDE * ART_MAX_SIDE * 2)

// ── UI Constants ────────────────────────────────────────────
#define VINYL_SPIN_SPEED_DEG 1       // Degrees per frame — was 2 (120°/s);
                                      // halved because the bigger per-frame
                                      // jump looked jittery even at a
                                      // confirmed 60Hz redraw (LV_DISP_DEF_REFR_PERIOD)
#define UI_REFRESH_MS        16      // ~60fps LVGL tick
#define INPUT_POLL_MS        10      // Touch poll interval (100Hz)
