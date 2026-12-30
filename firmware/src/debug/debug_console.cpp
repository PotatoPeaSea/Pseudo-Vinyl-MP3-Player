#include "../config.h"

#include <Arduino.h>
#include "debug_console.h"
#include "../input/input_manager.h"
#include "../display/display_manager.h"
#include "../display/ui_manager.h"
#include "heap_report.h"
#include "../power/power_manager.h"

// ── Command table ───────────────────────────────────────────
// Each command maps a word (and a single-key shortcut) to an event.
struct Command {
    const char *word;       // Full command, e.g. "play"
    char        key;        // Single-char shortcut, e.g. 'p' (0 = none)
    InputEvent  event;
    const char *help;
};

// PCB v3: runs alongside the encoder and buttons. ESP32-CAM: stands in for
// the touch panel in the esp32cam-debug build (touch and the serial port
// share GPIO 1/3). The matching physical control is in brackets.
#if BUTTONS_ENABLED
#define CONTROL(v3, touch) " [" v3 "]"
#else
#define CONTROL(v3, touch) " [" touch "]"
#endif

static const Command COMMANDS[] = {
    { "push",  'p', InputEvent::ENC_PUSH, "Do it: play/pause, choose, save" CONTROL("push encoder", "tap") },
    { "hold",  'h', InputEvent::ENC_HOLD, "Back one level; on the record: open the ring" CONTROL("hold encoder", "long press") },
    { "cw",    '+', InputEvent::ENC_CW,   "Turn right: volume up, next row" CONTROL("turn right", "drag up") },
    { "ccw",   '-', InputEvent::ENC_CCW,  "Turn left: volume down, previous row" CONTROL("turn left", "drag down") },
    { "next",  'n', InputEvent::BTN_NEXT, "Next track, on every screen" CONTROL("Next", "swipe left") },
    { "prev",  'b', InputEvent::BTN_PREV, "Previous track, on every screen" CONTROL("Prev", "swipe right") },
};
static const int NUM_COMMANDS = sizeof(COMMANDS) / sizeof(COMMANDS[0]);

// Alternate spellings accepted for convenience
struct Alias { const char *word; const char *canonical; };
static const Alias ALIASES[] = {
    { "play",   "push" },
    { "pause",  "push" },
    { "press",  "push" },
    { "enter",  "push" },
    { "back",   "hold" },
    { "up",     "cw"   },
    { "down",   "ccw"  },
    { "right",  "cw"   },
    { "left",   "ccw"  },
    { "turn",   "cw"   },
};
static const int NUM_ALIASES = sizeof(ALIASES) / sizeof(ALIASES[0]);

// Run by the UI task (UI::console), because they reach into the UI's state
struct UiCommand { const char *word; const char *help; };
static const UiCommand UI_COMMANDS[] = {
    { "goto",     "goto <screen>: record ring timer playlists songs bluetooth settings timerset" },
    { "state",    "Print screen, timer and player state" },
    { "speed",    "speed <n>: run the timer n times faster (\"speed 1\" = normal)" },
    { "endphase", "End the running timer phase now" },
    { "chime",    "chime [2]: play the focus-over chime (2 = break-over)" },
    { "batt",     "Battery state; batt <mV>: correct it to a multimeter reading (0 = undo)" },
    { "mode",     "Cycle play mode" },
    { "tone",     "Toggle 440Hz test tone (bypasses SD+MP3)" },
};

// ── Line buffer ─────────────────────────────────────────────
static char lineBuf[64];
static uint8_t lineLen = 0;

