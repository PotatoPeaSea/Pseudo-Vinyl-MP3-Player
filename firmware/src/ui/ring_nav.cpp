#include "ring_nav.h"

static const uint32_t VOLUME_SHOW_MS = 1500;
static const uint32_t ACTION_SHOW_MS = 4000;
// An input already on its way when an alert appears must not close it unseen
static const uint32_t ALERT_GUARD_MS = 400;

static int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static bool past(uint32_t now, uint32_t since, uint32_t ms) { return (int32_t)(now - since) > (int32_t)ms; }
static int wrapInt(int v, int n) { return n > 0 ? ((v % n) + n) % n : 0; }

void RingNav::setConfig(const UiConfig &c) {
    cfg = c;
    pomo.setConfig(cfg.timer);
}

void RingNav::restore(const Saved &s) {
    if (!s.timer.active) return;
    pomo.restore(s.timer);
    pausedByTimer = s.pausedByTimer;
    scr = UiScreen::Timer;
}

// ── Music and the timer ─────────────────────────────────────
// pausedByTimer remembers that the break stopped the music, so focus brings
// back only music the user had running. Any play/pause, track change or song
// choice by the user clears it.

void RingNav::resumeFromBreak() {
    if (!pausedByTimer) return;
    pausedByTimer = false;
    host.resumeMusic();
}

void RingNav::breakMusic() {
    if (!cfg.pauseInBreaks || !host.isPlaying()) return;
    pausedByTimer = true;
    host.pauseMusic();
}

void RingNav::startFocus(bool fresh, uint32_t now) {
    if (fresh) pomo.start(now);
    else pomo.startFocus(now);
    clearAction();

    const int pl = cfg.focusPlaylist;
    if (fresh && pl > 0 && pl < host.playlistCount() && host.songCount(pl) > 0) {
        pausedByTimer = false;
        // Already on that playlist: carry on instead of jumping to song 1
        if (host.currentPlaylist() != pl || host.currentSong() < 0) host.playSong(pl, 0);
        else if (!host.isPlaying()) host.resumeMusic();
        return;
    }
    resumeFromBreak();
}

void RingNav::phaseEvent(Pomodoro::Event e, uint32_t now) {
    if (e == Pomodoro::Event::None) return;
    const bool focusDone = e == Pomodoro::Event::FocusDone;
    const bool pause = focusDone && cfg.pauseInBreaks && host.isPlaying();
    bool heard = false;
    if (cfg.chime) heard = host.chime(focusDone, pause);
    if (pause) {
        pausedByTimer = true;
        if (!heard) host.pauseMusic();      // otherwise it fades out under the chime
    }
    alertKind = focusDone ? AlertKind::FocusDone : AlertKind::BreakDone;
    sound = !cfg.chime ? AlertSound::Off : heard ? AlertSound::Played : AlertSound::NoSpeaker;
    alertAt = now;
    clearAction();
}

// ── Ticking ─────────────────────────────────────────────────

void RingNav::clearAction() {
    act = 0;
    actArmed = confirmEnd = false;
}

void RingNav::tick(uint32_t now) {
    phaseEvent(pomo.tick(now), now);
    if (volShown && past(now, volAt, VOLUME_SHOW_MS)) {
        volShown = false;
        host.volumeSettled();
    }
    if ((act || actArmed) && past(now, actAt, ACTION_SHOW_MS)) clearAction();
}

// ── Lists ───────────────────────────────────────────────────

int RingNav::rowCount() const {
    switch (scr) {
        case UiScreen::Playlists:     return host.playlistCount();
        case UiScreen::Songs:         return host.songCount(browsePl);
        case UiScreen::Bluetooth:     return host.btRowCount();
        case UiScreen::Settings:      return SETTINGS_ROWS;
        case UiScreen::TimerSettings: return TIMER_SETTINGS;
        default:                      return 0;
    }
}

int RingNav::cursor() const {
    const int n = rowCount();
    return n ? clampInt(cur[(int)scr], 0, n - 1) : 0;
}

void RingNav::moveCursor(int by) {
    const int n = rowCount();
    if (n) cur[(int)scr] = clampInt(cursor() + by, 0, n - 1);
}

