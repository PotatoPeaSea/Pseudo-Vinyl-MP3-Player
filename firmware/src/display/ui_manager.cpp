#include "ui_manager.h"
#include "../config.h"
#include "../audio/audio_manager.h"
#include "../audio/chime.h"
#include "../bluetooth/bt_manager.h"
#include "../input/input_manager.h"
#include "../power/battery.h"
#include "../settings/app_settings.h"
#include "../storage/library.h"
#include "../ui/gfx.h"
#include "../ui/ring_nav.h"
#include "../ui/ring_view.h"
#include <esp_heap_caps.h>
#include <math.h>

// ── Bluetooth rows ──────────────────────────────────────────
// Append-only, the chosen speaker first at boot: rows never move under the
// cursor while a scan is finding more devices.
static std::vector<String> btRows;
static String btTarget;                 // copy of BtMgr's, taken on this task
static String btConnecting;             // asked for, not connected yet
static uint32_t btConnectingSince = 0;
static bool btSwitching = false;        // still linked to the previous speaker
static bool btLinked = false;
#define BT_CONNECT_SHOW_MS  20000

static void addBtRow(const String &name) {
    if (!name.length() || btRows.size() > MAX_BT_DEVICES) return;
    for (const String &r : btRows) {
        if (r == name) return;
    }
    btRows.push_back(name);
}

static void pollBt(uint32_t now) {
    if (BtMgr::scanListChanged()) {
        for (const BtDevice &d : BtMgr::scanResults()) addBtRow(d.name);
    }
    const bool link = BtMgr::isConnected();
    if (!link) btSwitching = false;
    btLinked = link && !btSwitching;
    if (btConnecting.length() && (btLinked || now - btConnectingSince > BT_CONNECT_SHOW_MS)) {
        btConnecting = "";
        btSwitching = false;
    }
}

// ── What RingNav can ask of the player ──────────────────────

static void applySettings();

class PlayerHost : public RingHost, public RowSource {
public:
    bool speakerReady() override {
        return btLinked && (BtMgr::isStreaming() || !AudioMgr::isPlaying());
    }
    bool isPlaying() override { return AudioMgr::isPlaying(); }
    void playPause() override {
        if (AudioMgr::isPlaying()) AudioMgr::pause();
        else resumeMusic();
    }
    void pauseMusic() override { AudioMgr::pause(); }
    void resumeMusic() override {
        if (AudioMgr::currentIndex() >= 0) {
            AudioMgr::resume();
            return;
        }
        int pl = currentPlaylist();
        if (songCount(pl)) playSong(pl, 0);     // nothing chosen yet, or the list ran out
    }
    void skipTrack(int dir) override {
        if (dir > 0) AudioMgr::next();
        else AudioMgr::prev();
    }
    void stepVolume(int dir) override { AudioMgr::setVolume(AudioMgr::getVolume() + dir); }
    void volumeSettled() override { AudioMgr::saveVolume(); }
    void cyclePlayMode() override {
        AudioMgr::cyclePlayMode();
        Settings::get().playMode = (uint8_t)AudioMgr::getPlayMode();
        Settings::changed(millis());
    }

    int playlistCount() override { return Library::playlistCount(); }
    int songCount(int pl) override { return (int)Library::songs(pl).size(); }
    int currentPlaylist() override { return Library::indexOf(AudioMgr::currentList()); }
    int currentSong() override { return AudioMgr::currentIndex(); }
    void playSong(int pl, int i) override {
        if (i < songCount(pl)) AudioMgr::playFrom(&Library::songs(pl), i);
    }

    int btRowCount() override { return (int)btRows.size(); }
    int btCurrentRow() override {
        for (size_t i = 0; i < btRows.size(); i++) {
            if (btRows[i] == btTarget) return (int)i;
        }
        return 0;
    }
    void btPush(int i) override {
        const String &name = btRows[i];
        if (btLinked && name == btTarget) return;   // already there
        btSwitching = BtMgr::isConnected();
        btLinked = false;
        btConnecting = name;
        btConnectingSince = millis();
        btTarget = name;
        BtMgr::setTarget(name);     // BtMgr then finds and calls it by itself
    }

