// Touch smoke test — standalone firmware, built only by [env:touchtest].
// Display (TFT_eSPI) + CST816S only: no LVGL, SD, BT or audio.
//
//   pio run -e touchtest -t upload
//
// Everything is shown ON THE SCREEN, because on the ESP32-CAM the touch
// I2C bus and the serial port share GPIO 1/3. Unplug the USB-UART adapter's
// TX wire (it drives GPIO 3 = SDA) after flashing, then reset.
//
//   - Top line: "CST816S id 0xB4" (or 0xB5/0xB6 for the T/D variants), or
//     "touch: NO ACK" in red if nothing answers at 0x15 — check SDA/SCL,
//     the pull-ups, and that TP_RST is tied high.
//   - Touch the screen: a dot follows your finger, and the raw x,y prints
//     in the middle. Touch near "TOP" — y should be small. If the dot is
//     mirrored or rotated, set TOUCH_SWAP_XY / TOUCH_INVERT_* in config.h.
//   - Lift: the dots are cleared on the next touch.
#ifdef TOUCH_TEST
#include <Arduino.h>
#include <TFT_eSPI.h>
#include "config.h"
#include "input/touch_cst816s.h"

static TFT_eSPI tft;
static bool wasPressed = false;
static uint32_t lastProbe = 0;

static void header() {
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("TOP", 120, 22, 2);
    tft.drawCircle(120, 120, 119, TFT_DARKGREY);

    char buf[32];
    if (Touch::chipId()) {
        snprintf(buf, sizeof(buf), "CST816 id 0x%02X", Touch::chipId());
        tft.setTextColor(TFT_GREEN, TFT_BLACK);
    } else {
        snprintf(buf, sizeof(buf), "touch: NO ACK @0x%02X", TOUCH_I2C_ADDR);
        tft.setTextColor(TFT_RED, TFT_BLACK);
    }
    tft.drawString(buf, 120, 44, 2);
    tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
    tft.drawString("touch test", 120, 210, 2);
}

void setup() {
    pinMode(PIN_FLASH_LED, OUTPUT);
    digitalWrite(PIN_FLASH_LED, LOW);

    tft.init();
    tft.setRotation(0);
    Touch::begin(PIN_TOUCH_SDA, PIN_TOUCH_SCL, TOUCH_I2C_HZ);
    header();
}

void loop() {
    Touch::Point p;
    bool ok = Touch::read(p);

    // The chip ID is filled in lazily if the chip was asleep at begin() —
    // redraw the header once it shows up
    static uint8_t shownId = Touch::chipId();
    if (Touch::chipId() != shownId && millis() - lastProbe > 200) {
        lastProbe = millis();
        shownId = Touch::chipId();
        header();
    }

    if (ok && p.pressed) {
        if (!wasPressed) header();   // fresh touch: clear old dots
        wasPressed = true;
        tft.fillCircle(p.x, p.y, 4, TFT_YELLOW);

        char buf[24];
        snprintf(buf, sizeof(buf), "  x=%3u y=%3u  ", p.x, p.y);
        tft.setTextDatum(MC_DATUM);
        tft.setTextColor(TFT_CYAN, TFT_BLACK);
        tft.drawString(buf, 120, 120, 4);
    } else if (ok) {
        wasPressed = false;
    }
    delay(10);
}
#endif
