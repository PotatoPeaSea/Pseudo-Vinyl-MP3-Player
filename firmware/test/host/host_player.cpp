#include "host_player.h"
#include <Preferences.h>
#include "AudioTools.h"
#include "audio/audio_manager.h"
#include "bluetooth/bt_manager.h"
#include "config.h"
#include "display/ui_manager.h"
#include "power/battery.h"
#include "settings/app_settings.h"
#include "storage/library.h"

// ── Globals the stubs need ──────────────────────────────────
SerialStub Serial;
EspStub ESP;
NvsStub nvs;
FakeSignal fakeSignal;

static uint32_t clockMs = 1000;
extern "C" uint32_t millis(void) { return clockMs; }
void Host::setClock(uint32_t ms) { clockMs = ms; }

// ── Speaker ─────────────────────────────────────────────────
namespace Host {
bool linked = true, streaming = true;
std::string target = "Nimbus H1 headphones";
std::vector<std::string> nearby = {"Kitchen Speaker Mini", "Orbit Buds Pro", "Desk Bar 2", "Pocket Boom 3"};
bool scanChanged = true;
int setTargetCalls = 0;
std::vector<int16_t> pcm;
}
static double audioBudget = 0;      // frames the speaker can still take

bool Host::hasBattery = false, Host::charging = false;
int Host::batteryPercent = 78, Host::batteryMv = 3985;
bool Battery::available() { return Host::hasBattery; }
bool Battery::charging() { return Host::charging; }
int Battery::percent() { return Host::charging ? -1 : Host::batteryPercent; }
int Battery::millivolts() { return Host::batteryMv; }
bool Battery::calibrate(int) { return false; }
void Battery::print() {}

void BtMgr::init() {}
void BtMgr::start() {}
void BtMgr::maintain() {}
void BtMgr::restartLink() {}
bool BtMgr::isStarted() { return true; }
bool BtMgr::isConnected() { return Host::linked; }
bool BtMgr::isStreaming() { return Host::linked && Host::streaming; }
void BtMgr::setTarget(const String &n) { Host::target = n.c_str(); Host::setTargetCalls++; }
String BtMgr::getTarget() { return String(Host::target.c_str()); }
std::vector<BtDevice> BtMgr::scanResults() {
    std::vector<BtDevice> v;
    for (auto &n : Host::nearby) v.push_back(BtDevice{String(n.c_str()), -60});
    return v;
}
bool BtMgr::scanListChanged() {
    bool c = Host::scanChanged;
    Host::scanChanged = false;
    return c;
}
size_t BtMgr::writeAudio(const uint8_t *d, size_t n) {
    Host::pcm.insert(Host::pcm.end(), (const int16_t *)d, (const int16_t *)(d + n));
    audioBudget -= n / 4;
    return n;
}

// ── Card ────────────────────────────────────────────────────
namespace Host {
std::vector<std::string> card;
std::string artFile;
int scans = 0, artLoads = 0;
size_t songBytes = 130 * 16000;     // 2:10 at 128 kbit/s
}
static fs::FS theFs;
File fs::FS::open(const char *, const char *) { return File(Host::songBytes); }
fs::FS &Storage::fs() { return theFs; }

SongList Storage::scanMusic(const char *) {
    Host::scans++;
    std::sort(Host::card.begin(), Host::card.end());
    SongList l;
    for (auto &p : Host::card) l.push_back(SongInfo{strdup(p.c_str()), !Host::artFile.empty()});
    return l;
}
std::vector<PlaylistInfo> Storage::scanPlaylists(const char *) {
    std::vector<PlaylistInfo> v;
    v.push_back(PlaylistInfo{"All Songs", "/"});
    std::vector<std::string> dirs = {"Empty Folder"};
    for (auto &p : Host::card) {
        size_t e = p.find('/', 1);
        if (e == std::string::npos) continue;
        std::string d = p.substr(1, e - 1);
        if (std::find(dirs.begin(), dirs.end(), d) == dirs.end()) dirs.push_back(d);
    }
    std::sort(dirs.begin(), dirs.end());
    for (auto &d : dirs) v.push_back(PlaylistInfo{d.c_str(), ("/" + d).c_str()});
    return v;
}
String Storage::songTitle(const SongInfo &s) { return String(s.filepath); }
uint8_t *Storage::loadArtFile(const String &, size_t &n) {
    Host::artLoads++;
    FILE *f = fopen(Host::artFile.c_str(), "rb");
    if (!f) return nullptr;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    rewind(f);
    uint8_t *b = (uint8_t *)malloc(n);
    n = fread(b, 1, n, f);
    fclose(f);
    return b;
}

// ── Screen: same buffer size as the player (240x80, one buffer) ─
namespace Host {
lv_color_t fb[240 * 240];
uint32_t pixelsDrawn = 0;
}
static lv_color_t drawBuf[240 * 80];

static void flush(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *p) {
    for (int y = a->y1; y <= a->y2; y++) {
        for (int x = a->x1; x <= a->x2; x++) Host::fb[y * 240 + x] = *p++;
    }
    Host::pixelsDrawn += lv_area_get_size(a);
    lv_disp_flush_ready(drv);
}

void Host::savePpm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) { printf("cannot write %s\n", path); exit(1); }
    fprintf(f, "P6 240 240 255\n");
    for (auto &c : fb) {
        const uint32_t v = lv_color_to32(c);
        const uint8_t rgb[3] = {(uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

bool Host::screenIsConsistent() {
    static lv_color_t before[240 * 240];
    memcpy(before, fb, sizeof(fb));
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(nullptr);
    return memcmp(before, fb, sizeof(fb)) == 0;
}

// ── Running ─────────────────────────────────────────────────
void Host::boot() {
    lv_init();
    static lv_disp_draw_buf_t db;
    static lv_disp_drv_t drv;
    lv_disp_draw_buf_init(&db, drawBuf, nullptr, 240 * 80);
    lv_disp_drv_init(&drv);
    drv.hor_res = drv.ver_res = 240;
    drv.flush_cb = flush;
    drv.draw_buf = &db;
    lv_disp_drv_register(&drv);

    // The order of setup() in main.cpp
    UI::init();
    BtMgr::init();
    AudioMgr::init();
    Settings::load();
    AudioMgr::setPlayMode((PlayMode)Settings::get().playMode);
    Library::build();
    AudioMgr::setPlaylist(&Library::songs(0));
    UI::ready();
    run(300);
}

void Host::run(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 16) {
        clockMs += 16;
        // Audio: as much as the speaker plays in this time. What a block sends
        // beyond that counts against the next ticks.
        audioBudget = std::min(audioBudget, 0.0) + 16 * 44.1;
        for (int i = 0; i < 12 && audioBudget > 0; i++) AudioMgr::loop();
        UI::update();
        lv_timer_handler();
    }
}

void Host::press(InputEvent e) {
    Input::inject(e);
    run(160);       // slow enough never to count as fast turning
}

void Host::console(const char *w, const char *a) {
    UI::console(w, a);
    run(32);
}