// Fast turning takes bigger steps: 5 rows below 60 ms per click, 2 below
// 130 ms. Five needs two fast clicks running, so one bounce can't jump.
int RingNav::turnStep(int dir, uint32_t at) {
    const uint32_t dt = at - lastTurn;
    if (dir != lastDir || dt >= 130) fastTurns = 0;
    else if (dt < 60) fastTurns++;
    const bool quick = dir == lastDir && dt < 130;
    lastTurn = at;
    lastDir = dir;
    return fastTurns >= 2 ? 5 : quick ? 2 : 1;
}

// ── Timer settings ──────────────────────────────────────────

int RingNav::settingValue(TimerSetting s) const {
    switch (s) {
        case TimerSetting::FocusLength:   return cfg.timer.focusMin;
        case TimerSetting::ShortBreak:    return cfg.timer.shortMin;
        case TimerSetting::LongBreak:     return cfg.timer.longMin;
        case TimerSetting::LongEvery:     return cfg.timer.every;
        case TimerSetting::BreakMusic:    return cfg.pauseInBreaks;
        case TimerSetting::FocusPlaylist: return cfg.focusPlaylist;
        case TimerSetting::Chime:         return cfg.chime;
    }
    return 0;
}

int RingNav::stepSetting(TimerSetting s, int v, int dir, int step) const {
    switch (s) {
        case TimerSetting::FocusLength:   return clampInt(v + dir * step, 5, 60);
        case TimerSetting::ShortBreak:    return clampInt(v + dir, 1, 15);
        case TimerSetting::LongBreak:     return clampInt(v + dir * 5, 5, 45);
        case TimerSetting::LongEvery:     return clampInt(v + dir, 2, 6);
        case TimerSetting::FocusPlaylist: return wrapInt(v + dir, host.playlistCount());
        default:                          return !v;
    }
}

void RingNav::setSettingValue(TimerSetting s, int v) {
    if (v == settingValue(s)) return;
    switch (s) {
        case TimerSetting::FocusLength:   cfg.timer.focusMin = v; break;
        case TimerSetting::ShortBreak:    cfg.timer.shortMin = v; break;
        case TimerSetting::LongBreak:     cfg.timer.longMin = v; break;
        case TimerSetting::LongEvery:     cfg.timer.every = v; break;
        case TimerSetting::BreakMusic:    cfg.pauseInBreaks = v; break;
        case TimerSetting::FocusPlaylist: cfg.focusPlaylist = v; break;
        case TimerSetting::Chime:         cfg.chime = v; break;
    }
    pomo.setConfig(cfg.timer);
    host.configChanged();
}

// ── Inputs ──────────────────────────────────────────────────

void RingNav::input(UiInput in, uint32_t at) {
    if (alertKind != AlertKind::None) {
        if ((int32_t)(at - alertAt) < (int32_t)ALERT_GUARD_MS) return;
        const bool go = alertKind == AlertKind::BreakDone && in == UiInput::Push && pomo.waiting();
        alertKind = AlertKind::None;
        if (go) startFocus(false, at);
        return;
    }
    switch (in) {
        case UiInput::Next:
        case UiInput::Prev:
            pausedByTimer = false;
            host.skipTrack(in == UiInput::Next ? 1 : -1);
            break;
        case UiInput::TurnRight: turned(1, at); break;
        case UiInput::TurnLeft:  turned(-1, at); break;
        case UiInput::Push:      pushed(at); break;
        case UiInput::Hold:      held(); break;
    }
}

void RingNav::turned(int dir, uint32_t at) {
    const int step = turnStep(dir, at);
    switch (scr) {
        case UiScreen::Record:
            if (!host.speakerReady()) return;   // the volume ring would not show
            host.stepVolume(dir);
            volShown = true;
            volAt = at;
            break;
        case UiScreen::Ring:
            ringIdx = wrapInt(ringIdx + dir, RING_ITEMS);
            break;
        case UiScreen::Timer:
            if (!pomo.active()) {
                setSettingValue(TimerSetting::FocusLength,
                                stepSetting(TimerSetting::FocusLength, cfg.timer.focusMin, dir, step));
            } else {
                act = wrapInt(act + dir, TIMER_ACTIONS);
                confirmEnd = false;
                actArmed = true;
                actAt = at;
            }
            break;
        case UiScreen::TimerSettings:
            if (edit) {
                editVal = stepSetting((TimerSetting)cursor(), editVal, dir, step);
                break;
            }
            moveCursor(dir);
            break;
        default:
            moveCursor(dir * (rowCount() > 30 ? step : 1));
            break;
    }
}

