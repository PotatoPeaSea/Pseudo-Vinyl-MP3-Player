#pragma once
#include <lvgl.h>
#include "icons.h"

/**
 * One LVGL object that draws a list of shapes.
 *
 * Each UI tick the view describes the whole screen again (begin(), add
 * shapes back to front, commit()). commit() compares the list with the
 * previous one and invalidates only the rectangles that differ, so a tick on
 * which nothing changed costs no drawing, and moving a highlight redraws two
 * circles and a line of text. There are no widgets to build or delete when
 * the screen changes, hence no blank frame and no heap traffic; the two lists
 * (about 13 KB together) are allocated once from LVGL's heap, which is PSRAM.
 *
 * UI task only.
 */
class Scene {
public:
    /// Create the drawing object on the active screen
    void init(lv_color_t background);

    void begin();
    void commit();

    // Shapes: same coordinates and angles as ui/gfx.h
    void record(const uint16_t *tex, uint16_t texVersion, int angle10, lv_color_t dimTo, uint8_t dim);
    void ring(float r, float w, float a0, float a1, lv_color_t col, uint8_t opa = 255, bool caps = false);
    void ringAt(float cx, float cy, float r, float w, float a0, float a1, lv_color_t col,
                uint8_t opa = 255, bool caps = false);
    void disc(float cx, float cy, float r, lv_color_t col, uint8_t opa = 255);
    void rrect(float x, float y, float w, float h, float r, lv_color_t fill, uint8_t fillOpa,
               lv_color_t stroke = lv_color_t(), float sw = 0, uint8_t strokeOpa = 0);
    void triangle(float x, float y, int dir, float s, lv_color_t col);
    void ticks(lv_color_t col);
    void icon(const gfx::Icon &ic, float cx, float cy, lv_color_t col, uint8_t opa = 255);

    /// One line of text centred on (cx, cy)
    void text(float cx, float cy, const char *s, const lv_font_t &font, lv_color_t col,
              uint8_t opa = 255, int letterSpace = 0);
    /// Text starting at x, cut off outside clipX0..clipX1 (scrolling titles)
    void textClipped(int x, float cy, const char *s, const lv_font_t &font, lv_color_t col,
                     int clipX0, int clipX1);

    static int textWidth(const char *s, const lv_font_t &font, int letterSpace = 0);

    /// Shapes or text dropped because a list was full (a bug if not 0)
    uint16_t overflows() const { return lost; }

private:
    enum Type : uint8_t { RECORD, RING, DISC, RRECT, TRIANGLE, TICKS, ICON, TEXT };
    struct Op {
        Type type;
        uint8_t opa, opa2, flag;
        uint16_t text;          // offset into pool, TEXT only
        uint16_t version;
        lv_area_t box;          // everything the shape can touch
        lv_color_t col, col2;
        float p[7];
        const void *ptr;
    };
    static const int MAX_OPS = 72;
    static const int POOL = 2048;
    struct List {
        Op ops[MAX_OPS];
        char pool[POOL];
        int count;
        int used;
    };

    Op *add(Type type, float x0, float y0, float x1, float y1);
    static void drawCb(lv_event_t *e);
    void draw(lv_draw_ctx_t *d);
    void invalidate(const lv_area_t &a);

    lv_obj_t *obj = nullptr;
    List *cur = nullptr;    // on screen
    List *next = nullptr;   // being described
    lv_color_t bg;
    uint16_t lost = 0;
};
