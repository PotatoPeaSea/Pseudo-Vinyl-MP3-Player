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
 * PCB v3 controls (no Play button — the encoder push does that job):
 *   Now Playing: push encoder = play/pause, turn = volume,
 *                Next/Prev = next/previous track,
 *                hold Next = cycle play mode, hold encoder = song list
 *   Menus:       turn = move focus, push encoder = select,
 *                Next/Prev = next/previous screen,
 *                hold encoder = back (on the song list: to Now Playing)
 *   The serial console ("help") works alongside them.
 *
 * ESP32-CAM touch controls (no GPIOs left for buttons):
 *   Now Playing: tap = play/pause, tap top bar = cycle play mode,
 *                swipe left/right = next/previous track,
 *                drag up/down = volume, long press = song list
 *   Menus:       tap an item = select, drag = scroll,
 *                swipe left/right = next/previous screen,
 *                long press = back (on the song list: to Now Playing)
 *   esp32cam-debug build: touch off, serial console instead ("help").
 */

#include <Arduino.h>
#include <esp_heap_caps.h>  // heap_caps_get_largest_free_block (PSRAM report)
#include <lvgl.h>   // LV_KEY_* codes for UI::sendKey
#include "config.h"
#include "display/display_manager.h"
#include "display/ui_manager.h"
#include "input/input_manager.h"
#include "storage/sd_manager.h"
#include "audio/audio_manager.h"
#include "bluetooth/bt_manager.h"
#include "debug/debug_console.h"

// ── Task Handles ────────────────────────────────────────────
static TaskHandle_t audioTaskHandle = nullptr;
static TaskHandle_t uiTaskHandle = nullptr;
static TaskHandle_t inputTaskHandle = nullptr;

// ── Song library (shared state) ─────────────────────────────
static std::vector<SongInfo> songs;
static std::vector<PlaylistInfo> playlists;   // "All Songs" + one per top-level SD folder

