// PCB v3 bring-up test — standalone firmware, built only by [env:pcbv3-pintest].
//
//   pio run -e pcbv3-pintest -t upload && pio device monitor
//
// Made for a board fresh from JLCPCB: nothing hand-soldered has to be fitted
// except the power switch. WITHOUT SW1 THE BOARD STAYS OFF: R9 holds the
// regulator's enable low, so there is no 3V3 and the CH340C never shows up on
// USB. Fit SW1, or bridge its square pad (1) to the middle pad (2).
//
// At boot it only reads: chip, flash, PSRAM, battery, and each line through
// the weak internal pulls. Nothing is driven until you send a command, and
// every driven line is read back at once and released if it doesn't follow
// (a short). Encoder, button, battery and SD MISO lines are never driven.
//
// Serial commands (115200, send with newline):
//   t          test the lines: stuck LOW/HIGH, missing pull-ups, and bridges
//              between neighbours (this one drives each TFT/SD line LOW briefly)
//   i          live input readout on/off (on at boot): encoder, push, Next, Prev
//   v          battery voltage
//   m          mount the SD card, list it, time a read (never writes)
//   c          chip / flash / PSRAM report, with a PSRAM read/write test
//   ?          this list and the pin list
//   n / p / <number>   pick a pin
//   h / l / b  drive the picked pin HIGH / LOW / blink it at 1 Hz
//   r          release the picked pin and read it
//   a          walk: blink every drivable pin for 3 s in turn
#ifdef PIN_TEST
#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <esp_flash.h>
#include <esp32/spiram.h>
#include "config.h"

// ── Pins ────────────────────────────────────────────────────

enum class Kind : uint8_t {
    LINE,           // we drive it; nothing on the board pulls it
    LINE_PULLED,    // we drive it; 10k pull-up on the board
    SENSE_PULLED,   // the SD card drives it; 10k pull-up on the board
    CONTACT,        // encoder contact to GND, internal pull-up only
    INPUT_ONLY,     // GPIO 34/35: button to GND, 10k pull-up on the board
    BATTERY,        // battery divider
    TIED_GND,       // wired straight to GND: never drive
    TIED_3V3,       // wired straight to 3V3: never drive
};

struct TestPin { uint8_t gpio; Kind kind; const char *name; };

static const TestPin PINS[] = {
    { PIN_TFT_MOSI, Kind::LINE,         "TFT MOSI (J3 pin 4)" },
    { PIN_TFT_SCLK, Kind::LINE,         "TFT SCLK (J3 pin 5)" },
    { PIN_TFT_DC,   Kind::LINE,         "TFT DC   (J3 pin 3)" },
    { PIN_J3_TIED_GND, Kind::TIED_GND,  "J3 pin 6 (wired to GND)" },
    { PIN_J3_TIED_3V3, Kind::TIED_3V3,  "J3 pin 7 (wired to 3V3)" },
    { PIN_SD_SCK,   Kind::LINE,         "SD SCK   (J4 pin 5)" },
    { PIN_SD_MOSI,  Kind::LINE,         "SD MOSI  (J4 pin 3)" },
    { PIN_SD_CS,    Kind::LINE_PULLED,  "SD CS    (J4 pin 2, R16)" },
    { PIN_SD_MISO,  Kind::SENSE_PULLED, "SD MISO  (J4 pin 7, R17)" },
    { PIN_ENC_A,    Kind::CONTACT,      "ENC A    (SW2)" },
    { PIN_ENC_B,    Kind::CONTACT,      "ENC B    (SW2)" },
    { PIN_ENC_SW,   Kind::CONTACT,      "ENC push (SW2)" },
    { PIN_BTN_NEXT, Kind::INPUT_ONLY,   "NEXT     (SW4, R21)" },
    { PIN_BTN_PREV, Kind::INPUT_ONLY,   "PREV     (SW3, R20)" },
    { PIN_BATT_ADC, Kind::BATTERY,       "BATTERY  (R10/R11)" },
};
static const int N = sizeof(PINS) / sizeof(PINS[0]);

static int cur = 0;
static bool blinking = false;

static bool driveable(const TestPin &p) {
    return p.kind == Kind::LINE || p.kind == Kind::LINE_PULLED;
}

// The resting state of every pin: an input, with a pull-up where the board
// has none but the signal needs one.
static void release(const TestPin &p) {
    pinMode(p.gpio, p.kind == Kind::CONTACT ? INPUT_PULLUP : INPUT);
}

