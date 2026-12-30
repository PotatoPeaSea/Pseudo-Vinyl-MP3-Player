#pragma once
#include <stdint.h>
#include "../timer/pomodoro.h"

/**
 * What the five controls do on every screen. The spec is
 * docs/ui-mocks/a-ring.html; the rule is
 *
 *   turn moves, push does, hold goes back one level (on the record it opens
 *   the ring), NEXT and PREV always change the track and nothing else.
 *
 * Pure logic: no LVGL, Arduino or drivers. Everything it needs from the
 * player comes through RingHost, so the same code runs in the tests on a PC
 * (firmware/test/host). UI task only.
 */

enum class UiScreen : uint8_t {
    Record, Ring, Timer, Playlists, Songs, Bluetooth, Settings, TimerSettings,
};

enum class UiInput : uint8_t { TurnRight, TurnLeft, Push, Hold, Next, Prev };

enum class RingItem : uint8_t { PlayMode, Timer, Bluetooth, Settings, Songs };
static const int RING_ITEMS = 5;

enum class TimerAction : uint8_t { Pause, Skip, End, Music };
static const int TIMER_ACTIONS = 4;

/// Rows of the timer settings list, in order
enum class TimerSetting : uint8_t {
    FocusLength, ShortBreak, LongBreak, LongEvery, BreakMusic, FocusPlaylist, Chime,
};
static const int TIMER_SETTINGS = 7;

/// Rows of the settings list
enum class SettingsRow : uint8_t { Timer, Battery, About };
static const int SETTINGS_ROWS = 3;

struct UiConfig {
    Pomodoro::Config timer;
    bool pauseInBreaks = false;
    bool chime = true;
    int focusPlaylist = 0;      // playlist index, 0 = none
};

class RingHost {
public:
    virtual ~RingHost() {}
    /// Audio can reach the speaker, or would as soon as something plays
    virtual bool speakerReady() = 0;
    virtual bool isPlaying() = 0;
    virtual void playPause() = 0;       // starts something if nothing is loaded
    virtual void pauseMusic() = 0;
    virtual void resumeMusic() = 0;
    virtual void skipTrack(int dir) = 0;
    virtual void stepVolume(int dir) = 0;
    virtual void volumeSettled() = 0;   // the volume ring has closed
    virtual void cyclePlayMode() = 0;

    virtual int playlistCount() = 0;
    virtual int songCount(int playlist) = 0;
    virtual int currentPlaylist() = 0;  // -1 = none
    virtual int currentSong() = 0;      // index in it, -1 = none
    virtual void playSong(int playlist, int index) = 0;

    virtual int btRowCount() = 0;
    virtual int btCurrentRow() = 0;     // the chosen speaker
    virtual void btPush(int row) = 0;   // connect to it

    /// Returns false if nothing will be heard. thenPause: the host pauses the
    /// music itself once the chime is over.
    virtual bool chime(bool focusDone, bool thenPause) = 0;
    /// config() changed and should be stored (called per detent)
    virtual void configChanged() = 0;
};

class RingNav {
public:
    enum class AlertKind : uint8_t { None, FocusDone, BreakDone };
    enum class AlertSound : uint8_t { Played, NoSpeaker, Off };

    explicit RingNav(RingHost &h) : host(h) {}

    void setConfig(const UiConfig &c);
    const UiConfig &config() const { return cfg; }

    /// atMs: when the control was used (turn speed is measured from it)
    void input(UiInput in, uint32_t atMs);
    /// Runs the timer and the timeouts; call every UI tick
    void tick(uint32_t now);

    /// The timer across a restart. Opens its screen if there is one to show.
    struct Saved {
        Pomodoro::Saved timer;
        bool pausedByTimer;
    };
    Saved save() const { return {pomo.save(), pausedByTimer}; }
    void restore(const Saved &s);

    // ── For drawing ─────────────────────────────────────────
    UiScreen screen() const { return scr; }
    const Pomodoro &timer() const { return pomo; }
    AlertKind alert() const { return alertKind; }
    AlertSound alertSound() const { return sound; }
    uint32_t alertSince() const { return alertAt; }
    RingItem ringItem() const { return (RingItem)ringIdx; }
    TimerAction timerAction() const { return (TimerAction)act; }
    bool actionArrows() const { return act != 0 || actArmed; }
    bool confirmingEnd() const { return confirmEnd; }
    bool volumeShown() const { return volShown; }
    int browsePlaylist() const { return browsePl; }
    /// Row under the plate of the list on screen, and how many rows it has
    int cursor() const;
    int rowCount() const;
    /// Editing a timer setting: the value is editValue(), stored on push
    bool editing() const { return edit; }
    int editValue() const { return editVal; }
    int settingValue(TimerSetting s) const;

    // ── Testing on hardware ─────────────────────────────────
    void jump(UiScreen s, uint32_t now);
    void showAlert(AlertKind k, uint32_t now);
    Pomodoro &timerForTest() { return pomo; }

private:
    void phaseEvent(Pomodoro::Event e, uint32_t now);
    void startFocus(bool fresh, uint32_t now);
    void breakMusic();
    void resumeFromBreak();
    void pushed(uint32_t now);
    void held();
    void turned(int dir, uint32_t at);
    int turnStep(int dir, uint32_t at);
    void setSettingValue(TimerSetting s, int v);
    int stepSetting(TimerSetting s, int v, int dir, int step) const;
    void moveCursor(int by);
    void clearAction();

    RingHost &host;
    UiConfig cfg;
    Pomodoro pomo;
    UiScreen scr = UiScreen::Record;
    int ringIdx = 0;
    int cur[8] = {0};           // one cursor per screen
    int browsePl = 0;
    bool edit = false;
    int editVal = 0;
    int act = 0;
    bool actArmed = false, confirmEnd = false;
    uint32_t actAt = 0;
    bool volShown = false;
    uint32_t volAt = 0;
    bool pausedByTimer = false;
    AlertKind alertKind = AlertKind::None;
    AlertSound sound = AlertSound::Played;
    uint32_t alertAt = 0;
    uint32_t lastTurn = 0;
    int lastDir = 0, fastTurns = 0;
};
