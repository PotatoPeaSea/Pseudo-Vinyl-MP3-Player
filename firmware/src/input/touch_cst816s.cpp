#include "../config.h"
#ifdef TOUCH_I2C_ADDR   // only boards with a touch panel define it
#include "touch_cst816s.h"
#include <Wire.h>

// ── CST816S registers ───────────────────────────────────────
// 0x01 GestureID, 0x02 FingerNum, 0x03 XposH (low nibble), 0x04 XposL,
// 0x05 YposH (low nibble), 0x06 YposL — read as one 6-byte burst.
static const uint8_t REG_GESTURE    = 0x01;
static const uint8_t REG_CHIP_ID    = 0xA7;
static const uint8_t REG_DIS_AUTOSLEEP = 0xFE;   // non-zero = never auto-sleep

static uint8_t  s_chipId = 0;
static bool     s_noSleepSent = false;
static uint8_t  s_failStreak = 0;

static bool writeReg(uint8_t reg, uint8_t val) {
    Wire.beginTransmission(TOUCH_I2C_ADDR);
    Wire.write(reg);
    Wire.write(val);
    return Wire.endTransmission() == 0;
}

static bool readRegs(uint8_t reg, uint8_t *buf, uint8_t len) {
    Wire.beginTransmission(TOUCH_I2C_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;   // repeated start
    if (Wire.requestFrom((uint8_t)TOUCH_I2C_ADDR, len) != len) return false;
    for (uint8_t i = 0; i < len; i++) buf[i] = Wire.read();
    return true;
}

// The CST816S drops off the bus when it auto-sleeps (~2s idle on most
// firmware) and only wakes on a touch. Disabling auto-sleep keeps polling
// reliable; it's re-sent after the chip resurfaces in case a variant
// ignored it or it browned out.
static void sendNoSleep() {
    s_noSleepSent = writeReg(REG_DIS_AUTOSLEEP, 0x01);
}

// ── Public API ──────────────────────────────────────────────

bool Touch::begin(int sda, int scl, uint32_t hz) {
    Wire.begin(sda, scl, hz);
    Wire.setTimeOut(10);   // ms — a wedged bus must not stall the input task

    uint8_t id = 0;
    if (readRegs(REG_CHIP_ID, &id, 1)) {
        s_chipId = id;
        sendNoSleep();
        return true;
    }
    return false;
}

uint8_t Touch::chipId() {
    return s_chipId;
}

bool Touch::read(Point &out) {
    out.pressed = false;
    out.x = out.y = 0;

    uint8_t buf[6];
    if (!readRegs(REG_GESTURE, buf, sizeof(buf))) {
        // Asleep or not there. Forget the no-sleep write so it's re-sent
        // once the chip answers again.
        if (s_failStreak < 255) s_failStreak++;
        if (s_failStreak > 3) s_noSleepSent = false;
        return false;
    }
    s_failStreak = 0;
    if (!s_noSleepSent) {
        if (s_chipId == 0) readRegs(REG_CHIP_ID, &s_chipId, 1);
        sendNoSleep();
    }

    uint8_t fingers = buf[1] & 0x0F;
    int x = ((buf[2] & 0x0F) << 8) | buf[3];
    int y = ((buf[4] & 0x0F) << 8) | buf[5];

#if TOUCH_SWAP_XY
    int t = x; x = y; y = t;
#endif
#if TOUCH_INVERT_X
    x = (DISPLAY_WIDTH - 1) - x;
#endif
#if TOUCH_INVERT_Y
    y = (DISPLAY_HEIGHT - 1) - y;
#endif
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= DISPLAY_WIDTH)  x = DISPLAY_WIDTH - 1;
    if (y >= DISPLAY_HEIGHT) y = DISPLAY_HEIGHT - 1;

    out.pressed = (fingers > 0);
    out.x = (uint16_t)x;
    out.y = (uint16_t)y;
    return true;
}

#endif // TOUCH_I2C_ADDR
