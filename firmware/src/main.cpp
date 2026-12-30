/**
 * Pseudo Vinyl MP3 Player — Firmware
 * Boards (picked by the PlatformIO env, pins in src/board/):
 *   pcbv3    — MP3PlayerPCB_v3: ESP32-WROVER-E, GC9A01, encoder + Next/Prev
 *   esp32cam — AI-Thinker ESP32-CAM, camera removed, GC9A01 + CST816S touch
 *
 * Entry point: initializes all peripherals and spawns FreeRTOS tasks.
 *
 * Task layout (dual-core):
 *   Core 0: Bluetooth ONLY (controller + Bluedroid host + SBC encode).
 *           Our tasks stay off it: SD/decode flash-cache pressure on core 0
 *           contributed to L2CAP congestion → A2DP stutter/stalls.
 *   Core 1: audio_task   — MP3 decode + output feed (prio 3)
 *   Core 1: input_task   — Buttons/encoder or touch polling (prio 2)
 *   Core 1: ui_task      — LVGL display refresh (~60fps, prio 1)
 *
 * Controls, the same rule on every screen (details: ui/ring_nav.h):
 *   turn      moves   — volume on the record, highlight or value elsewhere
 *   push      does    — play/pause on the record, choose/save elsewhere
 *   hold      back one level; on the record it opens the ring
 *   Next/Prev change the track, nothing else
 *
 * PCB v3: encoder (turn, push, hold 0.65s) and the Next/Prev buttons. The
 * serial console ("help") works alongside them.
 * ESP32-CAM touch: drag up/down = turn, tap = push, long press = hold, swipe
 * left/right = Next/Prev. esp32cam-debug build: touch off, console instead.
 *
 * The input task only queues events. The UI task takes them out, so menus and
 * the timer are touched by one task only (display/ui_manager.h).
 */

#include <Arduino.h>
#include <esp_heap_caps.h>  // heap_caps_get_largest_free_block (PSRAM report)
#include "config.h"
#include "display/display_manager.h"
#include "display/ui_manager.h"
#include "input/input_manager.h"
#include "settings/app_settings.h"
#include "storage/sd_manager.h"
#include "storage/library.h"
#include "audio/audio_manager.h"
#include "bluetooth/bt_manager.h"
#include "debug/debug_console.h"
#include "debug/heap_report.h"
#include "power/battery.h"
#include "power/power_manager.h"

// ── Task Handles ────────────────────────────────────────────
static TaskHandle_t audioTaskHandle = nullptr;
static TaskHandle_t uiTaskHandle = nullptr;
static TaskHandle_t inputTaskHandle = nullptr;

// ═══════════════════════════════════════════════════════════
// AUDIO TASK (Core 1) — MP3 decode + output feed
// ═══════════════════════════════════════════════════════════
void audioTask(void *param) {
    Serial.println("[Task] Audio task started on Core 1");

    for (;;) {
        AudioMgr::loop();
        // Yield briefly; with the screen off there is nothing to decode
        const bool rest = Power::isBlank() && !AudioMgr::isSounding();
        vTaskDelay(pdMS_TO_TICKS(rest ? BLANK_AUDIO_MS : 1));
    }
}