    bool chime(bool focusDone, bool thenPause) override {
        return AudioMgr::chime(focusDone ? Chime::FOCUS_DONE : Chime::BREAK_DONE, thenPause);
    }
    void configChanged() override { applySettings(); }

    // ── List rows ───────────────────────────────────────────
    const char *playlistName(int pl) override { return Library::playlistName(pl); }

    void row(UiScreen s, int pl, int i, Row &r) override {
        if (s == UiScreen::Playlists) {
            put(r.title, sizeof(r.title), Library::playlistName(i));
            snprintf(r.sub, sizeof(r.sub), "%d song%s", songCount(i), songCount(i) == 1 ? "" : "s");
            r.current = i == currentPlaylist();
        } else if (s == UiScreen::Songs) {
            const SongList &list = Library::songs(pl);
            if (i < 0 || i >= (int)list.size()) return;
            String title, artist;
            Library::describe(list[i], title, artist);
            put(r.title, sizeof(r.title), title.c_str());
            if (artist.length()) put(r.sub, sizeof(r.sub), artist.c_str());
            else if (pl == 0) put(r.sub, sizeof(r.sub), Library::folder(list[i]).c_str());
            r.current = pl == currentPlaylist() && i == currentSong();
        } else if (s == UiScreen::Bluetooth) {
            if (i < 0 || i >= (int)btRows.size()) return;
            const String &name = btRows[i];
            r.current = btLinked && name == btTarget;
            put(r.title, sizeof(r.title), name.c_str());
            put(r.sub, sizeof(r.sub), r.current ? "Connected" : name == btConnecting ? "Connecting\xE2\x80\xA6"
                                    : name == btTarget ? "Saved" : "Found nearby");
        } else if (s == UiScreen::Settings && (SettingsRow)i == SettingsRow::Battery) {
            put(r.title, sizeof(r.title), "Battery");
            const int mv = Battery::millivolts() + 5;
            if (!Battery::available()) put(r.sub, sizeof(r.sub), "not measured on this board");
            else if (Battery::charging()) snprintf(r.sub, sizeof(r.sub), "charging \xC2\xB7 %d.%02d V", mv / 1000, mv % 1000 / 10);
            else snprintf(r.sub, sizeof(r.sub), "%d%% \xC2\xB7 %d.%02d V", Battery::percent(), mv / 1000, mv % 1000 / 10);
        } else if (s == UiScreen::Settings) {
            put(r.title, sizeof(r.title), "About");
            snprintf(r.sub, sizeof(r.sub), "v2.0 \xC2\xB7 %d songs", songCount(0));
        }
    }

private:
    static void put(char *out, size_t n, const char *in) { snprintf(out, n, "%s", in); }
};

static PlayerHost host;
static RingNav nav(host);
static RingView view;
static PlayerView pv;

// Settings as RingNav has them → NVS
static void applySettings() {
    const UiConfig &c = nav.config();
    AppSettings &a = Settings::get();
    a.focusMin = c.timer.focusMin;
    a.shortMin = c.timer.shortMin;
    a.longMin = c.timer.longMin;
    a.longEvery = c.timer.every;
    a.pauseInBreaks = c.pauseInBreaks;
    a.chime = c.chime;
    a.focusPlaylist = c.focusPlaylist > 0 ? Library::playlistName(c.focusPlaylist) : "";
    Settings::changed(millis());
}

// ── Cover art ───────────────────────────────────────────────

static uint16_t *texCover = nullptr, *texPlain = nullptr;
static const char *shownPath = nullptr;     // paths are unique per song, see Library
static uint32_t songChangedAt = 0;
static bool artPending = false;
static String songTitle, songArtist;
// Skipping through several songs should not read a cover for each one
#define ART_SETTLE_MS   150

