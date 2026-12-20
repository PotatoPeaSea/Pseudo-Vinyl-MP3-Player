#include "ui_manager.h"
#include "../config.h"
#include "../audio/audio_manager.h"
#include "../storage/sd_manager.h"
#include "../bluetooth/bt_manager.h"
#include "../input/input_manager.h"
#include "../debug/heap_report.h"
#include <lvgl.h>
#include <Arduino.h>
#include <esp_heap_caps.h>

// ── Lazy screen lifecycle ───────────────────────────────────
//
// RAM is the scarcest resource on the WROOM-32, so only the ACTIVE screen's
// widget tree exists. Switching screens rebuilds the target from small
// persistent state (song library pointer, BT device list, status string)
// and deletes the outgoing tree — slower screen changes, but the idle cost
// of a screen is zero. Album art (up to ART_MAX_BYTES) is freed whenever
// Now Playing is left and re-read from SD on return.
//
// Switches requested from LVGL event callbacks or the input task are
// deferred via pendingScreen and applied at the top of UI::update() on the
// UI task — deleting a screen from inside one of its own event handlers
// (or from another task) would be use-after-free territory.

static Screen active_screen = Screen::SONG_LIST;
static volatile int pendingScreen = -1;
static lv_group_t *cur_grp = nullptr;       // focus group of the active screen

// ── Persistent UI state (survives screen rebuilds) ──────────
static const SongList *songLib = nullptr;  // owned by main.cpp
static const std::vector<PlaylistInfo> *playlistLib = nullptr;  // owned by main.cpp
static volatile int pendingPlaylistSelect = -1;          // index into playlistLib, set by click cb
static std::vector<BtDevice> btDevices;                 // capped at MAX_BT_DEVICES
static String btStatus = "Off";

// ── Input ───────────────────────────────────────────────────
// Virtual keypad: fed by the encoder (PCB v3) and the serial console.
static lv_indev_t *keypad_indev = nullptr;
// Pointer: the CST816S touch panel (taps + drag-scrolling in lists).
static lv_indev_t *touch_indev = nullptr;

#define KEYQ_SIZE 8
static volatile uint32_t keyQueue[KEYQ_SIZE];
static volatile uint8_t keyHead = 0, keyTail = 0;
static uint32_t curKey = 0;
static bool keyDown = false;

// ── Now Playing widgets (null unless that screen is active) ─
static lv_obj_t *np_title_label = nullptr;
static lv_obj_t *np_title_label_shadow = nullptr;   // dup label, dark+offset, behind np_title_label
static lv_obj_t *np_art_holder = nullptr;   // rotating circle (clips art)
static lv_obj_t *np_art_img = nullptr;      // album art image
static lv_obj_t *np_progress_arc = nullptr;
static lv_obj_t *np_time_label = nullptr;
static lv_obj_t *np_time_label_shadow = nullptr;    // dup label, dark+offset, behind np_time_label
static lv_obj_t *np_mode_label = nullptr;
static lv_obj_t *np_vol_label = nullptr;
static lv_obj_t *np_bt_label = nullptr;
static lv_obj_t *np_vol_arc = nullptr;      // volume bar, shown while the knob turns
static uint32_t np_vol_shown_ms = 0;
#define VOL_BAR_SHOW_MS 1500

// Change caches — lv_label_set_text reallocates the label buffer on every
// call, so the per-frame setters must early-return when nothing changed or
// they churn the heap at 60Hz.
static const SongInfo *np_last_song = nullptr;
static bool np_song_valid = false;
static uint32_t np_last_cur = UINT32_MAX, np_last_total = UINT32_MAX;
static int np_last_vol = -1;
static uint8_t np_last_mode = 0xFF;

// Album art image descriptor (loaded from .art file)
static lv_img_dsc_t art_dsc;
static uint8_t *art_data = nullptr;
static String art_path;                     // path art_data was loaded for
static int16_t vinyl_angle = 0;

// ── Song list widgets ───────────────────────────────────────
static lv_obj_t *sl_list = nullptr;

// ── Playlists widgets ────────────────────────────────────────
static lv_obj_t *pl_list = nullptr;

// ── Bluetooth widgets ───────────────────────────────────────
static lv_obj_t *bt_status_label = nullptr;
static lv_obj_t *bt_list = nullptr;

// ── Forward declarations ────────────────────────────────────
static lv_obj_t *createNowPlayingScreen();
static lv_obj_t *createSongListScreen();
static lv_obj_t *createPlaylistsScreen();
static lv_obj_t *createSettingsScreen();
static lv_obj_t *createBluetoothScreen();
static void songListClickCb(lv_event_t *e);

// ── Colors (warm vinyl palette) ─────────────────────────────
#define COL_BG          lv_color_hex(0x1a0f08)
#define COL_SURFACE     lv_color_hex(0x2c1a0e)
#define COL_ACCENT      lv_color_hex(0xd4a647)
#define COL_TEXT        lv_color_hex(0xf0e6d0)
#define COL_TEXT_DIM    lv_color_hex(0x8b6340)
#define COL_VINYL       lv_color_hex(0x1a1a1a)
// Drop-shadow copy behind Now Playing text: near-black, partly transparent,
// so the real label stays legible over unpredictable album art colors
// (LVGL 8 labels have no per-glyph shadow property — see docs/HANDOFF.md,
// "Drop shadow on the Now Playing title text").
#define COL_TEXT_SHADOW lv_color_hex(0x000000)

