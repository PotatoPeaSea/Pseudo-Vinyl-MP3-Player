#pragma once
/**
 * Board: MP3PlayerPCB_v3 — bare ESP32-WROVER-E-N4R8 (classic ESP32, 4MB
 *        flash, 8MB PSRAM of which ~4MB is mappable).
 *
 * Every pin below was checked against the netlist in
 * MP3PlayerPCB_v3/MP3PlayerPCB_v3.kicad_pcb (2026-12-15).
 *
 *   GPIO 23/21/19        TFT MOSI/SCLK/DC (J3, REVERSED display, see below)
 *   GPIO 22/27           J3 pads 6/7, wired to GND/3V3 — NEVER DRIVE THESE
 *   GPIO 18/4/25/5       microSD SCK/MOSI/MISO/CS (J4), SPI
 *   GPIO 32/33/26        encoder A/B/push switch (SW2)
 *   GPIO 35/34           Next (SW4) / Prev (SW3), swapped from the schematic
 *   GPIO 36              battery divider
 *   GPIO 1/3             UART0 to the CH340C — serial is always available
 *   GPIO 12-15           JTAG on J5, 0 boot strap — leave alone
 *   GPIO 2, 39           unconnected
 *
 * Pin rules for this module:
 *  - GPIO 6-11 are flash, GPIO 16/17 are PSRAM — never use.
 *  - GPIO 34-39 are INPUT-ONLY and have no internal pull-ups.
 *  - ADC2 can't be read while Bluetooth is on, so battery sense is on ADC1.
 */

#define BOARD_NAME          "PCB v3 (ESP32-WROVER-E) + A2DP"

#define TOUCH_ENABLED       0       // plain GC9A01, no touch panel
#define BUTTONS_ENABLED     1       // encoder + Next/Prev
#define SD_USE_SPI          1       // SD library on HSPI, not SD_MMC

// ── Display: GC9A01, 4-wire SPI ─────────────────────────────
// NOTE: pins are duplicated in platformio.ini as TFT_eSPI build flags;
// config.h fails the build if the two disagree. TFT_eSPI uses the VSPI
// host, GPIO-matrix routed. The backlight is hard-wired on (no GPIO).
// TFT_MISO is 2 in platformio.ini: the display has no MISO, but -1 makes
// the Arduino core turn GPIO 19 (our DC) into an input and the panel
// stays blank (docs/HANDOFF.md section 7). GPIO 2 is unconnected here.
//
// REVERSED DISPLAY (2026-12-15): the display's pin order is the reverse of
// J3, so J3 pads 1-7 meet display pins RST CS DC SDA SCL GND VCC. Pad 1 (3V3)
// holds RST high and pad 2 (GND) holds CS low; pads 3 and 5 swap DC and SCLK.
// The display is powered through bodge wires on the board: pad 6 (GPIO 22) to
// GND and pad 7 (GPIO 27) to 3V3. Driving either GPIO would short it to a
// rail, so both stay inputs.
// As designed (display wired name to name): SCLK 19, CS 22, DC 21, RST 27.
#define PIN_TFT_MOSI        23
#define PIN_TFT_SCLK        21
#define PIN_TFT_CS          -1      // tied to GND on J3 pad 2
#define PIN_TFT_DC          19
#define PIN_TFT_RST         -1      // tied to 3V3 on J3 pad 1; software reset only
#define PIN_J3_TIED_GND     22      // J3 pad 6, input only
#define PIN_J3_TIED_3V3     27      // J3 pad 7, input only

// ── microSD over SPI ────────────────────────────────────────
// On its own HSPI host, because TFT_eSPI owns VSPI. The socket isn't on the
// SDMMC pins, so SD_MMC can't be used. 10k pull-ups on CS and MISO are on
// the board. No card-detect is wired.
#define PIN_SD_SCK          18
#define PIN_SD_MOSI         4
#define PIN_SD_MISO         25
#define PIN_SD_CS           5
// 20MHz worked on the hand-wired WROVER (2026-07-23), also matrix-routed on
// HSPI. The mount retries at the slow clock if the fast one fails.
#define SD_SPI_HZ           20000000
#define SD_SPI_HZ_SLOW      4000000

// ── Rotary encoder + buttons (all active low) ───────────────
// The encoder has no pull-ups on the board, so it uses the internal ones.
// Next/Prev have 10k pull-ups on the board.
#define PIN_ENC_A           32
#define PIN_ENC_B           33
#define PIN_ENC_SW          26
// Wakes the player from deep sleep. Must be an RTC GPIO.
#define PIN_WAKE            PIN_ENC_SW
// Swapped 2026-12-18: on the assembled player the button used as Next is SW4
// (GPIO 35) and Prev is SW3 (GPIO 34), the reverse of the schematic names.
#define PIN_BTN_NEXT        35
#define PIN_BTN_PREV        34

// Quadrature counts per click: 4 for a generic EC11 (and KY-040), 2 for
// half-step parts (some Alps EC11E versions). The pcbv3-pintest build
// prints the count per click; if it says 2, change this to 2.
#define ENC_COUNTS_PER_DETENT 4
#define ENC_REVERSED        1       // clockwise read as counter-clockwise on the assembled v3 (2026-12-18)

#define INPUT_POLL_MS       5
#define DEBOUNCE_MS         20
#define LONG_PRESS_MS       650     // same as the touch build's long press

// ── Battery sense ───────────────────────────────────────────
// VBAT → 220k → GPIO 36 → 100k → GND, so a 4.2V cell reads ~1.31V.
// Read by power/battery.cpp. C12 (100nF) at the pin steadies it.
#define PIN_BATT_ADC        36      // ADC1_CH0
#define BATT_DIVIDER        3.2f    // (220k + 100k) / 100k