static uint16_t *newTexture() {
    return (uint16_t *)heap_caps_malloc(gfx::TEX_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static bool loadCover(const SongInfo &song) {
    if (!song.hasArt || !texCover) return false;
    size_t bytes = 0;
    uint8_t *raw = Storage::loadArtFile(song.filepath, bytes);
    if (!raw) return false;
    // Covers are square RGB565 without a header: the side follows from the size
    const int side = (int)(sqrtf(bytes / 2.0f) + 0.5f);
    const bool ok = side > 1 && side <= ART_MAX_SIDE && (size_t)side * side * 2 == bytes;
    if (ok) gfx::buildTexture(texCover, (const lv_color_t *)raw, side);
    else Serial.printf("[UI] Bad art file size %u for %s\n", (unsigned)bytes, song.filepath);
    free(raw);
    return ok;
}

static void followSong(uint32_t now) {
    const SongInfo *song = AudioMgr::currentSong();
    const char *path = song ? song->filepath : nullptr;
    if (path != shownPath) {
        shownPath = path;
        songChangedAt = now;
        artPending = true;
        songTitle = songArtist = "";
        if (song) {
            Library::describe(*song, songTitle, songArtist);
            if (!songArtist.length()) songArtist = Library::folder(*song);
        }
    }
    if (artPending && now - songChangedAt >= ART_SETTLE_MS) {
        artPending = false;
        pv.texture = song && loadCover(*song) ? texCover : texPlain;
        pv.textureVersion++;
    }
}

// ── Serial console ──────────────────────────────────────────

static char conWord[12], conArg[16];
static volatile bool conReady = false;

bool UI::console(const char *word, const char *arg) {
    if (conReady) return false;
    strlcpy(conWord, word, sizeof(conWord));
    strlcpy(conArg, arg ? arg : "", sizeof(conArg));
    conReady = true;
    return true;
}

static const char *const SCREEN_NAMES[] = {
    "record", "ring", "timer", "playlists", "songs", "bluetooth", "settings", "timerset",
};

static void printState() {
    static const char *const PHASES[] = {"focus", "short break", "long break"};
    const Pomodoro &t = nav.timer();
    Serial.printf("[UI] screen=%s%s row=%d/%d | timer: %s %s %u s left, %d/%d done\n",
                  SCREEN_NAMES[(int)nav.screen()],
                  nav.alert() != RingNav::AlertKind::None ? " (alert on top)" : "",
                  nav.rowCount() ? nav.cursor() + 1 : 0, nav.rowCount(),
                  !t.active() ? "idle" : t.waiting() ? "waiting" : t.running() ? "running" : "paused",
                  PHASES[(int)t.phase()], (unsigned)t.remainingSec(), t.sessionsDone(), t.config().every);
    Serial.printf("[UI] playing=%d streaming=%d linked=%d song=%d of playlist %d, volume=%d mode=%d dropped shapes=%u\n",
                  AudioMgr::isPlaying(), BtMgr::isStreaming(), btLinked, AudioMgr::currentIndex(),
                  host.currentPlaylist(), AudioMgr::getVolume(), (int)AudioMgr::getPlayMode(), view.overflows());
}

static void runConsole(uint32_t now) {
    if (!conReady) return;
    if (!strcmp(conWord, "goto")) {
        bool found = false;
        for (int i = 0; i < 8; i++) {
            if (!strcmp(conArg, SCREEN_NAMES[i])) {
                nav.jump((UiScreen)i, now);
                found = true;
            }
        }
        if (!found) {
            Serial.print("[UI] goto needs one of:");
            for (const char *n : SCREEN_NAMES) Serial.printf(" %s", n);
            Serial.println();
        }
    } else if (!strcmp(conWord, "speed")) {
        int x = atoi(conArg);
        if (x < 1) x = 1;
        nav.timerForTest().setSpeed(x);
        Serial.printf("[UI] timer speed x%d\n", x);
    } else if (!strcmp(conWord, "endphase")) {
        nav.timerForTest().finishPhase();
    } else if (!strcmp(conWord, "chime")) {
        bool ok = AudioMgr::chime(!strcmp(conArg, "2") ? Chime::BREAK_DONE : Chime::FOCUS_DONE, false);
        Serial.println(ok ? "[UI] chime sent" : "[UI] no speaker is taking audio");
    } else if (!strcmp(conWord, "mode")) {
        host.cyclePlayMode();
    } else if (!strcmp(conWord, "tone")) {
        AudioMgr::toggleToneTest();
    } else if (!strcmp(conWord, "batt")) {
        if (conArg[0] && !Battery::calibrate(atoi(conArg)))
            Serial.println("[Batt] Not changed: give the cell voltage in mV, within 10% of the reading");
        Battery::print();
    } else if (!strcmp(conWord, "state")) {
        printState();
    }
    conReady = false;
}

// ── Public API ──────────────────────────────────────────────

void UI::init() {
    texCover = newTexture();
    texPlain = newTexture();
    if (texPlain) gfx::buildDefaultTexture(texPlain);
    else Serial.println("[UI] No PSRAM for the record: it will not be drawn");
    pv.texture = texPlain;
    view.init();
    view.draw(nav, pv, host, millis());
    Serial.println("[UI] Ready");
}

void UI::ready() {
    btTarget = BtMgr::getTarget();
    addBtRow(btTarget);

    const AppSettings &a = Settings::get();
    UiConfig c;
    c.timer.focusMin = a.focusMin;
    c.timer.shortMin = a.shortMin;
    c.timer.longMin = a.longMin;
    c.timer.every = a.longEvery;
    c.pauseInBreaks = a.pauseInBreaks;
    c.chime = a.chime;
    // Stored by name: the position changes with the card. A folder that is
    // missing today counts as "None".
    for (int i = 1; i < Library::playlistCount(); i++) {
        if (a.focusPlaylist == Library::playlistName(i)) c.focusPlaylist = i;
    }
    nav.setConfig(c);
}

void UI::update() {
    InputEvent evt;
    uint32_t at;
    while (Input::getEvent(evt, at)) {
        switch (evt) {
            case InputEvent::ENC_CW:   nav.input(UiInput::TurnRight, at); break;
            case InputEvent::ENC_CCW:  nav.input(UiInput::TurnLeft, at); break;
            case InputEvent::ENC_PUSH: nav.input(UiInput::Push, at); break;
            case InputEvent::ENC_HOLD: nav.input(UiInput::Hold, at); break;
            case InputEvent::BTN_NEXT: nav.input(UiInput::Next, at); break;
            case InputEvent::BTN_PREV: nav.input(UiInput::Prev, at); break;
            default: break;
        }
    }
    runConsole(millis());

    // Read after the inputs, so none of them is stamped later than `now`
    const uint32_t now = millis();

    static uint32_t lastBt = 0;
    if (now - lastBt >= 250) {
        lastBt = now;
        pollBt(now);
    }
    nav.tick(now);
    followSong(now);

    pv.connected = btLinked;
    pv.ready = host.speakerReady();
    pv.playing = AudioMgr::isPlaying();
    pv.hasSong = shownPath != nullptr;
    pv.title = songTitle.c_str();
    pv.artist = pv.hasSong ? songArtist.c_str() : host.songCount(0) ? "push: play" : "no songs on the card";
    pv.playlist = Library::playlistName(host.currentPlaylist());
    pv.pos = pv.hasSong ? AudioMgr::positionSec() : 0;
    pv.dur = pv.hasSong ? AudioMgr::durationSec() : 0;
    pv.volume = (AudioMgr::getVolume() * 100 + MAX_VOLUME / 2) / MAX_VOLUME;
    pv.playMode = (int)AudioMgr::getPlayMode();
    pv.speaker = btTarget.c_str();
    pv.hasBattery = Battery::available();
    pv.charging = Battery::charging();
    pv.battery = Battery::percent();

    // Turn the record only while audio is really going out and it is the thing
    // on screen; behind the ring it stands still and dark, which costs nothing
    if (pv.playing && BtMgr::isStreaming() && nav.screen() == UiScreen::Record &&
        nav.alert() == RingNav::AlertKind::None) {
        pv.angle10 = (pv.angle10 + VINYL_SPIN_SPEED_DEG * 10) % 3600;
    }
    view.draw(nav, pv, host, now);
    Settings::service(now);
}

bool UI::timerRunning() {
    return nav.timer().running();
}

UI::TimerState UI::saveTimer() {
    return nav.save();
}

void UI::restoreTimer(const TimerState &t) {
    nav.restore(t);
}