// ── Vinyl geometry (Now Playing) ─────────────────────────────
// Album art fills most of the round screen, with the vinyl record showing
// only as a thin ring at the edge and the progress arc just outside that,
// near the physical screen edge. Referenced by both loadArtFor's zoom calc
// and createNowPlayingScreen's layout, so it lives above both.
#define VINYL_ART_PX     ((DISPLAY_WIDTH * 85) / 100)  // ~85% of the screen
#define VINYL_RING_PX    (VINYL_ART_PX + 16)            // ~8px of vinyl showing per side
#define VINYL_ARC_PX     (DISPLAY_WIDTH - 4)            // progress ring, near the rim
#define VINYL_SPINDLE_PX 16

// ── Styles (initialized once; shared across screen rebuilds) ─
static lv_style_t style_bg;
static lv_style_t style_title;
static lv_style_t style_subtitle;
static lv_style_t style_list_btn;
static lv_style_t style_list_btn_focus;

static void initStyles() {
    // Background
    lv_style_init(&style_bg);
    lv_style_set_bg_color(&style_bg, COL_BG);
    lv_style_set_bg_opa(&style_bg, LV_OPA_COVER);
    lv_style_set_text_color(&style_bg, COL_TEXT);

    // Title text
    lv_style_init(&style_title);
    lv_style_set_text_color(&style_title, COL_TEXT);
    lv_style_set_text_font(&style_title, &lv_font_montserrat_16);

    // Subtitle text
    lv_style_init(&style_subtitle);
    lv_style_set_text_color(&style_subtitle, COL_TEXT_DIM);
    lv_style_set_text_font(&style_subtitle, &lv_font_montserrat_12);

    // List button
    lv_style_init(&style_list_btn);
    lv_style_set_bg_color(&style_list_btn, COL_SURFACE);
    lv_style_set_bg_opa(&style_list_btn, LV_OPA_COVER);
    lv_style_set_text_color(&style_list_btn, COL_TEXT);
    lv_style_set_border_width(&style_list_btn, 0);
    lv_style_set_pad_ver(&style_list_btn, 8);

    // Focused list button (encoder highlight)
    lv_style_init(&style_list_btn_focus);
    lv_style_set_bg_color(&style_list_btn_focus, COL_ACCENT);
    lv_style_set_text_color(&style_list_btn_focus, COL_BG);
}

// Style a list button and register it with a focus group
static void setupListBtn(lv_obj_t *btn, lv_group_t *grp) {
    lv_obj_add_style(btn, &style_list_btn, 0);
    lv_obj_add_style(btn, &style_list_btn_focus, LV_STATE_FOCUS_KEY);
    lv_obj_add_style(btn, &style_list_btn_focus, LV_STATE_FOCUSED);
    lv_obj_add_style(btn, &style_list_btn_focus, LV_STATE_PRESSED);   // touch feedback
    if (grp) lv_group_add_obj(grp, btn);
}

// ── Touch pointer indev ─────────────────────────────────────
// Reads the sample the input task last published (no I2C on this task).
// A touch that a gesture claimed (horizontal swipe, long press — see
// input_manager.h) is handed to lv_indev_wait_release() exactly once, while
// LVGL is still tracking it: LVGL then ends it with PRESS_LOST instead of
// CLICKED, so swiping across a list item never also opens it. Once only,
// because wait_release on an idle pointer would swallow the NEXT tap.
static void touchReadCb(lv_indev_drv_t *drv, lv_indev_data_t *data) {
    static uint16_t sawSeq = 0;      // last touch LVGL saw pressed
    static uint16_t waitedSeq = 0;   // last touch already handed to wait_release

    uint32_t s = Input::touchSample();
    bool pressed = s >> 31;
    uint16_t seq = (s >> 16) & 0x7FFF;
    data->point.x = (s >> 8) & 0xFF;
    data->point.y = s & 0xFF;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;

    if (pressed) sawSeq = seq;
    if (seq != 0 && seq == sawSeq && seq == Input::claimedSeq() && seq != waitedSeq) {
        waitedSeq = seq;
        if (touch_indev) lv_indev_wait_release(touch_indev);
    }
}

// ── Virtual keypad indev ────────────────────────────────────

static void keypadReadCb(lv_indev_drv_t *drv, lv_indev_data_t *data) {
    if (keyDown) {
        // Release the previously reported key
        data->key = curKey;
        data->state = LV_INDEV_STATE_RELEASED;
        keyDown = false;
    } else if (keyTail != keyHead) {
        curKey = keyQueue[keyTail];
        keyTail = (keyTail + 1) % KEYQ_SIZE;
        data->key = curKey;
        data->state = LV_INDEV_STATE_PRESSED;
        keyDown = true;
    } else {
        data->key = curKey;
        data->state = LV_INDEV_STATE_RELEASED;
    }
    data->continue_reading = keyDown || (keyTail != keyHead);
}

void UI::sendKey(uint32_t lvKey) {
    uint8_t next = (keyHead + 1) % KEYQ_SIZE;
    if (next != keyTail) {
        keyQueue[keyHead] = lvKey;
        keyHead = next;
    }
}

// ═══════════════════════════════════════════════════════════
// ALBUM ART
// ═══════════════════════════════════════════════════════════

static void showDefaultArt() {
    if (np_art_img) lv_obj_add_flag(np_art_img, LV_OBJ_FLAG_HIDDEN);
}

