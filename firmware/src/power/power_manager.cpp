#include "power_manager.h"
#include "idle_policy.h"
#include "../config.h"
#include "../audio/audio_manager.h"
#include "../bluetooth/bt_manager.h"
#include "../display/display_manager.h"
#include "../display/ui_manager.h"
#include "../input/input_manager.h"
#include "../settings/app_settings.h"
#include "../storage/library.h"
#include "../storage/sd_manager.h"
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>

typedef IdlePolicy::Stage Stage;

#ifdef PIN_WAKE
static IdlePolicy policy(BLANK_AFTER_MS, DEEP_SLEEP_AFTER_MS);
#else
static IdlePolicy policy(BLANK_AFTER_MS, 0);
#endif
static volatile bool blank = false;
static volatile Stage requested = Stage::Awake;
static bool woke = false;

// ── What survives deep sleep ────────────────────────────────
// RTC memory is only kept through deep sleep; any other reset clears it.
// Songs are stored by path, because the card may be changed meanwhile.
struct Resume {
    char playlist[64];          // "" = nothing was chosen
    char song[300];             // "" = only the playlist
    AudioMgr::Position pos;
    UI::TimerState timer;
};
static RTC_DATA_ATTR Resume resume;

static void saveState() {
    memset(&resume, 0, sizeof(resume));
    resume.timer = UI::saveTimer();

    const int pl = Library::indexOf(AudioMgr::currentList());
    if (pl < 0) return;
    const char *name = Library::playlistName(pl);
    if (strlen(name) >= sizeof(resume.playlist)) return;
    strcpy(resume.playlist, name);

    const SongInfo *song = AudioMgr::currentSong();
    if (!song || strlen(song->filepath) >= sizeof(resume.song)) return;
    if (AudioMgr::getPosition(resume.pos)) strcpy(resume.song, song->filepath);
}

void Power::restore() {
    if (!woke) return;
    UI::restoreTimer(resume.timer);

    if (!resume.playlist[0]) return;
    for (int pl = 0; pl < Library::playlistCount(); pl++) {
        if (strcmp(Library::playlistName(pl), resume.playlist)) continue;
        const SongList &songs = Library::songs(pl);
        for (size_t i = 0; resume.song[0] && i < songs.size(); i++) {
            if (strcmp(songs[i].filepath, resume.song)) continue;
            AudioMgr::restore(&songs, (int)i, resume.pos);
            return;
        }
        AudioMgr::setPlaylist(&songs);
        return;
    }
}

// ── Deep sleep ──────────────────────────────────────────────

void Power::begin() {
#ifdef PIN_WAKE
    const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
    // TIMER: a control was used while going to sleep, see deepSleep()
    woke = cause == ESP_SLEEP_WAKEUP_EXT0 || cause == ESP_SLEEP_WAKEUP_TIMER;
    gpio_deep_sleep_hold_dis();
    rtc_gpio_deinit((gpio_num_t)PIN_WAKE);      // back to a normal GPIO
#endif
}

bool Power::wokeUp() {
    return woke;
}

#ifdef PIN_WAKE
static void deepSleep() {
    const uint32_t activity = Input::lastActivity();
    Serial.println("[Power] Going to deep sleep. Push the knob to wake.");

    saveState();
    AudioMgr::stop();                           // closes the file, on the audio task
    for (int i = 0; i < 50 && AudioMgr::isFileOpen(); i++) delay(10);
    AudioMgr::saveVolume();
    Settings::flush();

    BtMgr::shutdown();
    Storage::end();
    Display::powerDown();

    // Only the knob's push switch can wake it: ext0 watches a single pin, and
    // ext1 can't trigger on "any of these went low". Its pull-up is internal,
    // so the RTC IO block has to stay powered.
    const gpio_num_t pin = (gpio_num_t)PIN_WAKE;
    rtc_gpio_init(pin);
    rtc_gpio_set_direction(pin, RTC_GPIO_MODE_INPUT_ONLY);
    rtc_gpio_pulldown_dis(pin);
    rtc_gpio_pullup_en(pin);
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
    esp_sleep_enable_ext0_wakeup(pin, 0);

    // The shutdown takes a second or two. If a control was used meanwhile,
    // come straight back: sleeping for a moment keeps the saved state, which
    // a plain restart would lose.
    if (Input::lastActivity() != activity) esp_sleep_enable_timer_wakeup(1000);

    // Keep the display's lines where powerDown() put them. Its CS is tied
    // low, so it would take noise on floating lines as commands. Pins that
    // are inputs (GPIO 22/27 above all) stay inputs.
    gpio_deep_sleep_hold_en();
    Serial.flush();
    esp_deep_sleep_start();
}
#endif

// ── Public API ──────────────────────────────────────────────

bool Power::update() {
    const uint32_t now = millis();
    const uint32_t activity = Input::lastActivity();
    if (requested != Stage::Awake) {
        policy.force(requested, now, activity);
        requested = Stage::Awake;
    }
    // A song that waits for a speaker is not "busy": a speaker that is gone
    // for good must not keep the player on until the battery is empty
    const bool busy = AudioMgr::isSounding() || UI::timerRunning();

    switch (policy.update(now, activity, busy)) {
        case Stage::Awake:
            if (blank) {
                Display::wake();
                Input::discard();       // it woke the screen and does nothing else
                blank = false;
                Serial.println("[Power] Awake");
            }
            break;
        case Stage::Blank:
            if (!blank) {
                blank = true;
                AudioMgr::saveVolume(); // the UI's own delayed saves stop now
                Settings::flush();
                Display::sleep();
                Serial.println("[Power] Screen off");
            }
            break;
        case Stage::Off:
#ifdef PIN_WAKE
            deepSleep();
#endif
            break;
    }
    return !blank;
}

bool Power::isBlank() {
    return blank;
}

void Power::requestBlank() {
    requested = Stage::Blank;
}

void Power::requestOff() {
#ifdef PIN_WAKE
    requested = Stage::Off;
#else
    Serial.println("[Power] This board has no pin to wake from deep sleep");
#endif
}