// SD mount + song scan now run once during setup(), right after BT/audio
// init — see the boot-order comment there. This used to be deferred until
// a speaker connected (BtMgr::isStreaming()), because on the no-PSRAM
// WROOM-32 mounting FATFS fragmented the heap down to a ~20KB largest block,
// which starved the A2DP connection handshake (~50KB contiguous, transient).
// On the WROVER, hardware bring-up (docs/MEMORY.md) measured largest=81908
// AFTER BT init + SD mount + a full 15-song list — comfortably above that
// 50KB need, with no connect-time race left to lose since the mount now
// happens once, well before any speaker connects. Not yet re-verified on
// hardware with THIS ordering (mount always runs, not gated on a connect
// event) — watch the same free=/largest= log lines after flashing.
static void mountStorageAtBoot() {
    Serial.printf("[Storage] Mounting SD (free=%u largest=%u)\n",
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    if (Storage::init()) {
        uint32_t t0 = millis();
        Library::build();       // the only scan: playlists are filtered from it
        AudioMgr::setPlaylist(&Library::songs(0));
        Serial.printf("[Storage] Library ready in %u ms (free=%u largest=%u)\n",
                      (unsigned)(millis() - t0), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    } else {
        Serial.println("[Storage] SD mount FAILED");
    }
}

// ═══════════════════════════════════════════════════════════
// UI TASK (Core 1) — LVGL refresh + state sync
// ═══════════════════════════════════════════════════════════
void uiTask(void *param) {
    Serial.println("[Task] UI task started on Core 1");

    uint32_t lastBtPoll = 0;

    for (;;) {
        uint32_t now = millis();
        if (now - lastBtPoll > 250) {
            lastBtPoll = now;
            BtMgr::maintain();
        }

        Battery::update(now);   // also with the screen off
        if (!Power::update()) {
            vTaskDelay(pdMS_TO_TICKS(BLANK_POLL_MS));
            continue;
        }

        UI::update();       // inputs, timer, what changed on screen
        Display::update();  // LVGL draws it

        vTaskDelay(pdMS_TO_TICKS(UI_REFRESH_MS));
    }
}

// ═══════════════════════════════════════════════════════════
// INPUT TASK (Core 1) — Buttons/encoder, touch, debug console → events
// ═══════════════════════════════════════════════════════════
void inputTask(void *param) {
    Serial.println("[Task] Input task started on Core 1");

    for (;;) {
        Input::poll();
#if !TOUCH_ENABLED
        DebugConsole::poll();   // GPIO 1/3 are the UART here, not the touch bus
#endif
        vTaskDelay(pdMS_TO_TICKS(INPUT_POLL_MS));
    }
}

// ═══════════════════════════════════════════════════════════
// ARDUINO ENTRY POINTS
// ═══════════════════════════════════════════════════════════

void setup() {
    Power::begin();

#ifdef PIN_FLASH_LED
    // The ESP32-CAM's white flash LED hangs off GPIO 4 through a transistor;
    // left floating it can glow. Hold it off.
    pinMode(PIN_FLASH_LED, OUTPUT);
    digitalWrite(PIN_FLASH_LED, LOW);
#endif

    // With touch, serial works until Input::init() (step 5) gives GPIO 1/3 to
    // the I2C bus — so every boot log below still prints in the normal build.
    Serial.begin(115200);
    if (!Power::wokeUp()) delay(500);   // time for a monitor to attach; not on a wake-up
    Serial.println("\n═══════════════════════════════════");
    Serial.println("  Pseudo Vinyl MP3 Player v2.0");
    Serial.println("  " BOARD_NAME);
    Serial.println("═══════════════════════════════════\n");

    if (Power::wokeUp()) Serial.println("[Power] Woke from deep sleep");
    HeapReport::print("boot start");

    // PSRAM (4MB mapped on both boards) carries the >4KB allocations (album art,
    // big LVGL/FATFS blocks) — if it did not initialize, every heap figure
    // below reverts to the old razor-thin WROOM budget and the failures in
    // docs/MEMORY.md come straight back. Fail loudly rather than limping.
    if (psramFound()) {
        Serial.printf("[PSRAM] ok: size=%u free=%u largest=%u\n",
                      ESP.getPsramSize(), ESP.getFreePsram(),
                      heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    } else {
        Serial.println("[PSRAM] *** NOT FOUND *** — running on internal SRAM "
                       "only. Check BOARD_HAS_PSRAM and that this module "
                       "really has PSRAM.");
    }

    // 1. Display
    Display::init();
    UI::init();
    Serial.println("[Boot] Display ready");
    HeapReport::print("after display+UI");

    // 2. Debug console (PCB v3 and esp32cam-debug — in the normal ESP32-CAM
    //    build the serial pins become the touch bus, see step 5)
#if !TOUCH_ENABLED
    DebugConsole::init();
#endif

    // 3. Bluetooth (target device from NVS) + audio pipeline.
    //    AudioMgr::init starts A2DP if the saved output mode is Bluetooth.
    //    Done BEFORE the SD mount so the Classic-BT / A2DP stack (needs
    //    ~120KB to init) gets the heap while it's still plentiful — the
    //    FATFS mount retains ~80KB and would otherwise starve it.
    HeapReport::print("before BT/audio");
    BtMgr::init();
    AudioMgr::init();
    Settings::load();
    AudioMgr::setPlayMode((PlayMode)Settings::get().playMode);
    HeapReport::print("after BT/audio");

    // 4. Mount SD + scan the library now, still in setup() — songs must be
    //    browsable/playable at boot, not only after a speaker connects. Runs
    //    AFTER BT/audio init (step 3) so Bluedroid claims its ~120KB while
    //    the heap is still uncontested; FATFS mounting after that point measured
    //    largest=81908 on hardware (docs/MEMORY.md), well clear of the ~50KB
    //    the A2DP handshake needs later when a speaker actually connects.
    mountStorageAtBoot();
#ifdef PIN_FLASH_LED
    digitalWrite(PIN_FLASH_LED, LOW);   // re-assert after the SDMMC pin setup
#endif
    UI::ready();
    Power::restore();
    HeapReport::print("after storage mount");

    // 5. Controls. LAST before the tasks on purpose: with touch it ends Serial
    //    and turns GPIO 1/3 into the I2C bus, so everything above gets logged.
    Input::init();
    Input::noteActivity();      // the idle time counts from here

    // 6. Spawn FreeRTOS tasks. Heap is tight after the BT stack + FATFS mount,
    //    and each stack must come from a single contiguous block. Create the
    //    small input task FIRST — it carries both the hardware controls and the
    //    serial debug console, so it must not be the one starved of a stack.
    //    Verify every task actually starts (a silent failure here previously
    //    killed all input).
    BaseType_t ok;
    ok = xTaskCreatePinnedToCore(inputTask, "input", 3072, nullptr, 2, &inputTaskHandle, 1);
    if (ok != pdPASS) Serial.println("[Boot] ERROR: input task failed to start!");
    ok = xTaskCreatePinnedToCore(uiTask,    "ui",    8192, nullptr, 1, &uiTaskHandle,    1);
    if (ok != pdPASS) Serial.println("[Boot] ERROR: ui task failed to start!");
    // Audio on core 1 WITH the UI, not core 0: the BT controller + host +
    // SBC encoder get core 0 to themselves. Decode at prio 3 preempts the
    // UI's LVGL rendering, which is the right priority order for a music
    // player (dropped frames beat dropped audio).
    ok = xTaskCreatePinnedToCore(audioTask, "audio", 6144, nullptr, 3, &audioTaskHandle, 1);
    if (ok != pdPASS) Serial.println("[Boot] ERROR: audio task failed to start!");

    Serial.println("[Boot] Tasks launched");
    HeapReport::print("tasks launched");

    // 7. setup() runs on the Arduino loopTask, which carries an 8KB stack.
    //    Everything lives in our own tasks, so delete it — loop() below
    //    never runs and the stack + TCB return to the heap.
    vTaskDelete(nullptr);
}

void loop() {
    // Never runs — the loopTask deletes itself at the end of setup()
}