// ═══════════════════════════════════════════════════════════
// AUDIO TASK (Core 1) — MP3 decode + output feed
// ═══════════════════════════════════════════════════════════
void audioTask(void *param) {
    Serial.println("[Task] Audio task started on Core 1");

    for (;;) {
        AudioMgr::loop();
        vTaskDelay(pdMS_TO_TICKS(1));   // Yield briefly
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
        playlists = Storage::scanPlaylists("/");
        songs = Storage::scanMusic("/");
        // All take a pointer to the single app-lifetime vectors — no copies
        AudioMgr::setPlaylist(&songs);
        UI::setPlaylists(&playlists);
        UI::setSongList(&songs);
        Serial.printf("[Storage] %d songs, %d playlist(s) loaded (free=%u largest=%u)\n",
                      songs.size(), playlists.size(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    } else {
        Serial.println("[Storage] SD mount FAILED");
    }
}

// Applies a playlist switch requested from the Playlists screen. Rescanning
// SD + repointing AudioMgr/UI at a new song set is too heavy for an LVGL
// event callback, so this runs from the UI task (see UI::pollPlaylistSelect).
static void maybeSwitchPlaylist() {
    int idx = UI::pollPlaylistSelect();
    if (idx < 0 || idx >= (int)playlists.size()) return;

    const PlaylistInfo &pl = playlists[idx];
    Serial.printf("[Storage] Switching to playlist '%s' (%s)\n", pl.name.c_str(), pl.path.c_str());

    // Stop playback before the swap: setPlaylist() alone resets currentIdx
    // but doesn't close the open file, and `songs` is reassigned in place
    // (same vector, new contents) — a still-playing index from the old
    // playlist would otherwise point at an unrelated song in the new one.
    AudioMgr::stop();
    songs = Storage::scanMusic(pl.path.c_str());
    AudioMgr::setPlaylist(&songs);
    UI::setSongList(&songs);
    UI::showScreen(Screen::SONG_LIST);
    Serial.printf("[Storage] %d songs loaded from '%s' (free=%u largest=%u)\n",
                  songs.size(), pl.name.c_str(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

// ═══════════════════════════════════════════════════════════
// UI TASK (Core 1) — LVGL refresh + state sync
// ═══════════════════════════════════════════════════════════
void uiTask(void *param) {
    Serial.println("[Task] UI task started on Core 1");

    bool lastBtConnected = false;
    uint32_t lastBtPoll = 0;

    for (;;) {
        maybeSwitchPlaylist();   // applies a pending Playlists-screen selection, if any

        // Update now-playing info
        const SongInfo *current = AudioMgr::currentSong();
        UI::setNowPlaying(current, AudioMgr::isPlaying());
        UI::setProgress(AudioMgr::positionSec(), AudioMgr::durationSec());
        UI::setVolume(AudioMgr::getVolume(), MAX_VOLUME);
        UI::setPlayModeIndicator(AudioMgr::getPlayMode());

        // Bluetooth state → UI (poll a few times a second, not every frame)
        uint32_t now = millis();
        if (now - lastBtPoll > 250) {
            lastBtPoll = now;

            if (BtMgr::scanListChanged()) {
                UI::setBtDevices(BtMgr::scanResults());
            }

            bool conn = BtMgr::isConnected();
            if (conn != lastBtConnected) {
                lastBtConnected = conn;
                UI::setBtStatus(conn ? ("Connected: " + BtMgr::connectedName())
                                     : (BtMgr::isStarted() ? "Searching..." : "Off"));
            }
        }

        // Spin vinyl + LVGL timers
        UI::update();
        Display::update();

        vTaskDelay(pdMS_TO_TICKS(UI_REFRESH_MS));
    }
}

// ═══════════════════════════════════════════════════════════
// INPUT TASK (Core 1) — Buttons/encoder, touch, debug console → events
// ═══════════════════════════════════════════════════════════
static void handleMenuScreenCycle(bool forward) {
    // Menu screen order: SONG_LIST → PLAYLISTS → SETTINGS → BLUETOOTH → NOW_PLAYING
    static const Screen order[] = {
        Screen::SONG_LIST, Screen::PLAYLISTS, Screen::SETTINGS, Screen::BLUETOOTH, Screen::NOW_PLAYING
    };
    const int n = sizeof(order) / sizeof(order[0]);
    Screen cur = UI::activeScreen();
    int idx = 0;
    for (int i = 0; i < n; i++) {
        if (order[i] == cur) { idx = i; break; }
    }
    idx = (idx + (forward ? 1 : n - 1)) % n;
    UI::showScreen(order[idx]);
}

void inputTask(void *param) {
    Serial.println("[Task] Input task started on Core 1");

    for (;;) {
        Input::poll();
#if !TOUCH_ENABLED
        DebugConsole::poll();   // GPIO 1/3 are the UART here, not the touch bus
#endif

        while (Input::hasEvent()) {
            InputEvent evt = Input::getEvent();
            Screen screen = UI::activeScreen();
            bool onNowPlaying = (screen == Screen::NOW_PLAYING);

            // Touch-only events. In menus, taps and vertical drags belong to
            // LVGL (item clicks, list scrolling) — nothing to do here.
            if (evt == InputEvent::TOUCH_TAP || evt == InputEvent::DRAG_UP ||
                evt == InputEvent::DRAG_DOWN || evt == InputEvent::TOUCH_TAP_TOP) {
                if (!onNowPlaying) continue;
                switch (evt) {
                    case InputEvent::TOUCH_TAP:     evt = InputEvent::BTN_PLAY;   break;
                    case InputEvent::TOUCH_TAP_TOP: evt = InputEvent::MODE_CYCLE; break;
                    case InputEvent::DRAG_UP:       evt = InputEvent::ENC_CW;     break;
                    default:                        evt = InputEvent::ENC_CCW;    break;
                }
            }

            // Holding Next only means "play mode" where the mode is shown
            if (evt == InputEvent::BTN_NEXT_HOLD) {
                evt = onNowPlaying ? InputEvent::MODE_CYCLE : InputEvent::BTN_NEXT;
            }

            switch (evt) {
                case InputEvent::BTN_PLAY:
                    if (onNowPlaying) {
                        if (AudioMgr::isPlaying()) {
                            AudioMgr::pause();
                        } else if (AudioMgr::currentIndex() >= 0) {
                            AudioMgr::resume();
                        } else if (!songs.empty()) {
                            AudioMgr::play(0);
                        }
                    } else {
                        // Select focused item in menus
                        UI::sendKey(LV_KEY_ENTER);
                    }
                    break;

                case InputEvent::BTN_NEXT:
                    if (onNowPlaying) {
                        AudioMgr::next();
                    } else {
                        handleMenuScreenCycle(true);
                    }
                    break;

                case InputEvent::BTN_PREV:
                    if (onNowPlaying) {
                        AudioMgr::prev();
                    } else {
                        handleMenuScreenCycle(false);
                    }
                    break;

                case InputEvent::ENC_CW:
                    if (onNowPlaying) {
                        AudioMgr::setVolume(AudioMgr::getVolume() + 1);
                    } else {
                        UI::sendKey(LV_KEY_NEXT);
                    }
                    break;

                case InputEvent::ENC_CCW:
                    if (onNowPlaying) {
                        AudioMgr::setVolume(AudioMgr::getVolume() - 1);
                    } else {
                        UI::sendKey(LV_KEY_PREV);
                    }
                    break;

                case InputEvent::ENC_PRESS:
                    if (screen == Screen::SONG_LIST) {
                        UI::showScreen(Screen::NOW_PLAYING);
                    } else {
                        // Back to song list from Now Playing/Settings/Bluetooth
                        UI::showScreen(Screen::SONG_LIST);
                    }
                    break;

                case InputEvent::MODE_CYCLE:
                    AudioMgr::cyclePlayMode();
                    break;

                case InputEvent::TONE_TEST:
                    AudioMgr::toggleToneTest();
                    break;

                default:
                    break;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(INPUT_POLL_MS));
    }
}

// ═══════════════════════════════════════════════════════════
// ARDUINO ENTRY POINTS
// ═══════════════════════════════════════════════════════════

void setup() {
#ifdef PIN_FLASH_LED
    // The ESP32-CAM's white flash LED hangs off GPIO 4 through a transistor;
    // left floating it can glow. Hold it off.
    pinMode(PIN_FLASH_LED, OUTPUT);
    digitalWrite(PIN_FLASH_LED, LOW);
#endif

    // With touch, serial works until Input::init() (step 5) gives GPIO 1/3 to
    // the I2C bus — so every boot log below still prints in the normal build.
    Serial.begin(115200);
    delay(500);
    Serial.println("\n═══════════════════════════════════");
    Serial.println("  Pseudo Vinyl MP3 Player v2.0");
    Serial.println("  " BOARD_NAME);
    Serial.println("═══════════════════════════════════\n");

    Serial.printf("[Heap] boot start: free=%u largest=%u\n",
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());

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
    Serial.printf("[Heap] after display+UI: free=%u largest=%u\n",
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());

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
    Serial.printf("[Heap] before BT/audio: free=%u largest=%u\n",
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    BtMgr::init();
    AudioMgr::init();
    UI::setBtStatus(BtMgr::isStarted() ? "Searching..." : "Off");
    Serial.printf("[Heap] after BT/audio: free=%u largest=%u\n",
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());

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
    Serial.printf("[Heap] after storage mount: free=%u largest=%u\n",
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());

    // 5. Controls. LAST before the tasks on purpose: with touch it ends Serial
    //    and turns GPIO 1/3 into the I2C bus, so everything above gets logged.
    Input::init();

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

    Serial.printf("[Boot] Tasks launched, free heap=%u\n", ESP.getFreeHeap());

    // 7. setup() runs on the Arduino loopTask, which carries an 8KB stack.
    //    Everything lives in our own tasks, so delete it — loop() below
    //    never runs and the stack + TCB return to the heap.
    vTaskDelete(nullptr);
}

void loop() {
    // Never runs — the loopTask deletes itself at the end of setup()
}
