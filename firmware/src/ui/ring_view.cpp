#include "ring_view.h"
#include "gfx.h"
#include "fonts/fonts.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

// ── Colours (the mock's palette) ────────────────────────────
// Gold is only ever the song and the selection, terracotta/sage/blue only the
// timer, cream is what the knob is adjusting.
#define INK     lv_color_hex(0x14100C)
#define INK2    lv_color_hex(0x2A2218)
#define CREAM   lv_color_hex(0xEADDBE)
#define DIM     lv_color_hex(0xA89C80)
#define GOLD    lv_color_hex(0xD8A528)
#define KRAFT   lv_color_hex(0xC4A777)
#define FOCUS   lv_color_hex(0xE0654B)
#define SHORTB  lv_color_hex(0x8FBF8A)
#define LONGB   lv_color_hex(0x78A9D0)

// From here down the battery is shown in red, and also on the record
static const int LOW_BATTERY = 15;

static uint8_t opa(float f) { return (uint8_t)(f * 255 + 0.5f); }

static lv_color_t phaseColor(Pomodoro::Phase p) {
    return p == Pomodoro::Phase::Focus ? FOCUS : p == Pomodoro::Phase::ShortBreak ? SHORTB : LONGB;
}

static const gfx::Icon *modeIcon(int mode, int size) {
    switch (mode) {
        case 1:  return size == 24 ? &gfx::icon_shuffle_24 : size == 20 ? &gfx::icon_shuffle_20 : &gfx::icon_shuffle_16;
        case 2:  return size == 24 ? &gfx::icon_repeatall_24 : size == 20 ? &gfx::icon_repeatall_20 : &gfx::icon_repeatall_16;
        case 3:  return size == 24 ? &gfx::icon_repeatone_24 : size == 20 ? &gfx::icon_repeatone_20 : &gfx::icon_repeatone_16;
        default: return size == 24 ? &gfx::icon_normal_24 : &gfx::icon_normal_20;
    }
}

// ── Text helpers ────────────────────────────────────────────