static void freeArt() {
    if (art_data) {
        lv_img_cache_invalidate_src(&art_dsc);
        free(art_data);
        art_data = nullptr;
    }
    art_path = "";
}

static void loadArtFor(const SongInfo *song) {
    if (art_path == song->filepath) return;   // already loaded
    art_path = song->filepath;

    if (!song->hasArt) {
        Serial.printf("[UI] hasArt=false for %s, showing default label\n", song->filepath);
        showDefaultArt();
        return;
    }

    size_t artSize = 0;
    uint8_t *newArt = Storage::loadArtFile(song->filepath, artSize);
    if (!newArt) {
        showDefaultArt();
        return;
    }

    // Art files are square RGB565 — side length from byte count
    uint32_t side = (uint32_t)sqrtf(artSize / 2.0f);
    if (side * side * 2 != artSize || side > ART_MAX_SIDE) {
        Serial.printf("[UI] Bad art file size %u for %s\n", (unsigned)artSize, song->filepath);
        free(newArt);
        showDefaultArt();
        return;
    }

    art_dsc.header.always_zero = 0;
    art_dsc.header.w = side;
    art_dsc.header.h = side;
    art_dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
    art_dsc.data_size = artSize;
    art_dsc.data = newArt;

    lv_img_cache_invalidate_src(&art_dsc);
    lv_img_set_src(np_art_img, &art_dsc);
    // Scale to fill the art holder
    lv_img_set_zoom(np_art_img, (256 * VINYL_ART_PX) / side);
    lv_obj_clear_flag(np_art_img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_center(np_art_img);

    // Free the previous buffer only after the new src is applied
    if (art_data) free(art_data);
    art_data = newArt;
    Serial.printf("[UI] Art shown for %s (%ux%u, %u bytes)\n",
                  song->filepath, (unsigned)side, (unsigned)side, (unsigned)artSize);
}

// ═══════════════════════════════════════════════════════════
// NOW PLAYING SCREEN
// ═══════════════════════════════════════════════════════════

// All centered (0,0): with the art this large there's no spare room to
// shift it off-center without clipping the top against the round display.
static lv_obj_t *createNowPlayingScreen() {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_add_style(scr, &style_bg, 0);

    // ── Vinyl record (circular background) ──────────────────
    // Outer vinyl circle
    lv_obj_t *vinyl_ring = lv_obj_create(scr);
    lv_obj_set_size(vinyl_ring, VINYL_RING_PX, VINYL_RING_PX);
    lv_obj_align(vinyl_ring, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_radius(vinyl_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(vinyl_ring, COL_VINYL, 0);
    lv_obj_set_style_bg_opa(vinyl_ring, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(vinyl_ring, COL_TEXT_DIM, 0);
    lv_obj_set_style_border_width(vinyl_ring, 2, 0);
    lv_obj_clear_flag(vinyl_ring, LV_OBJ_FLAG_SCROLLABLE);

    // Album art holder (center circle, rotates; clips the art square)
    np_art_holder = lv_obj_create(vinyl_ring);
    lv_obj_set_size(np_art_holder, VINYL_ART_PX, VINYL_ART_PX);
    lv_obj_align(np_art_holder, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_radius(np_art_holder, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(np_art_holder, COL_ACCENT, 0);
    lv_obj_set_style_bg_opa(np_art_holder, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(np_art_holder, 0, 0);
    lv_obj_set_style_pad_all(np_art_holder, 0, 0);
    lv_obj_set_style_clip_corner(np_art_holder, true, 0);
    lv_obj_clear_flag(np_art_holder, LV_OBJ_FLAG_SCROLLABLE);

    // Album art image (hidden until a song with art plays)
    np_art_img = lv_img_create(np_art_holder);
    lv_obj_center(np_art_img);
    lv_obj_add_flag(np_art_img, LV_OBJ_FLAG_HIDDEN);

    // Spindle hole
    lv_obj_t *spindle = lv_obj_create(np_art_holder);
    lv_obj_set_size(spindle, VINYL_SPINDLE_PX, VINYL_SPINDLE_PX);
    lv_obj_align(spindle, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_radius(spindle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(spindle, COL_VINYL, 0);
    lv_obj_set_style_bg_opa(spindle, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(spindle, 0, 0);

    // ── Progress arc (around the vinyl) ─────────────────────
    np_progress_arc = lv_arc_create(scr);
    lv_obj_set_size(np_progress_arc, VINYL_ARC_PX, VINYL_ARC_PX);
    lv_obj_align(np_progress_arc, LV_ALIGN_CENTER, 0, 0);
    lv_arc_set_rotation(np_progress_arc, 270);
    lv_arc_set_range(np_progress_arc, 0, 100);
    lv_arc_set_value(np_progress_arc, 0);
    lv_arc_set_bg_angles(np_progress_arc, 0, 360);
    lv_obj_set_style_arc_color(np_progress_arc, COL_SURFACE, LV_PART_MAIN);
    lv_obj_set_style_arc_color(np_progress_arc, COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(np_progress_arc, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(np_progress_arc, 4, LV_PART_INDICATOR);
    lv_obj_remove_style(np_progress_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(np_progress_arc, LV_OBJ_FLAG_CLICKABLE);

    // ── Text labels (below vinyl) ───────────────────────────
    // Shadow copies are created FIRST so they sit behind the real label in
    // z-order (LVGL draws children in creation order). Identical text/font/
    // width/alignment, offset 1px down-right, near-black at partial opacity
    // — the standard fake-glyph-shadow technique since LVGL 8 labels have no
    // native per-glyph shadow (see docs/HANDOFF.md).
    np_title_label_shadow = lv_label_create(scr);
    lv_obj_add_style(np_title_label_shadow, &style_title, 0);
    lv_obj_set_style_text_color(np_title_label_shadow, COL_TEXT_SHADOW, 0);
    lv_obj_set_style_text_opa(np_title_label_shadow, LV_OPA_60, 0);
    lv_label_set_text(np_title_label_shadow, "No Song");
    lv_label_set_long_mode(np_title_label_shadow, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(np_title_label_shadow, 200);
    lv_obj_align(np_title_label_shadow, LV_ALIGN_BOTTOM_MID, 1, -39);
    lv_obj_set_style_text_align(np_title_label_shadow, LV_TEXT_ALIGN_CENTER, 0);

    np_title_label = lv_label_create(scr);
    lv_obj_add_style(np_title_label, &style_title, 0);
    lv_label_set_text(np_title_label, "No Song");
    lv_label_set_long_mode(np_title_label, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(np_title_label, 200);
    lv_obj_align(np_title_label, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_set_style_text_align(np_title_label, LV_TEXT_ALIGN_CENTER, 0);

    // Time label (+ shadow copy, same technique — lower risk than the title
    // since this one never scrolls, no drift to worry about)
    np_time_label_shadow = lv_label_create(scr);
    lv_obj_add_style(np_time_label_shadow, &style_subtitle, 0);
    lv_obj_set_style_text_color(np_time_label_shadow, COL_TEXT_SHADOW, 0);
    lv_obj_set_style_text_opa(np_time_label_shadow, LV_OPA_60, 0);
    lv_label_set_text(np_time_label_shadow, "0:00 / 0:00");
    lv_obj_align(np_time_label_shadow, LV_ALIGN_BOTTOM_MID, 1, -17);
    lv_obj_set_style_text_align(np_time_label_shadow, LV_TEXT_ALIGN_CENTER, 0);

    np_time_label = lv_label_create(scr);
    lv_obj_add_style(np_time_label, &style_subtitle, 0);
    lv_label_set_text(np_time_label, "0:00 / 0:00");
    lv_obj_align(np_time_label, LV_ALIGN_BOTTOM_MID, 0, -18);
    lv_obj_set_style_text_align(np_time_label, LV_TEXT_ALIGN_CENTER, 0);

    // Play mode indicator (top-left)
    np_mode_label = lv_label_create(scr);
    lv_obj_add_style(np_mode_label, &style_subtitle, 0);
    lv_label_set_text(np_mode_label, LV_SYMBOL_LOOP);
    lv_obj_align(np_mode_label, LV_ALIGN_TOP_MID, -32, 24);   // corners are off a round screen

    // Volume bar: a curve up the right edge with the number beside it. Both
    // stay hidden until the volume changes (UI::setVolume / UI::update).
    np_vol_arc = lv_arc_create(scr);
    lv_obj_set_size(np_vol_arc, DISPLAY_WIDTH - 20, DISPLAY_WIDTH - 20);
    lv_obj_align(np_vol_arc, LV_ALIGN_CENTER, 0, 0);
    lv_arc_set_rotation(np_vol_arc, 0);
    lv_arc_set_bg_angles(np_vol_arc, 315, 45);          // 0 = 3 o'clock, clockwise
    lv_arc_set_mode(np_vol_arc, LV_ARC_MODE_REVERSE);   // fills from the bottom up
    lv_arc_set_range(np_vol_arc, 0, MAX_VOLUME);
    lv_obj_set_style_arc_color(np_vol_arc, COL_SURFACE, LV_PART_MAIN);
    lv_obj_set_style_arc_color(np_vol_arc, COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(np_vol_arc, 12, LV_PART_MAIN);
    lv_obj_set_style_arc_width(np_vol_arc, 12, LV_PART_INDICATOR);
    lv_obj_remove_style(np_vol_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(np_vol_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(np_vol_arc, LV_OBJ_FLAG_HIDDEN);

    np_vol_label = lv_label_create(scr);
    lv_obj_add_style(np_vol_label, &style_subtitle, 0);
    lv_label_set_text(np_vol_label, LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_style_text_color(np_vol_label, COL_TEXT, 0);
    lv_obj_set_style_bg_color(np_vol_label, COL_BG, 0);
    lv_obj_set_style_bg_opa(np_vol_label, LV_OPA_70, 0);
    lv_obj_set_style_pad_all(np_vol_label, 4, 0);
    lv_obj_set_style_radius(np_vol_label, 6, 0);
    lv_obj_align(np_vol_label, LV_ALIGN_RIGHT_MID, -28, 0);
    lv_obj_add_flag(np_vol_label, LV_OBJ_FLAG_HIDDEN);

    // Bluetooth status (top-center)
    np_bt_label = lv_label_create(scr);
    lv_obj_add_style(np_bt_label, &style_subtitle, 0);
    lv_label_set_text(np_bt_label, BtMgr::isConnected() ? LV_SYMBOL_BLUETOOTH : "");
    lv_obj_align(np_bt_label, LV_ALIGN_TOP_MID, 0, 20);

    // Invalidate the change caches so the per-frame setters repopulate
    // the fresh widgets on the next UI tick
    np_song_valid = false;
    np_last_cur = np_last_total = UINT32_MAX;
    np_last_vol = -1;
    np_last_mode = 0xFF;

    return scr;
}

// ═══════════════════════════════════════════════════════════
// SONG LIST SCREEN
// ═══════════════════════════════════════════════════════════

static void songListClickCb(lv_event_t *e) {
    uint32_t idx = (uint32_t)(uintptr_t)lv_event_get_user_data(e);

    AudioMgr::play(idx);
    UI::showScreen(Screen::NOW_PLAYING);   // deferred — safe from this callback
}

static void populateSongList() {
    if (!sl_list) return;
    lv_obj_clean(sl_list);
    if (!songLib) return;

    // Guard against heap exhaustion. LVGL 8 does not check its own
    // allocations, so stop adding buttons before one could fail.
    //
    // LVGL allocates from PSRAM (lv_mem_psram.c), ~700 bytes per button,
    // and only spills into internal RAM if PSRAM is full. Internal RAM is
    // what Bluedroid and the ~50KB A2DP handshake block need, so the list
    // must never be what eats it:
    //  - PSRAM_FLOOR: stop while PSRAM still has room, so the list can never
    //    spill into internal RAM in the first place.
    //  - INTERNAL_FLOOR: if internal RAM is already this low for other
    //    reasons, stop too. This is the old 11KB floor (with BT media and
    //    the resident decoder, internal largest sat ~12-16KB on the WROOM)
    //    kept as a last-resort margin. Both checks use the largest free
    //    block, since one LVGL allocation needs one contiguous block.
    const size_t PSRAM_FLOOR = 64 * 1024;
    uint32_t t0 = millis();
    const size_t INTERNAL_FLOOR = 11000;
    size_t built = 0;
    for (size_t i = 0; i < songLib->size(); i++) {
        size_t psLargest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
        size_t inLargest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
        if (psLargest < PSRAM_FLOOR || inLargest < INTERNAL_FLOOR) {
            Serial.printf("[UI] Song list truncated at %u/%u (psram largest=%u, int largest=%u)\n",
                          (unsigned)i, (unsigned)songLib->size(),
                          (unsigned)psLargest, (unsigned)inLargest);
            break;
        }
        const SongInfo &song = (*songLib)[i];
        const char *icon = song.hasArt ? LV_SYMBOL_IMAGE : LV_SYMBOL_AUDIO;
        lv_obj_t *btn = lv_list_add_btn(sl_list, icon, Storage::songTitle(song).c_str());
        setupListBtn(btn, cur_grp);
        lv_obj_add_event_cb(btn, songListClickCb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        built++;
    }
    uint32_t ms = millis() - t0;
    Serial.printf("[UI] Built %u list buttons in %u ms\n", (unsigned)built, (unsigned)ms);
    HeapReport::print("after song list");
}

static lv_obj_t *createSongListScreen() {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_add_style(scr, &style_bg, 0);
    cur_grp = lv_group_create();

    // Header
    lv_obj_t *header = lv_label_create(scr);
    lv_obj_add_style(header, &style_title, 0);
    lv_label_set_text(header, LV_SYMBOL_AUDIO " Library");
    lv_obj_set_style_text_color(header, COL_ACCENT, 0);
    lv_obj_align(header, LV_ALIGN_TOP_MID, 0, 8);

    // Scrollable list
    sl_list = lv_list_create(scr);
    lv_obj_set_size(sl_list, 230, 200);
    lv_obj_align(sl_list, LV_ALIGN_CENTER, 0, 10);
    lv_obj_set_style_bg_color(sl_list, COL_BG, 0);
    lv_obj_set_style_bg_opa(sl_list, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sl_list, 0, 0);
    lv_obj_set_style_pad_row(sl_list, 2, 0);

    populateSongList();
    return scr;
}

// ═══════════════════════════════════════════════════════════
// PLAYLISTS SCREEN (top-level SD folders)
// ═══════════════════════════════════════════════════════════

static void playlistClickCb(lv_event_t *e) {
    uint32_t idx = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    // Just record the request — rescanning SD is too heavy for an LVGL
    // event callback (same reasoning as songListClickCb deferring the
    // actual play() to the audio task). main.cpp's uiTask loop picks this
    // up via pollPlaylistSelect() and does the rescan + screen switch.
    pendingPlaylistSelect = (int)idx;
}

static void populatePlaylistList() {
    if (!pl_list) return;
    lv_obj_clean(pl_list);
    if (!playlistLib) return;

    for (size_t i = 0; i < playlistLib->size(); i++) {
        const PlaylistInfo &pl = (*playlistLib)[i];
        const char *icon = (i == 0) ? LV_SYMBOL_AUDIO : LV_SYMBOL_DIRECTORY;
        lv_obj_t *btn = lv_list_add_btn(pl_list, icon, pl.name.c_str());
        setupListBtn(btn, cur_grp);
        lv_obj_add_event_cb(btn, playlistClickCb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    }
    if (playlistLib->empty()) {
        lv_obj_t *btn = lv_list_add_btn(pl_list, LV_SYMBOL_WARNING, "No playlists found");
        lv_obj_add_style(btn, &style_list_btn, 0);
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    }
}

static lv_obj_t *createPlaylistsScreen() {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_add_style(scr, &style_bg, 0);
    cur_grp = lv_group_create();

    // Header
    lv_obj_t *header = lv_label_create(scr);
    lv_obj_add_style(header, &style_title, 0);
    lv_label_set_text(header, LV_SYMBOL_DIRECTORY " Playlists");
    lv_obj_set_style_text_color(header, COL_ACCENT, 0);
    lv_obj_align(header, LV_ALIGN_TOP_MID, 0, 8);

    // Scrollable list — one entry per top-level SD folder, plus "All Songs"
    pl_list = lv_list_create(scr);
    lv_obj_set_size(pl_list, 230, 200);
    lv_obj_align(pl_list, LV_ALIGN_CENTER, 0, 10);
    lv_obj_set_style_bg_color(pl_list, COL_BG, 0);
    lv_obj_set_style_bg_opa(pl_list, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(pl_list, 0, 0);
    lv_obj_set_style_pad_row(pl_list, 2, 0);

    populatePlaylistList();
    return scr;
}

// ═══════════════════════════════════════════════════════════
// SETTINGS SCREEN
// ═══════════════════════════════════════════════════════════

static void btMenuCb(lv_event_t *e) {
    UI::showScreen(Screen::BLUETOOTH);
}

static void playlistsMenuCb(lv_event_t *e) {
    UI::showScreen(Screen::PLAYLISTS);
}

static lv_obj_t *createSettingsScreen() {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_add_style(scr, &style_bg, 0);
    cur_grp = lv_group_create();

    // Header
    lv_obj_t *header = lv_label_create(scr);
    lv_obj_add_style(header, &style_title, 0);
    lv_label_set_text(header, LV_SYMBOL_SETTINGS " Settings");
    lv_obj_set_style_text_color(header, COL_ACCENT, 0);
    lv_obj_align(header, LV_ALIGN_TOP_MID, 0, 8);

    // Settings list
    lv_obj_t *list = lv_list_create(scr);
    lv_obj_set_size(list, 230, 200);
    lv_obj_align(list, LV_ALIGN_CENTER, 0, 10);
    lv_obj_set_style_bg_color(list, COL_BG, 0);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(list, 0, 0);

    // Audio output — Bluetooth only (wired output removed)
    lv_obj_t *out_btn = lv_list_add_btn(list, LV_SYMBOL_VOLUME_MAX, "Output: Bluetooth");
    setupListBtn(out_btn, cur_grp);
    lv_obj_clear_flag(out_btn, LV_OBJ_FLAG_CLICKABLE);

    // Playlists menu
    lv_obj_t *pl_btn = lv_list_add_btn(list, LV_SYMBOL_DIRECTORY, "Playlists");
    setupListBtn(pl_btn, cur_grp);
    lv_obj_add_event_cb(pl_btn, playlistsMenuCb, LV_EVENT_CLICKED, nullptr);

    // Bluetooth device menu
    lv_obj_t *bt_btn = lv_list_add_btn(list, LV_SYMBOL_BLUETOOTH, "Bluetooth Devices");
    setupListBtn(bt_btn, cur_grp);
    lv_obj_add_event_cb(bt_btn, btMenuCb, LV_EVENT_CLICKED, nullptr);

    // About
    lv_obj_t *about_btn = lv_list_add_btn(list, LV_SYMBOL_HOME, "Pseudo Vinyl v2.0");
    setupListBtn(about_btn, cur_grp);

    return scr;
}

// ═══════════════════════════════════════════════════════════
// BLUETOOTH SCREEN
// ═══════════════════════════════════════════════════════════

static void btDeviceClickCb(lv_event_t *e) {
    uint32_t idx = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    if (idx < btDevices.size()) {
        BtMgr::setTarget(btDevices[idx].name);
        UI::setBtStatus("Connecting: " + btDevices[idx].name);
    }
}

static void populateBtList() {
    if (!bt_list) return;
    lv_obj_clean(bt_list);

    for (size_t i = 0; i < btDevices.size(); i++) {
        lv_obj_t *btn = lv_list_add_btn(bt_list, LV_SYMBOL_BLUETOOTH, btDevices[i].name.c_str());
        setupListBtn(btn, cur_grp);
        lv_obj_add_event_cb(btn, btDeviceClickCb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
    }
    if (btDevices.empty()) {
        lv_obj_t *btn = lv_list_add_btn(bt_list, LV_SYMBOL_REFRESH, "Searching...");
        lv_obj_add_style(btn, &style_list_btn, 0);
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    }
}

static lv_obj_t *createBluetoothScreen() {
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_add_style(scr, &style_bg, 0);
    cur_grp = lv_group_create();

    // Header
    lv_obj_t *header = lv_label_create(scr);
    lv_obj_add_style(header, &style_title, 0);
    lv_label_set_text(header, LV_SYMBOL_BLUETOOTH " Bluetooth");
    lv_obj_set_style_text_color(header, COL_ACCENT, 0);
    lv_obj_align(header, LV_ALIGN_TOP_MID, 0, 8);

    // Status line
    bt_status_label = lv_label_create(scr);
    lv_obj_add_style(bt_status_label, &style_subtitle, 0);
    lv_label_set_text(bt_status_label, btStatus.c_str());
    lv_label_set_long_mode(bt_status_label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(bt_status_label, 200);
    lv_obj_set_style_text_align(bt_status_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(bt_status_label, LV_ALIGN_TOP_MID, 0, 32);

    // Discovered device list
    bt_list = lv_list_create(scr);
    lv_obj_set_size(bt_list, 230, 180);
    lv_obj_align(bt_list, LV_ALIGN_BOTTOM_MID, 0, -8);
    lv_obj_set_style_bg_color(bt_list, COL_BG, 0);
    lv_obj_set_style_bg_opa(bt_list, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bt_list, 0, 0);
    lv_obj_set_style_pad_row(bt_list, 2, 0);

    populateBtList();
    return scr;
}

// ═══════════════════════════════════════════════════════════
// SCREEN LIFECYCLE
// ═══════════════════════════════════════════════════════════

// Null out all widget references and free per-screen data. The objects
// themselves die with the outgoing screen's lv_obj_del.
static void clearWidgetRefs() {
    np_title_label = np_title_label_shadow = nullptr;
    np_art_holder = np_art_img = np_progress_arc = nullptr;
    np_time_label = np_time_label_shadow = nullptr;
    np_mode_label = np_vol_label = np_bt_label = nullptr;
    np_vol_arc = nullptr;
    sl_list = nullptr;
    pl_list = nullptr;
    bt_status_label = nullptr;
    bt_list = nullptr;
    freeArt();   // reclaim up to ART_MAX_BYTES while off the Now Playing screen
}

// Delete the old tree + focus group, then build and load the target screen.
// Must run on the UI task, outside any LVGL event callback.
//
// Delete-BEFORE-build matters: peak heap is max(old, new) instead of their
// sum. Building first once crashed the device — the 15-button song list plus
// a fresh Now Playing tree plus the just-started MP3 decoder ran the heap to
// zero, and LVGL's unchecked lv_mem_realloc in lv_obj_class_create_obj turned
// that into a NULL write. LVGL can't have its active screen deleted under it,
// so a bare placeholder screen (~150B) bridges the gap (one blank frame).
static void doShowScreen(Screen screen) {
    lv_obj_t *old = lv_scr_act();
    lv_group_t *oldGrp = cur_grp;

    clearWidgetRefs();
    cur_grp = nullptr;

    lv_obj_t *placeholder = lv_obj_create(NULL);
    lv_obj_add_style(placeholder, &style_bg, 0);
    if (keypad_indev) {
        lv_indev_reset(keypad_indev, nullptr);   // drop refs into the old tree
        lv_indev_set_group(keypad_indev, nullptr);
    }
    if (touch_indev) lv_indev_reset(touch_indev, nullptr);   // same, for touch
    lv_scr_load(placeholder);
    if (old && old != placeholder) lv_obj_del(old);
    if (oldGrp) lv_group_del(oldGrp);

    lv_obj_t *scr = nullptr;
    switch (screen) {
        case Screen::NOW_PLAYING: scr = createNowPlayingScreen(); break;
        case Screen::SONG_LIST:   scr = createSongListScreen();   break;
        case Screen::PLAYLISTS:   scr = createPlaylistsScreen();  break;
        case Screen::SETTINGS:    scr = createSettingsScreen();   break;
        case Screen::BLUETOOTH:   scr = createBluetoothScreen();  break;
    }

    active_screen = screen;
    if (keypad_indev) lv_indev_set_group(keypad_indev, cur_grp);
    lv_scr_load(scr);   // no fade — both trees would have to coexist longer
    lv_obj_del(placeholder);

    Serial.printf("[UI] Screen %d shown (free=%u largest=%u)\n",
                  (int)screen, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

// ═══════════════════════════════════════════════════════════
// PUBLIC API
// ═══════════════════════════════════════════════════════════

void UI::init() {
    initStyles();

    // Virtual keypad driven by the encoder (PCB v3) and the serial console
    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_KEYPAD;
    indev_drv.read_cb = keypadReadCb;
    keypad_indev = lv_indev_drv_register(&indev_drv);

#if TOUCH_ENABLED
    // Touch panel as an LVGL pointer (static driver: ~60 bytes, no heap)
    static lv_indev_drv_t touch_drv;
    lv_indev_drv_init(&touch_drv);
    touch_drv.type = LV_INDEV_TYPE_POINTER;
    touch_drv.read_cb = touchReadCb;
    touch_indev = lv_indev_drv_register(&touch_drv);
#endif

    // Start on song list (init runs before the tasks — direct build is safe)
    doShowScreen(Screen::SONG_LIST);
    Serial.println("[UI] Ready (lazy screens — only the active one is built)");
}

void UI::showScreen(Screen screen) {
    // Route input against the new screen immediately; the rebuild happens
    // on the UI task at the next UI::update() (see pendingScreen note above)
    active_screen = screen;
    pendingScreen = (int)screen;
}

Screen UI::activeScreen() {
    return active_screen;
}

void UI::update() {
    // Apply a deferred screen switch (requested from input task or an LVGL
    // event callback) now that we're safely outside lv_timer_handler
    if (pendingScreen >= 0) {
        Screen s = (Screen)pendingScreen;
        pendingScreen = -1;
        doShowScreen(s);
    }

    if (np_vol_arc && !lv_obj_has_flag(np_vol_arc, LV_OBJ_FLAG_HIDDEN) &&
        millis() - np_vol_shown_ms > VOL_BAR_SHOW_MS) {
        lv_obj_add_flag(np_vol_arc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(np_vol_label, LV_OBJ_FLAG_HIDDEN);
    }

    // Spin the vinyl if playing. np_art_holder is a plain lv_obj (rect
    // draw only) used just to clip the art to a circle — LVGL 8 ignores
    // transform_angle/zoom on rectangle backgrounds, and a parent's
    // transform never propagates to its children, so the rotation must be
    // applied directly to np_art_img (an lv_img, the one widget type that
    // actually rotates its drawn content). Pivot re-centers automatically
    // to the source image's own w/2,h/2 every time lv_img_set_src runs.
    // Only spin while audio is really going out: with no speaker the song is
    // held, and a spinning record made it look like it was playing.
    if (AudioMgr::isPlaying() && BtMgr::isStreaming() && np_art_img) {
        vinyl_angle = (vinyl_angle + VINYL_SPIN_SPEED_DEG) % 360;
        lv_img_set_angle(np_art_img, vinyl_angle * 10);
    }
}

void UI::setSongList(const SongList *songs) {
    songLib = songs;
    if (sl_list) populateSongList();   // song-list screen currently shown
}

void UI::setPlaylists(const std::vector<PlaylistInfo> *playlists) {
    playlistLib = playlists;
    if (pl_list) populatePlaylistList();   // playlists screen currently shown
}

int UI::pollPlaylistSelect() {
    int idx = pendingPlaylistSelect;
    pendingPlaylistSelect = -1;
    return idx;
}

void UI::setNowPlaying(const SongInfo *song, bool playing) {
    if (!np_title_label) return;
    if (np_song_valid && song == np_last_song) return;   // no 60Hz label churn
    np_song_valid = true;
    np_last_song = song;

    if (song) {
        String title = Storage::songTitle(*song);
        lv_label_set_text(np_title_label, title.c_str());
        if (np_title_label_shadow) lv_label_set_text(np_title_label_shadow, title.c_str());
        loadArtFor(song);
    } else {
        lv_label_set_text(np_title_label, "No Song");
        if (np_title_label_shadow) lv_label_set_text(np_title_label_shadow, "No Song");
        art_path = "";
        showDefaultArt();
    }
}

void UI::setProgress(uint32_t currentSec, uint32_t totalSec) {
    if (!np_progress_arc || !np_time_label) return;
    static bool waitingShown = false;
    if (AudioMgr::isPlaying() && !BtMgr::isStreaming()) {
        if (!waitingShown || np_last_cur != UINT32_MAX - 1) {
            waitingShown = true;
            np_last_cur = UINT32_MAX - 1;   // forces a redraw once audio starts
            lv_label_set_text(np_time_label, "Waiting for speaker");
            if (np_time_label_shadow) lv_label_set_text(np_time_label_shadow, "Waiting for speaker");
        }
        return;
    }
    waitingShown = false;
    if (currentSec == np_last_cur && totalSec == np_last_total) return;
    np_last_cur = currentSec;
    np_last_total = totalSec;

    int pct = (totalSec > 0) ? (currentSec * 100 / totalSec) : 0;
    lv_arc_set_value(np_progress_arc, pct);

    char buf[32];
    snprintf(buf, sizeof(buf), "%lu:%02lu / %lu:%02lu",
        currentSec / 60, currentSec % 60,
        totalSec / 60, totalSec % 60);
    lv_label_set_text(np_time_label, buf);
    if (np_time_label_shadow) lv_label_set_text(np_time_label_shadow, buf);
}

void UI::setVolume(int vol, int maxVol) {
    if (!np_vol_label) return;
    if (vol == np_last_vol) return;
    bool changed = (np_last_vol >= 0);   // -1 = screen just built, not a knob turn
    np_last_vol = vol;
    if (np_vol_arc) {
        lv_arc_set_value(np_vol_arc, vol);
        if (changed) {
            np_vol_shown_ms = millis();
            lv_obj_clear_flag(np_vol_arc, LV_OBJ_FLAG_HIDDEN);
            lv_obj_clear_flag(np_vol_label, LV_OBJ_FLAG_HIDDEN);
        }
    }
    char buf[16];
    snprintf(buf, sizeof(buf), "%s %d", LV_SYMBOL_VOLUME_MAX, vol);
    lv_label_set_text(np_vol_label, buf);
}

void UI::setPlayModeIndicator(PlayMode mode) {
    if (!np_mode_label) return;
    if ((uint8_t)mode == np_last_mode) return;
    np_last_mode = (uint8_t)mode;
    switch (mode) {
        case PlayMode::NORMAL:     lv_label_set_text(np_mode_label, LV_SYMBOL_LOOP);       break;
        case PlayMode::SHUFFLE:    lv_label_set_text(np_mode_label, LV_SYMBOL_SHUFFLE);     break;
        case PlayMode::REPEAT_ALL: lv_label_set_text(np_mode_label, LV_SYMBOL_LOOP " All"); break;
        case PlayMode::REPEAT_ONE: lv_label_set_text(np_mode_label, LV_SYMBOL_LOOP " 1");   break;
    }
}

void UI::setBtStatus(const String &status) {
    btStatus = status;
    if (bt_status_label) {
        lv_label_set_text(bt_status_label, btStatus.c_str());
    }
    // Mirror connection state on the Now Playing icon
    if (np_bt_label) {
        lv_label_set_text(np_bt_label, BtMgr::isConnected() ? LV_SYMBOL_BLUETOOTH : "");
    }
}

void UI::setBtDevices(const std::vector<BtDevice> &devices) {
    btDevices = devices;   // small — capped at MAX_BT_DEVICES by BtMgr
    if (bt_list) populateBtList();
}