// Drive a line and check it follows. A line that doesn't is shorted to
// something stronger, so let go of it straight away.
static bool drive(const TestPin &p, bool level) {
    if (!driveable(p)) {
        Serial.printf("GPIO %d (%s) is an input on this board, not driving it\n", p.gpio, p.name);
        return false;
    }
    digitalWrite(p.gpio, level);
    pinMode(p.gpio, OUTPUT);        // OUTPUT keeps the input buffer on
    delayMicroseconds(20);
    if (digitalRead(p.gpio) == (int)level) return true;
    release(p);
    Serial.printf("GPIO %d (%s) won't go %s: shorted to %s? Released.\n",
                  p.gpio, p.name, level ? "HIGH" : "LOW", level ? "GND" : "3V3");
    return false;
}

static bool readWith(const TestPin &p, uint8_t mode) {
    pinMode(p.gpio, mode);
    delayMicroseconds(500);
    return digitalRead(p.gpio);
}

// ── Live inputs ─────────────────────────────────────────────

struct Switch { uint8_t gpio; const char *name; bool raw, down; uint32_t since; };
static Switch switches[] = {
    { PIN_ENC_SW,   "ENC push" },
    { PIN_BTN_NEXT, "NEXT" },
    { PIN_BTN_PREV, "PREV" },
};

static portMUX_TYPE encMux = portMUX_INITIALIZER_UNLOCKED;
static volatile int encSteps = 0;                   // signed quadrature steps
static volatile int encEdgesA = 0, encEdgesB = 0;
static volatile uint32_t encLastEdge = 0;
static uint8_t encState = 0;
static bool live = true;

static const DRAM_ATTR int8_t ENC_TABLE[16] = {
    0, -1, 1, 0,  1, 0, 0, -1,  -1, 0, 0, 1,  0, 1, -1, 0
};

static void IRAM_ATTR encISR() {
    portENTER_CRITICAL_ISR(&encMux);
    uint8_t s = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
    if ((s ^ encState) & 2) encEdgesA = encEdgesA + 1;
    if ((s ^ encState) & 1) encEdgesB = encEdgesB + 1;
    encSteps = encSteps + ENC_TABLE[(encState << 2) | s];
    encState = s;
    encLastEdge = millis();
    portEXIT_CRITICAL_ISR(&encMux);
}

static void resetInputs() {
    for (const TestPin &p : PINS) release(p);
    delay(2);
    for (Switch &s : switches) {
        s.raw = s.down = !digitalRead(s.gpio);
        s.since = millis();
    }
    portENTER_CRITICAL(&encMux);
    encState = (digitalRead(PIN_ENC_A) << 1) | digitalRead(PIN_ENC_B);
    encSteps = encEdgesA = encEdgesB = 0;
    portEXIT_CRITICAL(&encMux);
}

static void pollInputs() {
    for (Switch &s : switches) {
        bool down = !digitalRead(s.gpio);
        if (down != s.raw) { s.raw = down; s.since = millis(); }
        if (s.raw != s.down && millis() - s.since >= 10) {
            s.down = s.raw;
            if (live) Serial.printf("[input] %s %s\n", s.name, s.down ? "PRESSED" : "released");
        }
    }

    // Report a movement once the encoder has been still for a moment, so one
    // slow click shows how many steps this encoder makes per click.
    portENTER_CRITICAL(&encMux);
    int steps = encSteps, a = encEdgesA, b = encEdgesB;
    bool done = (a || b) && millis() - encLastEdge > 150;
    if (done) encSteps = encEdgesA = encEdgesB = 0;
    portEXIT_CRITICAL(&encMux);
    if (!done || !live) return;

    Serial.printf("[input] ENC %+d steps %s (A edges %d, B edges %d, now A=%d B=%d)\n",
                  steps, steps > 0 ? "clockwise" : steps < 0 ? "anticlockwise" : "",
                  a, b, digitalRead(PIN_ENC_A), digitalRead(PIN_ENC_B));
    if (a && !b) Serial.println("        only A moves: check B (GPIO 33) and the common pin");
    if (b && !a) Serial.println("        only B moves: check A (GPIO 32) and the common pin");
}

// ── Reports ─────────────────────────────────────────────────