static void mmss(char *out, size_t n, uint32_t sec) {
    snprintf(out, n, "%u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
}

static void copyText(char *out, size_t n, const char *in) {
    snprintf(out, n, "%s", in);
}

// Cut `text` to fit maxW pixels, ending in an ellipsis. Cuts between UTF-8
// characters only.
static void fit(char *out, size_t n, const char *text, const lv_font_t &font, int maxW) {
    copyText(out, n, text);
    if (strlen(text) < n && Scene::textWidth(out, font) <= maxW) return;
    static const char ELL[] = "\xE2\x80\xA6";
    size_t len = strlen(out);
    if (len > n - sizeof(ELL)) len = n - sizeof(ELL);
    while (true) {
        while (len > 0 && ((unsigned char)out[len] & 0xC0) == 0x80) len--;   // character start
        size_t end = len;
        while (end > 0 && out[end - 1] == ' ') end--;
        char keep[sizeof(ELL)];
        memcpy(keep, out + end, sizeof(ELL));
        memcpy(out + end, ELL, sizeof(ELL));
        if (end == 0 || Scene::textWidth(out, font) <= maxW) return;
        memcpy(out + end, keep, sizeof(ELL));
        len = end - 1;
    }
}

// Break into at most two lines at a space; the second is cut to fit.
// Returns the number of lines.
static int wrapTwo(char *l1, char *l2, size_t n, const char *text, const lv_font_t &font, int maxW) {
    copyText(l1, n, text);
    if (strlen(text) < n && Scene::textWidth(l1, font) <= maxW) return 1;
    int cut = -1;
    for (size_t i = 1; l1[i]; i++) {
        if (l1[i] != ' ') continue;
        l1[i] = 0;
        const bool ok = Scene::textWidth(l1, font) <= maxW;
        l1[i] = ' ';
        if (!ok) break;
        cut = (int)i;
    }
    if (cut < 0) {                  // one very long word
        fit(l1, n, text, font, maxW);
        return 1;
    }
    l1[cut] = 0;
    fit(l2, n, text + cut + 1, font, maxW);
    return 2;
}

// Capitals for ASCII and Latin-1 (playlist names in list headers)
static void upper(char *s) {
    for (unsigned char *p = (unsigned char *)s; *p; p++) {
        if (*p >= 'a' && *p <= 'z') *p -= 32;
        else if (*p == 0xC3 && p[1] >= 0xA0 && p[1] <= 0xBE && p[1] != 0xB7) { p++; *p -= 32; }
    }
}

void RingView::init() {
    s.init(INK);
}

void RingView::draw(const RingNav &nav, const PlayerView &pv, RowSource &rows, uint32_t now) {
    s.begin();
    if (nav.alert() != RingNav::AlertKind::None) {
        alert(nav, now);
    } else {
        switch (nav.screen()) {
            case UiScreen::Record: record(nav, pv, now); break;
            case UiScreen::Ring:   ringMenu(nav, pv); break;
            case UiScreen::Timer:  timer(nav, pv, now); break;
            default:               list(nav, rows); break;
        }
    }
    s.commit();
}

// ── The record ──────────────────────────────────────────────

static float songFraction(const PlayerView &pv) {
    if (!pv.hasSong || !pv.dur) return 0;
    return pv.pos >= pv.dur ? 1 : (float)pv.pos / pv.dur;
}

static float timerFraction(const Pomodoro &t) {
    const uint32_t total = t.totalMs() / 1000;
    return total ? (float)t.remainingSec() / total : 0;
}

// One line of title. A title wider than its plate rests for 2 s, then scrolls
// round once and rests again.
void RingView::title(const PlayerView &pv, uint32_t now) {
    const int W = 138, X0 = 120 - W / 2, GAP = 36, Y = 164;
    const char *t = pv.hasSong ? pv.title : "Nothing playing";
    if (strncmp(t, shownTitle, sizeof(shownTitle) - 1) != 0) {
        copyText(shownTitle, sizeof(shownTitle), t);
        titleW = Scene::textWidth(shownTitle, font_serif_14);
        titleSince = now;
    }
    if (titleW <= W) {
        s.text(120, Y, shownTitle, font_serif_14, CREAM);
        return;
    }
    const uint32_t REST = 2000, MS_PER_PX = 33;
    const uint32_t round = titleW + GAP;
    const uint32_t t0 = (now - titleSince) % (REST + round * MS_PER_PX);
    const int shift = t0 < REST ? 0 : (int)((t0 - REST) / MS_PER_PX);
    s.textClipped(X0 - shift, Y, shownTitle, font_serif_14, CREAM, X0, X0 + W);
    s.textClipped(X0 - shift + round, Y, shownTitle, font_serif_14, CREAM, X0, X0 + W);
}

void RingView::pips(const RingNav &nav, float y, float r, float gap, bool small) {
    const Pomodoro &t = nav.timer();
    const int n = t.config().every;
    for (int i = 0; i < n; i++) {
        const float x = 120 + (i - (n - 1) / 2.0f) * gap;
        if (i < t.sessionsDone()) s.disc(x, y, r, FOCUS);
        else if (i == t.sessionsDone() && t.phase() == Pomodoro::Phase::Focus)
            s.ringAt(x, y, r, small ? 1.6f : 2.2f, 0, 360, FOCUS);
        else s.ringAt(x, y, r, 1.3f, 0, 360, CREAM, opa(0.55f));
    }
}

void RingView::timerPill(const RingNav &nav, float y, uint32_t now) {
    const Pomodoro &t = nav.timer();
    if (!t.active()) return;
    const lv_color_t c = phaseColor(t.phase());
    char clock[12], txt[24];
    mmss(clock, sizeof(clock), t.remainingSec());
    if (t.waiting()) snprintf(txt, sizeof(txt), "FOCUS READY");
    else snprintf(txt, sizeof(txt), "%s %s",
                  !t.running() ? "PAUSED" : t.phase() == Pomodoro::Phase::Focus ? "FOCUS"
                      : t.phase() == Pomodoro::Phase::ShortBreak ? "BREAK" : "LONG", clock);
    const float w = Scene::textWidth(txt, font_mono_14) + 28;
    const bool faded = t.waiting() && (now / 500) % 2;
    s.rrect(120 - w / 2, y - 11, w, 22, 11, INK, opa(0.8f), c, 2, faded ? opa(0.3f) : 255);
    s.text(120, y + 0.5f, txt, font_mono_14, c);
    pips(nav, y + 21, 3.6f, 13, true);
}

// A cell 22 px wide, filled as far as it is charged
void RingView::battery(const PlayerView &pv, float x, float y) {
    const bool low = !pv.charging && pv.battery <= LOW_BATTERY;
    const lv_color_t c = low ? FOCUS : CREAM;
    s.rrect(x - 11, y - 5.5f, 20, 11, 3, INK, 0, c, 1.5f, 255);
    s.rrect(x + 9.5f, y - 2, 2, 4, 1, c, 255);
    const float w = pv.charging ? 15 : fmaxf(1.5f, 15 * pv.battery / 100.0f);
    s.rrect(x - 8.5f, y - 3, w, 6, w < 3 ? w / 2 : 1.5f, c, pv.charging ? opa(0.45f) : 255);
}

// On the record only when it is time to charge
void RingView::lowBattery(const PlayerView &pv) {
    if (!pv.hasBattery || pv.charging || pv.battery > LOW_BATTERY) return;
    s.rrect(103, 15, 34, 18, 9, INK, opa(0.74f));
    battery(pv, 120, 24);
}

void RingView::volume(const PlayerView &pv) {
    s.record(pv.texture, pv.textureVersion, pv.angle10, INK, 22);       // 70% dark
    s.disc(120, 120, 7, INK);
    const float a0 = 135, span = 270;
    s.ring(112, 9, a0, a0 + span, CREAM, opa(0.16f), true);
    if (pv.volume > 0) s.ring(112, 9, a0, a0 + span * pv.volume / 100, CREAM, 255, true);
    char n[8];
    snprintf(n, sizeof(n), "%d", pv.volume);
    s.icon(gfx::icon_speaker_26, 120, 72, CREAM);
    s.text(120, 122, n, font_serif_48, CREAM);
    s.text(120, 160, "VOLUME", font_mono_12, DIM, 255, 2);
}

void RingView::record(const RingNav &nav, const PlayerView &pv, uint32_t now) {
    if (!pv.ready) { waiting(nav, pv, now); return; }
    if (nav.volumeShown()) { volume(pv); return; }

    s.record(pv.texture, pv.textureVersion, pv.angle10, INK, 0);
    // Spindle
    s.disc(120, 120, 8, KRAFT);
    s.disc(120, 120, 6, INK);
    s.disc(120, 120, 2, GOLD);

    // Outer lane: the song, fills clockwise
    s.ring(116, 4, 0, 360, CREAM, opa(0.14f));
    const float song = songFraction(pv) * 360;
    if (song > 0) {
        s.ring(116, 4, 0, song, GOLD);
        const float a = song * 0.017453293f;
        s.disc(120 + 116 * sinf(a), 120 - 116 * cosf(a), 4.5f, GOLD);
    }
    // Inner lane: the timer, drains
    const Pomodoro &t = nav.timer();
    if (t.active()) {
        const lv_color_t c = phaseColor(t.phase());
        s.ring(109, 3, 0, 360, CREAM, opa(0.10f));
        if (t.waiting()) s.ring(109, 3, 0, 360, c, (now / 500) % 2 ? opa(0.35f) : 255);
        else s.ring(109, 3, 0, fmaxf(1, timerFraction(t) * 360), c);
    }

    // Title plate, low on the record so the cover stays visible
    s.rrect(44, 153, 152, 35, 12, INK, opa(0.74f));
    title(pv, now);
    char line[80];
    fit(line, sizeof(line), pv.artist, font_mono_12, 138);
    s.text(120, 179, line, font_mono_12, DIM);

    // Time pill
    if (pv.hasSong) {
        char a[12], b[12], tt[28];
        mmss(a, sizeof(a), pv.pos);
        if (pv.dur) mmss(b, sizeof(b), pv.dur);
        else copyText(b, sizeof(b), "-:--");
        snprintf(tt, sizeof(tt), "%s / %s", a, b);
        const float w = Scene::textWidth(tt, font_mono_12) + (pv.playing ? 18 : 36);
        s.rrect(120 - w / 2, 191.5f, w, 19, 9.5f, INK, opa(0.74f));
        if (pv.playing) {
            s.text(120, 201, tt, font_mono_12, CREAM);
        } else {
            s.icon(gfx::icon_pause_13, 120 - w / 2 + 14, 201, GOLD);
            s.text(128, 201, tt, font_mono_12, CREAM);
        }
    }
    if (pv.playMode) {
        s.disc(120, 49, 12, INK, opa(0.74f));
        s.icon(*modeIcon(pv.playMode, 16), 120, 49, CREAM);
    }
    lowBattery(pv);
    timerPill(nav, 77, now);
}

void RingView::waiting(const RingNav &nav, const PlayerView &pv, uint32_t now) {
    s.record(pv.texture, pv.textureVersion, pv.angle10, INK, 27);       // 84% dark
    s.ring(116, 4, 0, 360, CREAM, opa(0.14f));
    const float song = songFraction(pv) * 360;
    if (song > 0) s.ring(116, 4, 0, song, GOLD, opa(0.4f));
    const float a = (float)((now / 21) * 3 % 360);
    s.ring(110, 3, a, a + 70, GOLD, 255, true);
    const int pulse = (int)(8 * (0.65f + 0.35f * sinf(now / 300.0f)) + 0.5f);   // in 8 steps
    s.icon(gfx::icon_bt_38, 120, 78, GOLD, pulse * 255 / 8);

    // Linked, but the audio stream takes up to 10 s more to open
    s.text(120, 118, pv.connected ? "Starting audio" : "Waiting for speaker", font_serif_16, CREAM);
    char sub[100], cut[100];
    if (pv.speaker[0]) snprintf(sub, sizeof(sub), "%s: %s", pv.connected ? "Linked" : "Last", pv.speaker);
    else snprintf(sub, sizeof(sub), "none chosen yet");
    fit(cut, sizeof(cut), sub, font_mono_12, 150);
    s.text(120, 140, cut, font_mono_12, DIM);
    s.rrect(40, 158, 160, 26, 13, INK, 0, GOLD, 1.5f, 255);
    s.text(120, 171.5f, "push: Bluetooth", font_mono_14, GOLD);
    timerPill(nav, 206, now);
    lowBattery(pv);
}

// ── The ring ────────────────────────────────────────────────

void RingView::ringMenu(const RingNav &nav, const PlayerView &pv) {
    s.record(pv.texture, pv.textureVersion, pv.angle10, INK, 26);       // 80% dark
    s.ring(92, 1.5f, 0, 360, CREAM, opa(0.12f));

    const Pomodoro &t = nav.timer();
    const int at = (int)nav.ringItem();
    const float sa = at * 72.0f;
    s.ring(118.5f, 3, sa - 14, sa + 14, GOLD, 255, true);

    for (int i = 0; i < RING_ITEMS; i++) {
        const float a = i * 72 * 0.017453293f;
        const float x = 120 + 92 * sinf(a), y = 120 - 92 * cosf(a);
        const bool sel = i == at;
        const float r = sel ? 22 : 18;
        s.disc(x, y, r, sel ? GOLD : INK2);
        if (!sel) s.ringAt(x, y, r, 1.5f, 0, 360, CREAM, opa(0.3f));
        const gfx::Icon *ic = nullptr;
        switch ((RingItem)i) {
            case RingItem::PlayMode:  ic = modeIcon(pv.playMode, sel ? 24 : 20); break;
            case RingItem::Timer:     ic = sel ? &gfx::icon_timer_24 : &gfx::icon_timer_20; break;
            case RingItem::Bluetooth: ic = sel ? &gfx::icon_bt_24 : &gfx::icon_bt_20; break;
            case RingItem::Settings:  ic = sel ? &gfx::icon_settings_24 : &gfx::icon_settings_20; break;
            case RingItem::Songs:     ic = sel ? &gfx::icon_songs_24 : &gfx::icon_songs_20; break;
        }
        s.icon(*ic, x, y, sel ? INK : CREAM);
        if ((RingItem)i == RingItem::Timer && t.active())
            s.ringAt(x, y, r + 4, 3, 0, t.waiting() ? 360 : fmaxf(2, timerFraction(t) * 360), phaseColor(t.phase()));
        if ((RingItem)i == RingItem::Bluetooth && !pv.connected)
            s.disc(x + r * 0.7f, y - r * 0.7f, 4, FOCUS);
    }

    const char *name = "", *hint = "push: open";
    char val[100] = "", clock[12];
    switch (nav.ringItem()) {
        case RingItem::PlayMode: {
            static const char *const MODES[] = {"Normal", "Shuffle", "Repeat all", "Repeat one"};
            name = "Play mode";
            copyText(val, sizeof(val), MODES[pv.playMode & 3]);
            hint = "push: change";
            break;
        }
        case RingItem::Timer:
            name = "Timer";
            mmss(clock, sizeof(clock), t.remainingSec());
            if (!t.active()) snprintf(val, sizeof(val), "%d min focus", t.config().focusMin);
            else if (t.waiting()) copyText(val, sizeof(val), "Focus ready");
            else snprintf(val, sizeof(val), "%s %s", t.phase() == Pomodoro::Phase::Focus ? "Focus"
                          : t.phase() == Pomodoro::Phase::ShortBreak ? "Break" : "Long break", clock);
            break;
        case RingItem::Bluetooth:
            name = "Bluetooth";
            copyText(val, sizeof(val), pv.connected ? pv.speaker : "Not connected");
            break;
        case RingItem::Settings:
            name = "Settings";
            copyText(val, sizeof(val), "Timer, battery");
            break;
        case RingItem::Songs:
            name = "Songs";
            hint = "push: browse";
            copyText(val, sizeof(val), pv.playlist);
            break;
    }
    if (pv.hasBattery) {
        char lvl[12];
        if (pv.charging) copyText(lvl, sizeof(lvl), "charging");
        else snprintf(lvl, sizeof(lvl), "%d%%", pv.battery);
        const float w = Scene::textWidth(lvl, font_mono_12), left = 120 - (22 + 6 + w) / 2;
        battery(pv, left + 11, 78);
        s.text(left + 28 + w / 2, 78, lvl, font_mono_12,
               !pv.charging && pv.battery <= LOW_BATTERY ? FOCUS : DIM);
    }
    char cut[100];
    fit(cut, sizeof(cut), val, font_mono_14, 132);
    s.text(120, 106, name, font_serif_24, CREAM);
    s.text(120, 136, cut, font_mono_14, GOLD);
    s.text(120, 166, hint, font_mono_12, DIM);
}

// ── Lists ───────────────────────────────────────────────────

static const char *settingName(TimerSetting t) {
    switch (t) {
        case TimerSetting::FocusLength:   return "Focus length";
        case TimerSetting::ShortBreak:    return "Short break";
        case TimerSetting::LongBreak:     return "Long break";
        case TimerSetting::LongEvery:     return "Long break after";
        case TimerSetting::BreakMusic:    return "Music in breaks";
        case TimerSetting::FocusPlaylist: return "Focus playlist";
        case TimerSetting::Chime:         return "Chime";
    }
    return "";
}

static void settingText(TimerSetting t, int v, RowSource &rows, char *out, size_t n) {
    switch (t) {
        case TimerSetting::FocusLength:
        case TimerSetting::ShortBreak:
        case TimerSetting::LongBreak:     snprintf(out, n, "%d min", v); break;
        case TimerSetting::LongEvery:     snprintf(out, n, "%d sessions", v); break;
        case TimerSetting::BreakMusic:    snprintf(out, n, "%s", v ? "Pause" : "Keep playing"); break;
        case TimerSetting::FocusPlaylist: snprintf(out, n, "%s", v > 0 ? rows.playlistName(v) : "None"); break;
        case TimerSetting::Chime:         snprintf(out, n, "%s", v ? "On" : "Off"); break;
    }
}

void RingView::list(const RingNav &nav, RowSource &rows) {
    const UiScreen scr = nav.screen();
    const int n = nav.rowCount(), at = nav.cursor();
    for (int r = 100; r >= 40; r -= 20) s.ring(r, 1, 0, 360, CREAM, opa(0.045f));   // grooves

    char head[80], buf[80];
    const char *hint = "push: open";
    switch (scr) {
        case UiScreen::Playlists: copyText(head, sizeof(head), "PLAYLISTS"); break;
        case UiScreen::Songs:
            copyText(head, sizeof(head), rows.playlistName(nav.browsePlaylist()));
            upper(head);
            hint = "push: play";
            break;
        case UiScreen::Bluetooth: copyText(head, sizeof(head), "BLUETOOTH"); hint = "push: connect"; break;
        case UiScreen::Settings:  copyText(head, sizeof(head), "SETTINGS"); break;
        default:                  copyText(head, sizeof(head), "TIMER"); hint = "push: edit"; break;
    }
    fit(buf, sizeof(buf), head, font_mono_12, 110);
    s.text(120, 22, buf, font_mono_12, CREAM, 255, 1);

    if (n == 0) {
        const bool bt = scr == UiScreen::Bluetooth;
        s.text(120, 112, bt ? "Searching" : "No songs found", font_serif_16, CREAM);
        s.text(120, 134, bt ? "turn on pairing mode" : "check the SD card", font_mono_12, DIM);
        return;
    }
    snprintf(buf, sizeof(buf), "%d / %d", at + 1, n);
    s.text(120, 38, buf, font_mono_12, DIM);

    auto fetch = [&](int i, RowSource::Row &r) {
        r.title[0] = r.sub[0] = 0;
        r.current = false;
        if (scr == UiScreen::TimerSettings) {
            copyText(r.title, sizeof(r.title), settingName((TimerSetting)i));
            settingText((TimerSetting)i, nav.settingValue((TimerSetting)i), rows, r.sub, sizeof(r.sub));
        } else if (scr == UiScreen::Settings) {
            if ((SettingsRow)i == SettingsRow::Timer) {
                copyText(r.title, sizeof(r.title), "Timer");
                copyText(r.sub, sizeof(r.sub), "lengths, break music");
            } else {
                rows.row(scr, 0, i, r);
            }
        } else {
            rows.row(scr, nav.browsePlaylist(), i, r);
        }
    };

    static RowSource::Row row;      // 240 bytes, off the task's stack
    fetch(at, row);
    const bool edit = nav.editing();
    const bool opens = scr == UiScreen::Settings && (SettingsRow)at == SettingsRow::Timer;
    if (scr == UiScreen::Settings && !opens) hint = "";
    if (scr == UiScreen::Bluetooth && row.current) hint = "";

    // The plate
    s.rrect(22, 86, 196, 68, 14, GOLD, opa(edit ? 0.24f : 0.12f), GOLD, edit ? 3 : 1.5f, 255);
    static char l1[160], l2[160];
    const int lines = wrapTwo(l1, l2, sizeof(l1), row.title, font_serif_16, 170);
    char sub[80];
    if (edit) settingText((TimerSetting)at, nav.editValue(), rows, row.sub, sizeof(row.sub));
    fit(sub, sizeof(sub), row.sub, edit ? font_mono_14 : font_mono_12, edit ? 140 : 170);
    // No second line of text known: the title moves to the middle
    const float down = sub[0] ? 0 : 9;
    if (lines == 2) {
        s.text(120, 103 + down, l1, font_serif_16, CREAM);
        s.text(120, 121 + down, l2, font_serif_16, CREAM);
    } else {
        s.text(120, 110 + down, l1, font_serif_16, CREAM);
    }
    const float sy = lines == 2 ? 141 : 134;
    if (edit) {
        const float w = Scene::textWidth(sub, font_mono_14);
        s.text(120, sy, sub, font_mono_14, GOLD);
        s.triangle(120 - w / 2 - 12, sy, -1, 5, GOLD);
        s.triangle(120 + w / 2 + 12, sy, 1, 5, GOLD);
    } else {
        s.text(120, sy, sub, font_mono_12, opens ? GOLD : DIM);
    }
    if (row.current) s.disc(22, 120, 5, GOLD);
    if (opens) s.triangle(204, 120, 1, 5, GOLD);

    // The rows above and below
    for (int d = -1; d <= 1; d += 2) {
        if (at + d < 0 || at + d >= n) continue;
        fetch(at + d, row);
        fit(l1, sizeof(l1), row.title, font_serif_14, 150);
        s.text(120, d < 0 ? 62 : 178, l1, font_serif_14, row.current ? GOLD : CREAM, opa(0.6f));
    }

    // Position in the list, round the rim
    const float a0 = 215, span = 290;
    s.ring(116, 2, a0, a0 + span, CREAM, opa(0.18f));
    const float ta = a0 + (n > 1 ? (float)at / (n - 1) : 0.5f) * span;
    s.ring(116, 6, ta - 4, ta + 4, CREAM, 255, true);

    if (edit) {
        s.text(120, 208, "push: save", font_mono_12, DIM);
        s.text(120, 223, "hold: cancel", font_mono_12, DIM);
    } else {
        s.text(120, 214, hint, font_mono_12, DIM);
    }
}

// ── Timer ───────────────────────────────────────────────────

void RingView::timer(const RingNav &nav, const PlayerView &pv, uint32_t now) {
    const Pomodoro &t = nav.timer();
    for (int r = 80; r >= 40; r -= 20) s.ring(r, 1, 0, 360, CREAM, opa(0.04f));
    s.ring(118.5f, 2, 0, 360, CREAM, opa(0.14f));
    s.ring(118.5f, 2, 0, songFraction(pv) * 360, GOLD);
    s.ring(108, 9, 0, 360, CREAM, opa(0.10f));
    char buf[40];

    if (!t.active()) {
        const int m = t.config().focusMin;
        s.ring(108, 9, 0, m * 6, FOCUS);
        s.ticks(CREAM);
        s.text(200, 120, "15", font_mono_12, DIM);
        s.text(120, 200, "30", font_mono_12, DIM);
        s.text(40, 120, "45", font_mono_12, DIM);
        s.text(120, 40, "60", font_mono_12, DIM);
        const float a = m * 6 * 0.017453293f;
        const float hx = 120 + 108 * sinf(a), hy = 120 - 108 * cosf(a);
        s.disc(hx, hy, 10, INK);
        s.disc(hx, hy, 8, CREAM);
        s.disc(hx, hy, 3, FOCUS);
        s.text(120, 72, "FOCUS", font_mono_14, FOCUS, 255, 2);
        snprintf(buf, sizeof(buf), "%d", m);
        s.text(120, 110, buf, font_serif_48, CREAM);
        s.text(120, 140, "minutes", font_mono_12, DIM);
        s.text(120, 162, "push: start", font_mono_14, CREAM);
        snprintf(buf, sizeof(buf), "breaks %d \xC2\xB7 %d", t.config().shortMin, t.config().longMin);
        s.text(120, 181, buf, font_mono_12, DIM);
        return;
    }

    const lv_color_t c = phaseColor(t.phase());
    if (t.waiting()) s.ring(108, 9, 0, 360, c, (now / 500) % 2 ? opa(0.35f) : 255);
    else s.ring(108, 9, 0, fmaxf(1, timerFraction(t) * 360), c);

    const bool live = t.running() || t.waiting();
    char name[20];
    const int session = t.sessionsDone() + 1 < t.config().every ? t.sessionsDone() + 1 : t.config().every;
    if (t.phase() == Pomodoro::Phase::Focus) snprintf(name, sizeof(name), "FOCUS %d/%d", session, t.config().every);
    else copyText(name, sizeof(name), t.phase() == Pomodoro::Phase::ShortBreak ? "SHORT BREAK" : "LONG BREAK");
    if (t.waiting()) snprintf(buf, sizeof(buf), "READY: %s", name);
    else snprintf(buf, sizeof(buf), "%s%s", name, t.running() ? "" : " \xC2\xB7 PAUSED");
    s.text(120, 74, buf, font_mono_14, live ? c : CREAM, 255, 1);
    mmss(buf, sizeof(buf), t.remainingSec());
    s.text(120, 118, buf, font_serif_48, live ? CREAM : DIM);
    pips(nav, 152, 5, 17, false);

    const char *what = "";
    switch (nav.timerAction()) {
        case TimerAction::Pause:
            what = t.waiting() ? "push: start focus" : t.running() ? "push: pause" : "push: resume";
            break;
        case TimerAction::Skip:  what = "push: skip phase"; break;
        case TimerAction::End:   what = nav.confirmingEnd() ? "push again: end" : "push: end timer"; break;
        case TimerAction::Music: what = pv.playing ? "push: pause music" : "push: play music"; break;
    }
    s.text(120, 182, what, font_mono_14, nav.confirmingEnd() ? FOCUS : CREAM);
    if (nav.actionArrows()) {
        const float w = Scene::textWidth(what, font_mono_14);
        s.triangle(120 - w / 2 - 12, 182, -1, 5, DIM);
        s.triangle(120 + w / 2 + 12, 182, 1, 5, DIM);
    }
    if (pv.hasSong) {
        fit(buf, sizeof(buf), pv.title, font_mono_12, 96);
        s.text(120, 206, buf, font_mono_12, pv.playing ? GOLD : DIM);
    }
}

// ── Alert ───────────────────────────────────────────────────

void RingView::alert(const RingNav &nav, uint32_t now) {
    const Pomodoro &t = nav.timer();
    const bool done = nav.alert() == RingNav::AlertKind::FocusDone;
    const bool bright = ((now - nav.alertSince()) / 600) % 2 == 0;
    const lv_color_t c = done ? phaseColor(t.phase()) : FOCUS;
    s.ring(111, 14, 0, 360, c, bright ? 255 : opa(0.3f));
    char buf[40];

    const char *snd = "chime played";
    if (nav.alertSound() == RingNav::AlertSound::NoSpeaker) snd = "no speaker";
    else if (nav.alertSound() == RingNav::AlertSound::Off) snd = "chime off";
    const lv_color_t sc = nav.alertSound() == RingNav::AlertSound::NoSpeaker ? FOCUS : DIM;

    if (done) {
        s.text(120, 66, "FOCUS DONE", font_mono_14, c, 255, 2);
        mmss(buf, sizeof(buf), t.remainingSec());
        s.text(120, 112, buf, font_serif_48, CREAM);
        s.text(120, 148, t.phase() == Pomodoro::Phase::LongBreak ? "long break running" : "short break running",
               font_mono_14, CREAM);
        snprintf(buf, sizeof(buf), "%d of %d focus done", t.sessionsDone(), t.config().every);
        s.text(120, 172, buf, font_mono_12, DIM);
        s.text(120, 192, snd, font_mono_12, sc);
    } else {
        s.text(120, 66, "BREAK OVER", font_mono_14, FOCUS, 255, 2);
        s.text(120, 112, "Focus", font_serif_48, FOCUS);
        snprintf(buf, sizeof(buf), "session %d of %d", t.sessionsDone() + 1, t.config().every);
        s.text(120, 148, buf, font_mono_14, CREAM);
        s.rrect(62, 160, 116, 26, 13, FOCUS, 255);
        s.text(120, 173.5f, "push: start", font_mono_14, INK);
        s.text(120, 204, snd, font_mono_12, sc);
    }
}
