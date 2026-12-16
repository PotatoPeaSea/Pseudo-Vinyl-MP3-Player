#pragma once
#include <Arduino.h>
#include "../storage/sd_manager.h"
#include "../audio/audio_manager.h"
#include "../bluetooth/bt_manager.h"

/**
 * UI Manager — LVGL screen navigation and updates
 *
 * Screens:
 *   - Now Playing (vinyl spin + track info)
 *   - Song List (scrollable, encoder-navigable)
 *   - Settings (output toggle)
 *   - Bluetooth (device scan/pick)
 *
 * Only the ACTIVE screen's widget tree exists in RAM — screens are built
 * on show and deleted on switch (slower screen changes, minimal idle
 * footprint). showScreen() is safe from any task/callback: the actual
 * rebuild is deferred to the next UI::update() on the UI task.
 *
 * Navigation: a virtual LVGL keypad takes LV_KEY_NEXT/PREV/ENTER via
 * sendKey(), from the encoder on PCB v3 and from the serial console. On the
 * ESP32-CAM the CST816S touch panel is an LVGL pointer indev as well (tap
 * items, drag lists — see input_manager.h for how gestures claim touches).
 */

enum class Screen : uint8_t {
    NOW_PLAYING = 0,
    SONG_LIST,
    PLAYLISTS,
    SETTINGS,
    BLUETOOTH,
};

namespace UI {
    /// Init styles/input and build the initial screen (call after Display::init)
    void init();

    /// Request a screen switch (applied on the UI task at next update())
    void showScreen(Screen screen);

    /// Screen currently shown (kept in sync even for internal navigation)
    Screen activeScreen();

    /// Queue a key for the LVGL keypad indev (LV_KEY_NEXT/PREV/ENTER)
    void sendKey(uint32_t lvKey);

    /// Update dynamic content (vinyl spin, progress, etc.)
    /// Call every frame from the UI task
    void update();

    /// Song list source. NOT copied — the caller keeps ownership and the
    /// vector must outlive the UI (it's the app-lifetime library in main.cpp).
    void setSongList(const std::vector<SongInfo> *songs);

    /// Playlist list source (folders under the SD root). NOT copied — same
    /// ownership rule as setSongList.
    void setPlaylists(const std::vector<PlaylistInfo> *playlists);

    /// Returns the index of a playlist the user picked on the Playlists
    /// screen since the last call, or -1 if none. Scanning a folder's songs
    /// touches SD/heap, so the UI only records the request here; main.cpp
    /// does the actual rescan + AudioMgr::setPlaylist/UI::setSongList swap
    /// (same deferred pattern as pendingScreen).
    int pollPlaylistSelect();

    /// Now Playing: update with current song info
    void setNowPlaying(const SongInfo *song, bool playing);

    /// Now Playing: update progress
    void setProgress(uint32_t currentSec, uint32_t totalSec);

    /// Update volume indicator
    void setVolume(int vol, int maxVol);

    /// Update play mode indicator
    void setPlayModeIndicator(PlayMode mode);

    /// Bluetooth screen: status line + discovered device list
    void setBtStatus(const String &status);
    void setBtDevices(const std::vector<BtDevice> &devices);
}
