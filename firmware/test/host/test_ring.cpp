/* PC tests of the Ring UI. Built and run by run.sh; exits 1 on any failure. */
#include "host_player.h"
#include <Preferences.h>
#include "AudioTools.h"
#include "audio/audio_manager.h"
#include "audio/chime.h"
#include "display/ui_manager.h"
#include "settings/app_settings.h"
#include "power/battery_gauge.h"
#include "power/idle_policy.h"
#include "storage/library.h"
#include "timer/pomodoro.h"
#include "ui/fonts/fonts.h"
#include "ui/ring_nav.h"

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { checks++; const long x_ = (long)(a), y_ = (long)(b); \
    if (x_ != y_) { failures++; printf("FAIL line %d: %s is %ld, not %ld\n", __LINE__, #a, x_, y_); } } while (0)

static const uint32_t MIN = 60000;

// ── Timer ───────────────────────────────────────────────────

static void timerTests() {
    typedef Pomodoro::Event Ev;
    typedef Pomodoro::Phase Ph;
    // The whole cycle, started 10 minutes before millis() wraps
    {
        Pomodoro p;
        uint32_t t = 0u - 10 * MIN;
        p.start(t);
        uint32_t t0 = t;
        int focus = 0, brk = 0;
        for (int s = 1; s <= 4; s++) {
            Ev e;
            uint32_t a = t;
            while ((e = p.tick(t)) == Ev::None) t += 16;
            CHECK(e == Ev::FocusDone);
            CHECK(t - a >= 25 * MIN && t - a < 25 * MIN + 32);
            CHECK(p.phase() == (s == 4 ? Ph::LongBreak : Ph::ShortBreak));
            CHECK_EQ(p.sessionsDone(), s);
            focus++;
            a = t;
            while ((e = p.tick(t)) == Ev::None) t += 16;
            CHECK(e == Ev::BreakDone);
            CHECK(t - a >= (s == 4 ? 15 : 5) * MIN - 32 && t - a < (s == 4 ? 15 : 5) * MIN + 32);
            CHECK(p.waiting() && p.active() && p.phase() == Ph::Focus);
            CHECK_EQ(p.sessionsDone(), s == 4 ? 0 : s);
            brk++;
            t += 7 * MIN;                       // nobody is there: nothing is counted
            CHECK(p.tick(t) == Ev::None);
            CHECK_EQ(p.remainingMs(), 25 * MIN);
            p.startFocus(t);
            CHECK(p.running() && !p.waiting());
        }
        CHECK(t < t0);                          // it did wrap
        CHECK(focus == 4 && brk == 4);
    }
    // The caller stalls across the end of a phase: the extra time is kept
    {
        Pomodoro p;
        p.start(0);
        CHECK(p.tick(26 * MIN) == Ev::FocusDone);
        CHECK_EQ(p.remainingMs(), 4 * MIN);
        CHECK(p.tick(26 * MIN) == Ev::None);
        CHECK(p.tick(300 * MIN) == Ev::BreakDone);
        CHECK(p.waiting());
        CHECK_EQ(p.remainingMs(), 25 * MIN);
    }
    // Pause holds the time, across any length and the wrap
    {
        Pomodoro p;
        uint32_t t = 0u - 5 * MIN;
        p.start(t);
        t += 2 * MIN;
        p.togglePause(t);
        CHECK(!p.running() && p.active());
        CHECK(p.tick(t + 60 * MIN) == Ev::None);
        CHECK_EQ(p.remainingMs(), 23 * MIN);
        p.togglePause(t + 60 * MIN);
        CHECK(p.tick(t + 61 * MIN) == Ev::None);
        CHECK_EQ(p.remainingMs(), 22 * MIN);
        CHECK(p.tick(t + 61 * MIN - 50) == Ev::None);    // a slightly older clock
        CHECK_EQ(p.remainingMs(), 22 * MIN);
    }
    // Skip, end, and new lengths
    {
        Pomodoro p;
        p.start(0);
        p.skip(1000);
        CHECK(p.phase() == Ph::ShortBreak && p.running());
        CHECK_EQ(p.sessionsDone(), 1);
        p.skip(2000);
        CHECK(p.phase() == Ph::Focus && p.running());
        Pomodoro::Config c;
        c.focusMin = 50;
        p.setConfig(c);
        CHECK_EQ(p.remainingMs(), 25 * MIN);    // not under a running phase
        p.end();
        CHECK(!p.active());
        CHECK_EQ(p.remainingMs(), 50 * MIN);
        CHECK(p.tick(999 * MIN) == Ev::None);
        p.start(0);
        p.setSpeed(60);
        CHECK(p.tick(49000) == Ev::None);
        CHECK(p.tick(50000) == Ev::FocusDone);
    }
}

// ── Chime ───────────────────────────────────────────────────

// Biggest step between neighbouring samples that the notes themselves make:
// every note at full level, fundamental plus an octave at a third of it
static int noteStep(int level) { return (int)(level * 4 * (1 + 2.0 / 3) * 2 * PI * 1046.5 / 44100) + 8; }

static void chimeUnit(int music, int level, Chime::Kind kind, bool fade) {
    Chime c;
    c.start(kind, level);
    c.setFadeOut(fade);
    std::vector<int16_t> out;
    int16_t b[2 * 64];
    size_t frames = 0;
    while ((fade ? !c.holding() : c.engaged()) && frames < 44100 * 6) {
        for (auto &x : b) x = (int16_t)music;
        c.mix(b, 64);
        for (int i = 0; i < 64; i++) {
            CHECK(b[2 * i] == b[2 * i + 1]);
            out.push_back(b[2 * i]);
        }
        frames += 64;
    }
    CHECK(frames > 44100 * 3 / 2 && frames < 44100 * 3);
    int worst = abs(out[0] - music), clipped = 0;
    for (size_t i = 1; i < out.size(); i++) {
        worst = std::max(worst, abs(out[i] - out[i - 1]));
        clipped += out[i] == 32767 || out[i] == -32768;
    }
    CHECK(worst <= noteStep(level));
    if (abs(music) < 20000) CHECK(clipped == 0);
    CHECK(abs(out.back() - (fade ? 0 : music)) <= 1);
    // Music is down to 20 % (or gone) while the notes sound: look at the mean
    long long sum = 0;
    for (int i = 44100 / 2; i < 44100; i++) sum += out[i];
    CHECK(llabs(sum / 22050 - (fade ? 0 : music / 5)) < 150);
    printf("  chime %d over %6d at %5d%s: %.2f s, largest step %d (notes alone may make %d), %d clipped\n",
           kind, music, level, fade ? ", then pause" : "", frames / 44100.0, worst, noteStep(level), clipped);
}

static void chimeTests() {
    const int loudest = (int)(32767 * 0.30f);
    for (int kind = 0; kind < 2; kind++) {
        chimeUnit(0, loudest, (Chime::Kind)kind, false);
        chimeUnit(12000, loudest, (Chime::Kind)kind, false);
        chimeUnit(32767, loudest, (Chime::Kind)kind, false);
        chimeUnit(-32768, loudest, (Chime::Kind)kind, false);
        chimeUnit(12000, loudest, (Chime::Kind)kind, true);
    }
    // Far too loud on purpose: must clamp, never wrap round
    Chime c;
    c.start(Chime::BREAK_DONE, 32767);
    int16_t b[2] = {32767, 32767};
    int prev = 32767, worst = 0;
    while (c.engaged()) {
        b[0] = b[1] = 32767;
        c.mix(b, 1);
        worst = std::max(worst, abs(b[0] - prev));
        prev = b[0];
    }
    CHECK(worst < 32767);
    CHECK_EQ(prev, 32767);
}

// The two large sizes hold only the letters they need
static void fontTests() {
    const char *const big[] = {"Play mode", "Timer", "Bluetooth", "Settings", "Songs"};
    for (const char *t : big) {
        for (; *t; t++) {
            lv_font_glyph_dsc_t g;
            CHECK(lv_font_get_glyph_dsc(&font_serif_24, &g, *t, 0) && !g.is_placeholder);
        }
    }
    for (const char *t = "Focus0123456789:"; *t; t++) {
        lv_font_glyph_dsc_t g;
        CHECK(lv_font_get_glyph_dsc(&font_serif_48, &g, *t, 0) && !g.is_placeholder);
    }
}

// ── The whole player ────────────────────────────────────────

static std::string shots;

static void shot(const char *name) {
    Host::savePpm((shots + "/" + name + ".ppm").c_str());
    if (!Host::screenIsConsistent()) {
        failures++;
        printf("FAIL: leftovers on screen at %s\n", name);
    }
    checks++;
}

#define TURN    Host::press(InputEvent::ENC_CW)
#define BACK    Host::press(InputEvent::ENC_CCW)
#define PUSH    Host::press(InputEvent::ENC_PUSH)
#define HOLD    Host::press(InputEvent::ENC_HOLD)
#define NEXT    Host::press(InputEvent::BTN_NEXT)
#define PREV    Host::press(InputEvent::BTN_PREV)

static int track() { return AudioMgr::currentIndex(); }
static int list() { return Library::indexOf(AudioMgr::currentList()); }
static const char *path() { return AudioMgr::currentSong() ? AudioMgr::currentSong()->filepath : ""; }

static int peakOf(size_t from, size_t to) {
    int p = 0;
    for (size_t i = from; i < to && i < Host::pcm.size(); i++) p = std::max(p, abs((int)Host::pcm[i]));
    return p;
}

static bool sameScreen(const std::vector<lv_color_t> &a) {
    return memcmp(a.data(), Host::fb, sizeof(Host::fb)) == 0;
}
static std::vector<lv_color_t> grab() { return std::vector<lv_color_t>(Host::fb, Host::fb + 240 * 240); }

// Phase end seen by the speaker: returns the PCM of the next `ms`
static void listen(uint32_t ms) {
    Host::pcm.clear();
    Host::run(ms);
}

static void playerTests(const char *art) {
    if (art) Host::artFile = art;
    const char *late[] = {"Rooftop Static", "Blue Hour Bus", "Paper Lanterns", "Slow Elevator", "Night Swim"};
    for (int i = 0; i < 5; i++) Host::card.push_back("/Late Night Beats/0" + std::to_string(i + 1) + " - " + late[i] + ".mp3");
    const char *study[] = {"Window Seat", "Second Coffee", "The Long Footnote About Quiet Libraries in Winter", "Margin Notes"};
    for (int i = 0; i < 4; i++) Host::card.push_back("/Study/0" + std::to_string(i + 1) + " - " + study[i] + ".mp3");
    for (int i = 1; i <= 620; i++) {
        char n[64];
        snprintf(n, sizeof(n), "/Big Folder/Some Band - Take %03d.mp3", i);
        Host::card.push_back(n);
    }
    Host::card.push_back("/Caf\xC3\xA9 del Mar/Beyonc\xC3\xA9 - D\xC3\xA9j\xC3\xA0 Vu \xE2\x80\x94 \xC3\x9C" "ber Alles.mp3");

    // Wraps 40 s after boot: everything after that runs on a wrapped clock
    Host::setClock(0u - 40000);
    Host::boot();
    CHECK_EQ(Library::playlistCount(), 5);      // the empty folder is not listed
    CHECK_EQ(Library::songs(0).size(), 630);
    CHECK_EQ(Host::scans, 1);
    const int LATE = 3, STUDY = 4;
    CHECK(!strcmp(Library::playlistName(LATE), "Late Night Beats"));
    CHECK(!strcmp(Library::playlistName(STUDY), "Study"));

    // Nothing loaded: push plays. Then volume.
    CHECK_EQ(track(), -1);
    shot("x-nothing");
    fontTests();
    PUSH;
    CHECK(AudioMgr::isPlaying());
    CHECK_EQ(track(), 0);
    AudioMgr::playFrom(&Library::songs(LATE), 1);
    Host::run(50000);                           // across the wrap
    CHECK(millis() < 0x10000000u);
    CHECK(AudioMgr::positionSec() >= 49 && AudioMgr::positionSec() <= 50);
    CHECK(AudioMgr::durationSec() >= 127 && AudioMgr::durationSec() <= 133);
    shot("home");
    int v = AudioMgr::getVolume();
    const int nvsBefore = nvs.writes;
    TURN; TURN;
    CHECK_EQ(AudioMgr::getVolume(), v + 2);
    shot("volume");
    CHECK_EQ(nvs.writes, nvsBefore);            // not per click
    Host::run(1700);
    CHECK_EQ(nvs.writes, nvsBefore + 1);        // once, after the ring closed
    BACK; BACK;
    Host::run(1700);
    for (int i = 0; i < 3; i++) TURN;
    AudioMgr::setVolume(v);
    Host::run(1700);

    // Shuffle in two actions
    HOLD;
    shot("ring");
    PUSH;
    CHECK(AudioMgr::getPlayMode() == PlayMode::SHUFFLE);
    PUSH; PUSH; PUSH;
    CHECK(AudioMgr::getPlayMode() == PlayMode::NORMAL);
    TURN;
    shot("ring-timer");
    HOLD;                                       // back on the record

    // A song from another playlist in 7: hold, turn, push, turn, push, turn, push.
    // Music and position carry on until the pick.
    const char *before = path();
    const uint32_t pos = AudioMgr::positionSec();
    HOLD; BACK; PUSH;
    shot("playlists");
    TURN; PUSH;
    Host::run(3000);
    shot("songs");
    TURN;
    CHECK(AudioMgr::isPlaying() && path() == before);
    CHECK(AudioMgr::positionSec() >= pos + 3 && list() == LATE);
    CHECK_EQ(Host::scans, 1);
    PUSH;
    CHECK(list() == STUDY && track() == 1 && AudioMgr::isPlaying());
    CHECK(!strcmp(path(), "/Study/02 - Second Coffee.mp3"));
    Host::run(300);
    shot("x-second-coffee");

    // Next/Prev change the track on every screen and leave the screen alone
    HOLD; BACK; PUSH;
    auto pic = grab();
    NEXT;
    CHECK(track() == 2);
    PREV;                                       // under 3 s in: the one before
    CHECK(track() == 1);
    CHECK(sameScreen(pic));
    NEXT;
    Host::run(5000);
    PREV;                                       // further in: from its start
    CHECK(track() == 2 && AudioMgr::positionSec() <= 1);
    TURN; PUSH;                                 // Study is under the cursor: no row below it
    shot("songs-long");
    HOLD; HOLD; HOLD;
    Host::run(2000 + 33 * 20);
    shot("x-scrolling-title");

    // 620 songs: slow steps one, fast steps five, stops at the end
    HOLD; BACK; PUSH;
    for (int i = 0; i < 6; i++) BACK;
    TURN; PUSH;
    shot("x-big");
    for (int i = 0; i < 400; i++) {
        Input::inject(InputEvent::ENC_CW);
        Host::run(32);
    }
    Host::run(200);
    shot("x-big-end");
    PUSH;
    CHECK(list() == 1);
    CHECK_EQ(track(), 619);
    NEXT;
    CHECK_EQ(track(), 0);                       // Next wraps, also in Normal

    // Accents
    HOLD; BACK; PUSH; TURN; PUSH;
    shot("x-accents");
    HOLD; HOLD; HOLD;

    // Lists that end. Bluetooth: rows must not move, and looking changes nothing
    HOLD; TURN; TURN;
    shot("x-ring-bt");
    PUSH;
    shot("bluetooth");
    TURN; TURN;
    Host::nearby.insert(Host::nearby.begin(), "Another One");
    Host::scanChanged = true;
    pic = grab();
    Host::run(600);
    shot("x-bluetooth-more");
    CHECK_EQ(Host::setTargetCalls, 0);
    BACK; BACK; BACK;
    PUSH;                                       // already connected: nothing
    CHECK_EQ(Host::setTargetCalls, 0);
    HOLD; HOLD;

    // Settings: cancel keeps, save stores, flash is written once
    HOLD; TURN; TURN; TURN; PUSH;
    shot("settings");
    TURN;
    shot("x-battery-none");
    Host::hasBattery = true;
    Host::run(50);
    shot("settings-battery");
    Host::charging = true;
    Host::run(50);
    shot("x-battery-charging");
    PUSH;                                       // nothing to open
    TURN;
    shot("x-about");
    PUSH;
    BACK; BACK;
    HOLD;
    shot("x-ring-charging");
    Host::charging = false;
    Host::run(50);
    shot("ring-battery");
    HOLD;
    shot("x-home-battery-ok");
    Host::batteryPercent = 12;
    Host::run(50);
    shot("home-battery-low");
    HOLD;
    shot("x-ring-battery-low");
    TURN; TURN; TURN; PUSH;
    PUSH;
    shot("settings-timer");
    PUSH; TURN; TURN;
    shot("settings-edit");
    HOLD;
    CHECK_EQ(Settings::get().focusMin, 25);
    PUSH; TURN; PUSH;
    CHECK_EQ(Settings::get().focusMin, 26);
    PUSH; BACK; PUSH;
    CHECK_EQ(Settings::get().focusMin, 25);
    TURN; PUSH; TURN; PUSH;                     // short break 6
    const int w = nvs.writes;
    Host::run(3200);
    CHECK_EQ(nvs.writes, w + 1);
    CHECK(nvs.data["ringui/short"] == "6");
    PUSH; BACK; PUSH;
    TURN; TURN; TURN; TURN;                     // focus playlist
    PUSH; BACK; PUSH;
    Host::run(200);
    CHECK(Settings::get().focusPlaylist == "Study");
    Host::run(3200);
    CHECK(nvs.data["ringui/focuspl"] == "Study");
    shot("x-focus-playlist");
    HOLD; HOLD; HOLD;

    // ── A timer run, sped up 100 times (1 min = 600 ms) ─────
    HOLD; TURN; PUSH;
    shot("timer-idle");
    PUSH;
    CHECK(list() == STUDY && track() == 0);     // the focus playlist
    Host::run(100);
    Host::console("speed", "100");
    Host::run(600 * 8);
    Host::console("speed", "1");
    shot("timer-focus");
    TURN;
    shot("timer-actions");
    TURN; PUSH;
    shot("x-confirm-end");
    Host::run(4200);                            // the question goes away by itself
    HOLD; HOLD;
    shot("home-timer");

    // Focus ends while music plays (Keep playing): chime over ducked music,
    // the music returns to its level and never stops
    const int full = (int)(12000 * ((float)AudioMgr::getVolume() / 21));
    Host::console("endphase");
    const char *song = path();
    listen(400);
    shot("alert-focus-done");
    TURN;                                       // closes the alert
    Host::run(3000);
    CHECK(AudioMgr::isPlaying() && path() == song);
    {
        const size_t n = Host::pcm.size();
        CHECK(n > 2 * 44100 * 3);               // audio kept flowing
        // Music alone before and after; a constant signal, so level == sample
        CHECK_EQ(Host::pcm[n - 1], full);
        int worst = 0;
        for (size_t i = 2; i < n; i += 2) worst = std::max(worst, abs(Host::pcm[i] - Host::pcm[i - 2]));
        CHECK(worst <= noteStep((int)(32767 * 0.30f)));
        long long sum = 0;
        for (size_t i = 44100; i < 2 * 44100; i += 2) sum += Host::pcm[i];
        CHECK(llabs(sum / 22050 - full / 5) < 200);
    }
    HOLD; TURN; PUSH;
    shot("timer-break");
    CHECK(Settings::get().shortMin == 5);

    // Break ends: waits. A turn only closes the alert, then push starts focus.
    Host::console("endphase");
    Host::run(400);
    shot("alert-break-over");
    v = AudioMgr::getVolume();
    TURN;
    CHECK_EQ(AudioMgr::getVolume(), v);
    shot("x-waiting-focus");
    Host::run(5000);
    PUSH;                                       // "push: start focus"
    shot("x-focus-2");
    Host::console("endphase");
    Host::run(500);
    PUSH;                                       // closes, nothing else
    Host::console("endphase");
    Host::run(500);
    PUSH;                                       // "push: start" on the alert
    shot("x-focus-3");
    HOLD; HOLD;

    // ── Break music = Pause ─────────────────────────────────
    HOLD; TURN; TURN; TURN; PUSH; PUSH;
    BACK; PUSH; TURN; PUSH;
    CHECK(Settings::get().pauseInBreaks);
    HOLD; HOLD; HOLD;
    CHECK(AudioMgr::isPlaying());
    Host::console("endphase");
    listen(4000);
    CHECK(!AudioMgr::isPlaying());              // faded out under the chime
    CHECK(abs((int)Host::pcm[Host::pcm.size() - 1]) <= 400);
    PUSH;                                       // closes the alert
    CHECK(!AudioMgr::isPlaying());
    Host::console("endphase");
    listen(4000);                               // chime over silence
    CHECK(peakOf(0, Host::pcm.size()) > 500);
    CHECK(!AudioMgr::isPlaying());
    PUSH;                                       // start focus: the timer brings it back
    CHECK(AudioMgr::isPlaying());
    listen(100);
    CHECK_EQ(peakOf(0, Host::pcm.size()), full);

    // The user pauses during focus: the timer must not start music later
    Host::console("endphase");                  // 4th focus, long break
    Host::run(4000);
    PUSH;
    CHECK(!AudioMgr::isPlaying());
    PUSH;                                       // user plays during the break ...
    CHECK(AudioMgr::isPlaying());
    PUSH;                                       // ... and pauses again
    Host::console("endphase");
    Host::run(4000);
    PUSH;
    CHECK(!AudioMgr::isPlaying());

    // Phase ends while the user has the music paused, speaker connected
    Host::console("endphase");
    listen(3000);
    CHECK(peakOf(0, Host::pcm.size()) > 500);
    CHECK(!AudioMgr::isPlaying());
    PUSH; PUSH;
    CHECK(AudioMgr::isPlaying());

    // ── 48 kHz and mono files ───────────────────────────────
    fakeSignal.rate = 48000;
    fakeSignal.channels = 1;
    NEXT;
    Host::run(1000);
    Host::console("chime", "2");
    listen(4000);
    {
        const size_t n = Host::pcm.size();
        CHECK(abs((int)Host::pcm[n - 1] - full) <= 1);
        int worst = 0;
        for (size_t i = 2; i < n; i += 2) worst = std::max(worst, abs(Host::pcm[i] - Host::pcm[i - 2]));
        CHECK(worst <= noteStep((int)(32767 * 0.30f)));
        printf("  48 kHz mono: largest step %d, ends at %d of %d\n", worst, Host::pcm[n - 1], full);
    }
    fakeSignal = FakeSignal();
    NEXT;
    Host::run(500);
    Host::console("endphase");                  // the break; on to focus
    Host::run(500);
    PUSH;
    CHECK(AudioMgr::isPlaying());

    // ── No speaker ──────────────────────────────────────────
    Host::linked = false;
    Host::run(1000);
    shot("waiting");
    song = path();
    Host::console("endphase");
    listen(1000);
    CHECK(Host::pcm.empty());
    shot("alert-no-speaker");
    CHECK(!AudioMgr::isPlaying());              // break music is still "Pause"
    TURN;
    v = AudioMgr::getVolume();
    TURN;                                       // volume does nothing without a speaker
    CHECK_EQ(AudioMgr::getVolume(), v);
    PUSH;                                       // opens Bluetooth on the saved one
    shot("x-bluetooth-off");
    CHECK_EQ(Host::setTargetCalls, 0);
    HOLD; BACK; BACK; BACK; PUSH; PUSH; TURN; PUSH;   // browsing works without one
    CHECK(AudioMgr::isPlaying());
    Host::run(500);
    Host::linked = true;
    Host::streaming = false;
    Host::run(500);
    shot("x-starting-audio");
    Host::streaming = true;
    listen(500);
    CHECK(Host::pcm.size() > 10000);
    shot("x-playing-again");

    // End of a list in Normal: stops, says so, push starts over
    AudioMgr::playFrom(&Library::songs(STUDY), 3);
    Host::run(131000);
    CHECK_EQ(track(), -1);
    CHECK(!AudioMgr::isPlaying());
    PUSH;
    CHECK(list() == STUDY && track() == 0 && AudioMgr::isPlaying());

    // Prev in Shuffle goes back through what was heard
    AudioMgr::setPlayMode(PlayMode::SHUFFLE);
    AudioMgr::playFrom(&Library::songs(1), 300);
    Host::run(200);
    int order[4];
    order[0] = track();
    for (int i = 1; i < 4; i++) { NEXT; order[i] = track(); }
    for (int i = 2; i >= 0; i--) { PREV; CHECK_EQ(track(), order[i]); }
    AudioMgr::setPlayMode(PlayMode::NORMAL);

    // Pixels per frame while the record turns, and at rest
    Host::run(2000);
    Host::pixelsDrawn = 0;
    Host::run(1600);
    printf("  record turning: %u pixels per frame of 57600\n", (unsigned)(Host::pixelsDrawn / 100));
    HOLD;
    Host::run(200);
    Host::pixelsDrawn = 0;
    Host::run(1600);
    printf("  ring at rest: %u pixels per frame\n", (unsigned)(Host::pixelsDrawn / 100));
    CHECK(Host::pixelsDrawn < 100 * 100);       // at most the timer's little ring
    HOLD;

    // Random use: no crash, no leftovers on screen, only one scan
    srand(7);
    for (int i = 0; i < 3000; i++) {
        const InputEvent e[] = {InputEvent::ENC_CW, InputEvent::ENC_CCW, InputEvent::ENC_PUSH, InputEvent::ENC_HOLD,
                                InputEvent::BTN_NEXT, InputEvent::BTN_PREV, InputEvent::ENC_CW, InputEvent::ENC_PUSH};
        const int r = rand();
        if (r % 97 == 0) Host::linked = !Host::linked;
        else if (r % 53 == 0) Host::console("endphase");
        else Input::inject(e[(r >> 4) % 8]);
        Host::run(16 * (1 + (r >> 8) % 12));
        if (i % 20 == 0) {
            checks++;
            Host::savePpm((shots + "/x-random.ppm").c_str());
            if (!Host::screenIsConsistent()) { failures++; printf("FAIL: leftovers at random step %d\n", i); Host::savePpm((shots + "/x-right.ppm").c_str()); Serial.verbose = true; break; }
        }
    }
    CHECK_EQ(Host::scans, 1);
    Serial.verbose = true;
    Host::console("state");
    Serial.verbose = false;
}

// ── Power saving ────────────────────────────────────────────

static void idleTests() {
    typedef IdlePolicy::Stage St;
    const uint32_t S = 1000;
    for (uint32_t t0 : {0u, 5000u, 0u - 60 * S}) {      // the last one wraps
        IdlePolicy p(30 * S, 300 * S);
        uint32_t act = t0;
        CHECK(p.update(t0, act, false) == St::Awake);
        CHECK(p.update(t0 + 30 * S - 1, act, false) == St::Awake);
        CHECK(p.update(t0 + 30 * S, act, false) == St::Blank);
        act = t0 + 40 * S;                              // a control wakes it
        CHECK(p.update(act, act, false) == St::Awake);
        CHECK(p.update(act + 30 * S, act, false) == St::Blank);
        // Busy for an hour, then idle: counted from the end of the hour
        uint32_t t = act + 31 * S;
        for (int i = 0; i < 3600; i++, t += S) CHECK(p.update(t, act, true) == St::Awake);
        CHECK(p.update(t + 28 * S, act, false) == St::Awake);
        CHECK(p.update(t + 29 * S, act, false) == St::Blank);
        CHECK(p.update(t + 298 * S, act, false) == St::Blank);
        CHECK(p.update(t + 299 * S, act, false) == St::Off);
        // A control used just after `now` was read
        CHECK(p.update(t, t + 5, false) == St::Awake);
    }
    IdlePolicy never(30 * S, 0);
    CHECK(never.update(100000 * S, 0, false) == St::Blank);

    IdlePolicy f(30 * S, 300 * S);
    f.update(900, 900, false);
    f.force(St::Blank, 1000, 950);
    CHECK(f.update(1016, 950, false) == St::Blank);
    CHECK(f.update(1100, 1090, false) == St::Awake);
    f.force(St::Off, 1200, 1150);
    CHECK(f.update(1200, 1150, false) == St::Off);
}

// Minutes of a steady voltage with the ADC's noise on it
static void feed(BatteryGauge &g, int mv, int minutes) {
    for (int i = 0; i < minutes * 30; i++) g.add(mv + rand() % 13 - 6);
}

static void batteryTests() {
    CHECK_EQ(BatteryGauge::percentAt(4300), 100);
    CHECK_EQ(BatteryGauge::percentAt(4200), 100);
    CHECK_EQ(BatteryGauge::percentAt(3840), 50);
    CHECK_EQ(BatteryGauge::percentAt(3200), 0);
    for (int mv = 3200; mv < 4250; mv++) CHECK(BatteryGauge::percentAt(mv) <= BatteryGauge::percentAt(mv + 1));

    // A whole discharge: never rises, never looks like charging, ends near 0
    srand(3);
    BatteryGauge g;
    CHECK(!g.valid() && g.percent() == -1);
    int last = 100;
    for (int i = 0; i < 9000; i++) {
        // Load changes every few minutes: 15 mV less sag while idle
        g.add(4170 - i / 10 + ((i / 150) % 2 ? 15 : 0) + rand() % 13 - 6);
        CHECK(!g.charging() && g.percent() <= last && g.percent() >= 0);
        last = g.percent();
        if (i == 0) CHECK(last >= 90);
    }
    CHECK(last <= 1);

    // USB in and out at half charge
    BatteryGauge h;
    feed(h, 3815, 5);
    const int before = h.percent();
    CHECK(before >= 40 && before <= 52);
    feed(h, 3940, 1);
    CHECK(h.charging() && h.percent() == -1);
    for (int mv = 3940; mv < 4200; mv += 2) { feed(h, mv, 1); CHECK(h.charging()); }
    feed(h, 4200, 60);
    feed(h, 4175, 120);                         // charger done, the cell settles
    CHECK(h.charging());
    feed(h, 4140, 1);                           // out
    CHECK(!h.charging() && h.percent() >= 90);

    // Switched on while already charging: shows once it has risen enough
    BatteryGauge k;
    for (int mv = 3900; mv < 3960; mv++) feed(k, mv, 1);
    CHECK(k.charging());
    // Above what a cell can have: on USB from the first reading
    BatteryGauge u;
    u.add(4600);
    CHECK(u.charging());
}

static void resumeTests() {
    // Timer: a paused one, a running one and one waiting after its break
    Pomodoro a;
    a.start(0);
    a.tick(26 * MIN);                   // 1 min into the first break
    const Pomodoro::Saved s = a.save();
    Pomodoro b;
    b.setConfig(Pomodoro::Config());
    b.restore(s);
    CHECK(b.active() && !b.running() && !b.waiting());
    CHECK(b.phase() == Pomodoro::Phase::ShortBreak && b.sessionsDone() == 1);
    CHECK(b.tick(500 * MIN) == Pomodoro::Event::None);
    CHECK_EQ(b.remainingMs(), 4 * MIN);
    b.togglePause(500 * MIN);
    CHECK(b.tick(501 * MIN) == Pomodoro::Event::None);
    CHECK_EQ(b.remainingMs(), 3 * MIN);
    CHECK(b.tick(505 * MIN) == Pomodoro::Event::BreakDone);
    Pomodoro c;
    c.restore(b.save());
    CHECK(c.waiting() && c.active());
    CHECK_EQ(c.remainingMs(), 25 * MIN);
    Pomodoro d;
    d.restore(Pomodoro().save());
    CHECK(!d.active());

    // Song: carries on at the same place, paused until asked to play
    Host::linked = Host::streaming = true;
    fakeSignal.rate = 48000;
    AudioMgr::setPlayMode(PlayMode::NORMAL);
    AudioMgr::playFrom(&Library::songs(1), 3);
    Host::run(40000);
    AudioMgr::pause();
    Host::run(100);
    AudioMgr::Position p;
    CHECK(AudioMgr::getPosition(p));
    const uint32_t at = AudioMgr::positionSec();
    const SongInfo *song = AudioMgr::currentSong();
    CHECK(at >= 38 && at <= 41);
    AudioMgr::stop();
    Host::run(100);
    CHECK(!AudioMgr::isFileOpen() && !AudioMgr::getPosition(p));
    AudioMgr::restore(&Library::songs(1), 3, p);
    Host::run(100);
    CHECK(AudioMgr::currentSong() == song && !AudioMgr::isPlaying() && !AudioMgr::isSounding());
    CHECK_EQ(AudioMgr::positionSec(), at);
    AudioMgr::resume();
    Host::run(10000);
    CHECK(AudioMgr::isSounding());
    CHECK(AudioMgr::positionSec() >= at + 9 && AudioMgr::positionSec() <= at + 11);
    const uint32_t dur = AudioMgr::durationSec();
    printf("  resumed at %u s, duration estimate %u s\n", (unsigned)at, (unsigned)dur);
    Host::streaming = false;            // playing, but nobody hears it
    Host::run(100);
    CHECK(AudioMgr::isPlaying() && !AudioMgr::isSounding());
    Host::streaming = true;
    fakeSignal.rate = 44100;
}

int main(int argc, char **argv) {
    shots = argc > 1 ? argv[1] : ".";
    timerTests();
    chimeTests();
    playerTests(argc > 2 && argv[2][0] ? argv[2] : nullptr);
    idleTests();
    batteryTests();
    resumeTests();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