static void chipReport() {
    uint32_t flash = 0;
    esp_flash_get_physical_size(nullptr, &flash);   // the chip itself, not the image header
    Serial.printf("[chip]  %s rev %d, %d cores, %d MHz\n", ESP.getChipModel(),
                  ESP.getChipRevision(), ESP.getChipCores(), getCpuFrequencyMhz());
    Serial.printf("[flash] %u MB  %s\n", flash >> 20,
                  flash == 4u << 20 ? "OK" : "*** expected 4 MB ***");

    if (!psramFound()) {
        Serial.println("[psram] *** NOT FOUND *** expected 8 MB (is U1 a WROVER, soldered well?)");
        return;
    }
    size_t chip = esp_spiram_get_size();
    Serial.printf("[psram] %u MB chip, %u KB mapped  %s\n", chip >> 20, ESP.getPsramSize() >> 10,
                  chip == 8u << 20 ? "OK (only 4 MB is mappable)" : "*** expected 8 MB ***");

    size_t words = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 4;
    volatile uint32_t *mem = (volatile uint32_t *)heap_caps_malloc(words * 4, MALLOC_CAP_SPIRAM);
    if (!mem) { Serial.println("[psram] couldn't allocate a test block"); return; }
    uint32_t bad = 0;
    for (size_t i = 0; i < words; i++) mem[i] = i * 2654435761u;
    for (size_t i = 0; i < words; i++) if (mem[i] != i * 2654435761u) bad++;
    free((void *)mem);
    Serial.printf("[psram] read/write test over %u KB: %s (%u bad words)\n",
                  words * 4 >> 10, bad ? "*** FAILED ***" : "OK", bad);
}

static void batteryReport() {
    uint32_t sum = 0;
    for (int i = 0; i < 64; i++) { sum += analogReadMilliVolts(PIN_BATT_ADC); delay(1); }
    float pin = sum / 64.0f;
    Serial.printf("[batt]  pin %.0f mV -> cell %.2f V  (GPIO %d, x%.1f divider)\n",
                  pin, pin * BATT_DIVIDER / 1000.0f, PIN_BATT_ADC, BATT_DIVIDER);
    Serial.println("        With no cell fitted this is the charger's idle output, not a battery.");
}

// Weak internal pulls only: safe on any board, whatever is fitted.
static int checkLevels() {
    int problems = 0;
    Serial.println("[lines] levels (weak pulls only):");
    for (const TestPin &p : PINS) {
        if (p.kind == Kind::BATTERY) continue;
        const char *verdict = "OK";
        char extra[24] = "";

        if (p.kind == Kind::INPUT_ONLY) {
            uint32_t mv = analogReadMilliVolts(p.gpio);
            release(p);             // analogRead turned the digital input off
            snprintf(extra, sizeof(extra), " (%u mV)", mv);
            if (mv < 500)       verdict = "LOW: pressed, or shorted to GND";
            else if (mv < 2700) verdict = "FLOATING: pull-up missing?";
        } else {
            bool up = readWith(p, INPUT_PULLUP);
            bool down = readWith(p, INPUT_PULLDOWN);
            release(p);
            bool pulled = (p.kind == Kind::LINE_PULLED || p.kind == Kind::SENSE_PULLED);
            if (p.kind == Kind::TIED_GND)
                verdict = !up ? "OK" : down ? "*** AT 3V3, should be GND ***" : "not wired to GND yet";
            else if (p.kind == Kind::TIED_3V3)
                verdict = down ? "OK" : !up ? "*** AT GND, should be 3V3 ***" : "not wired to 3V3 yet";
            else if (!up && p.kind == Kind::CONTACT)
                verdict = "LOW: contact closed (turn one click, retest), or shorted to GND";
            else if (!up)             verdict = "STUCK LOW: shorted to GND?";
            else if (pulled && !down) verdict = "NO PULL-UP: 10k missing or open?";
            else if (!pulled && down) verdict = "HELD HIGH: shorted to 3V3? (or a pull-up on a fitted module)";
        }
        if (strcmp(verdict, "OK") != 0) problems++;
        Serial.printf("  GPIO %2d  %-26s %s%s\n", p.gpio, p.name, verdict, extra);
    }
    return problems;
}

