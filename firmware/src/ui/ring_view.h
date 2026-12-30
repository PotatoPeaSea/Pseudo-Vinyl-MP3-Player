#pragma once
#include <stddef.h>
#include "ring_nav.h"
#include "scene.h"

/**
 * Draws the state of RingNav and the player. Geometry, colours and wording
 * follow docs/ui-mocks/a-ring.html. Called every UI tick; Scene works out
 * what changed. UI task only.
 */

/// What the player is doing, filled in by ui_manager.cpp every tick
struct PlayerView {
    bool connected = false;     // speaker linked
    bool ready = false;         // speakerReady(): false shows "waiting"
    bool playing = false;
    bool hasSong = false;
    const char *title = "";
    const char *artist = "";
    const char *playlist = "";  // the one playing
    uint32_t pos = 0, dur = 0;  // seconds; dur 0 = not known yet
    int volume = 0;             // percent
    int playMode = 0;           // 0 normal, 1 shuffle, 2 repeat all, 3 repeat one
    const char *speaker = "";   // the chosen speaker, "" = none yet
    bool hasBattery = false;    // measured on this board
    bool charging = false;
    int battery = -1;           // percent, -1 while charging
    const uint16_t *texture = nullptr;
    uint16_t textureVersion = 0;
    int angle10 = 0;
};

/// Text of list rows that RingNav does not know itself
class RowSource {
public:
    struct Row {
        char title[160];
        char sub[80];
        bool current;           // playing song, connected speaker
    };
    virtual ~RowSource() {}
    virtual void row(UiScreen s, int playlist, int index, Row &out) = 0;
    virtual const char *playlistName(int playlist) = 0;
};

class RingView {
public:
    void init();
    void draw(const RingNav &nav, const PlayerView &pv, RowSource &rows, uint32_t now);
    uint16_t overflows() const { return s.overflows(); }

private:
    void record(const RingNav &nav, const PlayerView &pv, uint32_t now);
    void waiting(const RingNav &nav, const PlayerView &pv, uint32_t now);
    void volume(const PlayerView &pv);
    void ringMenu(const RingNav &nav, const PlayerView &pv);
    void list(const RingNav &nav, RowSource &rows);
    void timer(const RingNav &nav, const PlayerView &pv, uint32_t now);
    void alert(const RingNav &nav, uint32_t now);
    void battery(const PlayerView &pv, float x, float y);
    void lowBattery(const PlayerView &pv);
    void timerPill(const RingNav &nav, float y, uint32_t now);
    void pips(const RingNav &nav, float y, float r, float gap, bool small);
    void title(const PlayerView &pv, uint32_t now);

    Scene s;
    // Title scrolling on the record
    char shownTitle[160] = "";
    int titleW = 0;
    uint32_t titleSince = 0;
};