void RingNav::pushed(uint32_t now) {
    switch (scr) {
        case UiScreen::Record:
            if (!host.speakerReady()) {
                ringIdx = (int)RingItem::Bluetooth;     // hold goes back there
                cur[(int)UiScreen::Bluetooth] = host.btCurrentRow();
                scr = UiScreen::Bluetooth;
            } else {
                pausedByTimer = false;
                host.playPause();
            }
            break;

        case UiScreen::Ring:
            switch ((RingItem)ringIdx) {
                case RingItem::PlayMode:
                    host.cyclePlayMode();
                    break;
                case RingItem::Timer:
                    scr = UiScreen::Timer;
                    break;
                case RingItem::Bluetooth:
                    cur[(int)UiScreen::Bluetooth] = host.btCurrentRow();
                    scr = UiScreen::Bluetooth;
                    break;
                case RingItem::Settings:
                    scr = UiScreen::Settings;
                    break;
                case RingItem::Songs: {
                    const int pl = host.currentPlaylist();
                    cur[(int)UiScreen::Playlists] = pl > 0 ? pl : 0;
                    scr = UiScreen::Playlists;
                    break;
                }
            }
            break;

        case UiScreen::Timer:
            if (!pomo.active()) {
                startFocus(true, now);
                break;
            }
            actAt = now;
            switch ((TimerAction)act) {
                case TimerAction::Pause:
                    if (pomo.waiting()) startFocus(false, now);
                    else pomo.togglePause(now);
                    break;
                case TimerAction::Skip:
                    if (pomo.phase() == Pomodoro::Phase::Focus) {
                        pomo.skip(now);
                        breakMusic();
                    } else {
                        pomo.skip(now);
                        resumeFromBreak();
                    }
                    clearAction();
                    break;
                case TimerAction::End:
                    if (!confirmEnd) {
                        confirmEnd = true;
                        break;
                    }
                    pomo.end();
                    clearAction();
                    resumeFromBreak();
                    scr = UiScreen::Ring;
                    ringIdx = (int)RingItem::Timer;
                    break;
                case TimerAction::Music:
                    pausedByTimer = false;
                    host.playPause();
                    break;
            }
            break;

        case UiScreen::Playlists:
            if (!rowCount()) break;
            browsePl = cursor();
            cur[(int)UiScreen::Songs] =
                browsePl == host.currentPlaylist() && host.currentSong() >= 0 ? host.currentSong() : 0;
            scr = UiScreen::Songs;
            break;

        case UiScreen::Songs:
            if (!rowCount()) break;
            pausedByTimer = false;
            host.playSong(browsePl, cursor());
            scr = UiScreen::Record;
            break;

        case UiScreen::Bluetooth:
            if (rowCount()) host.btPush(cursor());
            break;

        case UiScreen::Settings:
            if ((SettingsRow)cursor() == SettingsRow::Timer) scr = UiScreen::TimerSettings;
            break;

        case UiScreen::TimerSettings: {
            const TimerSetting s = (TimerSetting)cursor();
            if (edit) setSettingValue(s, editVal);
            else editVal = settingValue(s);
            edit = !edit;
            break;
        }
    }
}

void RingNav::held() {
    switch (scr) {
        case UiScreen::Record:
            ringIdx = 0;
            scr = UiScreen::Ring;
            break;
        case UiScreen::Ring:
            scr = UiScreen::Record;
            break;
        case UiScreen::Timer:
            clearAction();
            ringIdx = (int)RingItem::Timer;
            scr = UiScreen::Ring;
            break;
        case UiScreen::Playlists:
            ringIdx = (int)RingItem::Songs;
            scr = UiScreen::Ring;
            break;
        case UiScreen::Songs:
            scr = UiScreen::Playlists;
            break;
        case UiScreen::Bluetooth:
            ringIdx = (int)RingItem::Bluetooth;
            scr = UiScreen::Ring;
            break;
        case UiScreen::Settings:
            ringIdx = (int)RingItem::Settings;
            scr = UiScreen::Ring;
            break;
        case UiScreen::TimerSettings:
            if (edit) edit = false;             // value unchanged
            else scr = UiScreen::Settings;
            break;
    }
}

// ── Testing on hardware ─────────────────────────────────────

void RingNav::jump(UiScreen s, uint32_t now) {
    (void)now;
    edit = false;
    clearAction();
    alertKind = AlertKind::None;
    scr = s;
}

void RingNav::showAlert(AlertKind k, uint32_t now) {
    alertKind = k;
    sound = AlertSound::Off;
    alertAt = now;
}