// Pull each TFT/SD line LOW in turn and see whether any other line follows.
static int checkBridges() {
    int problems = 0;
    Serial.println("[lines] bridges (each TFT/SD line LOW in turn):");
    for (const TestPin &p : PINS)
        if (p.kind != Kind::INPUT_ONLY && p.kind != Kind::BATTERY) pinMode(p.gpio, INPUT_PULLUP);
    delay(2);

    bool idle[N];
    for (int i = 0; i < N; i++) idle[i] = digitalRead(PINS[i].gpio);

    for (const TestPin &d : PINS) {
        if (!driveable(d)) continue;
        if (!drive(d, LOW)) { problems++; pinMode(d.gpio, INPUT_PULLUP); continue; }
        delayMicroseconds(500);
        for (int i = 0; i < N; i++) {
            const TestPin &o = PINS[i];
            if (&o == &d || o.kind == Kind::BATTERY || !idle[i]) continue;
            if (!digitalRead(o.gpio)) {
                Serial.printf("  BRIDGED: GPIO %d (%s) <-> GPIO %d (%s)\n",
                              d.gpio, d.name, o.gpio, o.name);
                problems++;
            }
        }
        pinMode(d.gpio, INPUT_PULLUP);
        delayMicroseconds(500);
    }
    return problems;
}

static void lineTest() {
    int problems = checkLevels() + checkBridges();
    if (problems) Serial.printf("[lines] %d thing(s) to check, see above\n", problems);
    else          Serial.println("[lines] all OK");
}

// ── SD card ─────────────────────────────────────────────────

static SPIClass sdSPI(HSPI);   // same host as the player (TFT_eSPI has VSPI)

// CMD0 by hand: tells "nothing answers" apart from "answers, won't mount".
static uint8_t sdReset() {
    static const uint8_t CMD0[] = { 0x40, 0, 0, 0, 0, 0x95 };
    uint8_t r = 0xFF;
    digitalWrite(PIN_SD_CS, HIGH);
    pinMode(PIN_SD_CS, OUTPUT);
    sdSPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
    for (int i = 0; i < 10; i++) sdSPI.transfer(0xFF);
    digitalWrite(PIN_SD_CS, LOW);
    for (uint8_t b : CMD0) sdSPI.transfer(b);
    for (int i = 0; i < 10 && r == 0xFF; i++) r = sdSPI.transfer(0xFF);
    digitalWrite(PIN_SD_CS, HIGH);
    sdSPI.transfer(0xFF);
    sdSPI.endTransaction();
    return r;
}

static void sdList() {
    static const char *TYPES[] = { "none", "MMC", "SDSC", "SDHC/SDXC", "unknown" };
    Serial.printf("[sd]    %s, %llu MB\n", TYPES[SD.cardType()], SD.cardSize() >> 20);

    File root = SD.open("/");
    String timed;
    int shown = 0;
    while (File f = root.openNextFile()) {
        if (shown++ < 12) {
            if (f.isDirectory()) Serial.printf("        %s/\n", f.name());
            else                 Serial.printf("        %s  %u KB\n", f.name(), (unsigned)(f.size() >> 10));
        }
        if (timed.isEmpty() && !f.isDirectory() && f.size() >= 256 * 1024) timed = f.path();
    }
    if (shown > 12) Serial.printf("        ... %d entries in all\n", shown);
    if (shown == 0) Serial.println("        (card is empty)");
    if (timed.isEmpty()) {
        Serial.println("[sd]    no file over 256 KB in the root, skipping the read test");
        return;
    }

    static uint8_t buf[4096];
    File f = SD.open(timed);
    size_t total = 0, n;
    uint32_t t0 = millis();
    while (total < 1024 * 1024 && (n = f.read(buf, sizeof(buf))) > 0) total += n;
    uint32_t ms = millis() - t0;
    size_t want = min((size_t)f.size(), (size_t)(1024 * 1024));
    Serial.printf("[sd]    read %u of %u KB of %s: %u KB/s  %s\n", (unsigned)(total >> 10),
                  (unsigned)(want >> 10), timed.c_str(), (unsigned)(total / (ms ? ms : 1)),
                  total >= want ? "OK" : "*** READ ERROR ***");
}

static void sdTest() {
    sdSPI.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
    uint8_t r = sdReset();
    if (r == 0xFF) {
        Serial.println("[sd]    NO ANSWER: no card, not pushed in fully, or a bad SD line (run 't')");
    } else {
        Serial.printf("[sd]    card answers (R1=0x%02X%s)\n", r, r == 0x01 ? "" : ", expected 0x01");
        bool ok = false;
        for (uint32_t hz : { (uint32_t)SD_SPI_HZ, (uint32_t)SD_SPI_HZ_SLOW }) {
            ok = SD.begin(PIN_SD_CS, sdSPI, hz);
            Serial.printf("[sd]    mount at %u MHz: %s\n", hz / 1000000, ok ? "OK" : "FAILED");
            if (ok) break;
        }
        if (ok) sdList();
        else    Serial.println("[sd]    answers but won't mount: format it FAT32 (exFAT isn't supported)");
        SD.end();
    }
    sdSPI.end();
}