static void printHelp() {
    Serial.println();
    Serial.println("── Debug Console Commands ─────────────────────────");
    for (int i = 0; i < NUM_COMMANDS; i++) {
        Serial.printf("  %-6s (%c)  %s\n", COMMANDS[i].word, COMMANDS[i].key, COMMANDS[i].help);
    }
    for (const UiCommand &c : UI_COMMANDS) Serial.printf("  %-11s %s\n", c.word, c.help);
    Serial.println("  heap        Heap report (internal + PSRAM) and UI frame timing");
    Serial.println("  blank       Screen off now (normally after 30 s idle)");
    Serial.println("  sleep       Deep sleep now (normally after 5 min idle); push the knob to wake");
    Serial.println("  help   (?)  Show this list");
    Serial.println();
    Serial.println("  Repeat with a count: \"cw 5\" turns the encoder 5 clicks.");
    Serial.println("  Shortcuts need Enter too, except + and - which fire instantly.");
    Serial.println("  Aliases: play/pause/press/enter=push, back=hold,");
    Serial.println("           up/right/turn=cw, down/left=ccw");
    Serial.println("───────────────────────────────────────────────────");
}

static const Command *findCommand(const char *word) {
    for (int i = 0; i < NUM_ALIASES; i++) {
        if (strcmp(word, ALIASES[i].word) == 0) {
            word = ALIASES[i].canonical;
            break;
        }
    }
    for (int i = 0; i < NUM_COMMANDS; i++) {
        if (strcmp(word, COMMANDS[i].word) == 0) return &COMMANDS[i];
    }
    return nullptr;
}

static void fire(const Command *cmd, int count) {
    if (count < 1) count = 1;
    if (count > 50) count = 50;     // the event queue holds 63
    for (int i = 0; i < count; i++) {
        Input::inject(cmd->event);
    }
    Serial.printf("[Debug] %s x%d\n", cmd->word, count);
}

static void handleLine(char *line) {
    // Lowercase + split into "word [count]"
    for (char *c = line; *c; c++) *c = tolower(*c);

    char *word = strtok(line, " \t");
    if (!word) return;
    char *countStr = strtok(nullptr, " \t");
    int count = countStr ? atoi(countStr) : 1;

    if (strcmp(word, "help") == 0 || strcmp(word, "?") == 0) {
        printHelp();
        return;
    }

    if (strcmp(word, "heap") == 0) {
        HeapReport::print("console");
        Display::requestFrameStats();   // printed by the UI task
        return;
    }

    if (strcmp(word, "blank") == 0) {
        Power::requestBlank();
        return;
    }
    if (strcmp(word, "sleep") == 0) {
        Power::requestOff();
        return;
    }

    for (const UiCommand &c : UI_COMMANDS) {
        if (strcmp(word, c.word) != 0) continue;
        if (!UI::console(word, countStr)) Serial.println("[Debug] busy, try again");
        return;
    }

    const Command *cmd = findCommand(word);

    // Single-char shortcut typed as a full line (e.g. "p<Enter>")
    if (!cmd && strlen(word) == 1) {
        for (int i = 0; i < NUM_COMMANDS; i++) {
            if (COMMANDS[i].key == word[0]) { cmd = &COMMANDS[i]; break; }
        }
    }

    if (cmd) {
        fire(cmd, count);
    } else {
        Serial.printf("[Debug] Unknown command: \"%s\" — type \"help\"\n", word);
    }
}

// ── Public API ──────────────────────────────────────────────

void DebugConsole::init() {
#if BUTTONS_ENABLED
    Serial.println("[Debug] Serial console active alongside the buttons");
#else
    Serial.println("[Debug] Serial console active — touch is off in this build, drive the UI over serial");
#endif
    printHelp();
}

void DebugConsole::poll() {
    while (Serial.available()) {
        char c = Serial.read();
        Input::noteActivity();

        if (c == '\r') continue;

        if (c == '\n') {
            lineBuf[lineLen] = '\0';
            if (lineLen > 0) handleLine(lineBuf);
            lineLen = 0;
            continue;
        }

        // +/- fire instantly without Enter; letters must be buffered since
        // they may start a command word (e.g. 'p' begins "press" and "play")
        if (lineLen == 0 && (c == '+' || c == '-')) {
            char tmp[2] = { c, '\0' };
            handleLine(tmp);
            continue;
        }

        if (lineLen < sizeof(lineBuf) - 1) {
            lineBuf[lineLen++] = c;
        }
    }
}