// ── Single pins ─────────────────────────────────────────────

static void show() {
    Serial.printf("[%d] GPIO %d  %s%s\n", cur, PINS[cur].gpio, PINS[cur].name,
                  driveable(PINS[cur]) ? "" : "  (input: use 'r')");
}

static void help() {
    Serial.println("t=test lines  i=live inputs on/off  v=battery  m=mount SD  c=chip report  ?=this");
    Serial.println("n/p/<number>=pick pin  h/l/b=drive HIGH/LOW/blink  r=release+read  a=walk");
    for (int i = 0; i < N; i++)
        Serial.printf("%c %2d: GPIO %2d  %s%s\n", i == cur ? '>' : ' ', i, PINS[i].gpio,
                      PINS[i].name, driveable(PINS[i]) ? "" : "  (input)");
}

static void selectPin(int i) {
    release(PINS[cur]);
    cur = (i + N) % N;
    show();
}

static void readPin() {
    const TestPin &p = PINS[cur];
    if (p.kind == Kind::BATTERY) { batteryReport(); return; }
    release(p);
    delay(2);
    Serial.printf("GPIO %d (%s) reads %s\n", p.gpio, p.name, digitalRead(p.gpio) ? "HIGH" : "LOW");
    if (p.kind == Kind::LINE) Serial.println("  (nothing pulls this line, so an idle reading means little)");
}

static void walk() {
    for (int i = 0; i < N; i++) {
        if (!driveable(PINS[i])) continue;
        selectPin(i);
        for (int k = 0; k < 6; k++) {
            if (!drive(PINS[i], !(k & 1))) break;
            delay(500);
        }
        release(PINS[i]);
    }
    Serial.println("walk done");
}

// ── Commands ────────────────────────────────────────────────

static void run(const String &cmd) {
    blinking = false;
    if (isDigit(cmd[0])) {
        int i = cmd.toInt();
        if (i < N) selectPin(i); else Serial.println("bad pin number");
        return;
    }
    const TestPin &p = PINS[cur];
    switch (cmd[0]) {
        case 't': lineTest(); resetInputs(); break;
        case 'm': sdTest();   resetInputs(); break;
        case 'a': walk();     resetInputs(); break;
        case 'i': live = !live; Serial.printf("live inputs %s\n", live ? "ON" : "off"); break;
        case 'v': batteryReport(); break;
        case 'c': chipReport(); break;
        case 'n': selectPin(cur + 1); break;
        case 'p': selectPin(cur - 1); break;
        case 'h': if (drive(p, HIGH)) Serial.println("HIGH (3.3V)"); break;
        case 'l': if (drive(p, LOW))  Serial.println("LOW (0V)"); break;
        case 'b': blinking = driveable(p); Serial.println(blinking ? "blinking 1 Hz" : "input, can't drive"); break;
        case 'r': readPin(); break;
        default:  help();
    }
}

void setup() {
    for (const TestPin &p : PINS) release(p);
    Serial.begin(115200);
    delay(500);
    Serial.println("\n=== PCB v3 bring-up test ===");
    chipReport();
    batteryReport();
    checkLevels();
    resetInputs();
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), encISR, CHANGE);
    attachInterrupt(digitalPinToInterrupt(PIN_ENC_B), encISR, CHANGE);
    Serial.println("\nLive inputs are ON: press Next, Prev and the encoder, and turn it one");
    Serial.printf("click at a time. The player expects %d steps per click (ENC_COUNTS_PER_DETENT).\n\n",
                  ENC_COUNTS_PER_DETENT);
    help();
}

void loop() {
    static uint32_t lastBlink = 0;
    static bool level = false;
    static String line;

    if (blinking && millis() - lastBlink >= 500) {
        lastBlink = millis();
        level = !level;
        if (!drive(PINS[cur], level)) blinking = false;
    }
    pollInputs();

    while (Serial.available()) {
        char c = Serial.read();
        if (c != '\n' && c != '\r') { if (line.length() < 16) line += c; continue; }
        line.trim();
        if (!line.isEmpty()) run(line);
        line = "";
    }
}
#endif
