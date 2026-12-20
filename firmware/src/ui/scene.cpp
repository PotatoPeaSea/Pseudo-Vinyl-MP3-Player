#include "scene.h"
#include "gfx.h"
#include "fonts/fonts.h"
#include <math.h>
#include <string.h>

static const float CX = 120, CY = 120;

// ── Setup ───────────────────────────────────────────────────

void Scene::init(lv_color_t background) {
    bg = background;
    cur = (List *)lv_mem_alloc(sizeof(List));
    next = (List *)lv_mem_alloc(sizeof(List));
    LV_ASSERT_MALLOC(cur);
    LV_ASSERT_MALLOC(next);
    memset(cur, 0, sizeof(List));
    memset(next, 0, sizeof(List));

    // The screen object itself: opaque background, then our shapes
    obj = lv_scr_act();
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_bg_color(obj, bg, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(obj, drawCb, LV_EVENT_DRAW_MAIN, this);
    lv_obj_invalidate(obj);
}

void Scene::begin() {
    next->count = 0;
    next->used = 0;
}

Scene::Op *Scene::add(Type type, float x0, float y0, float x1, float y1) {
    if (next->count >= MAX_OPS) {
        lost++;
        return nullptr;
    }
    Op *o = &next->ops[next->count++];
    memset(o, 0, sizeof(Op));   // padding too: lists are compared with memcmp
    o->type = type;
    o->box.x1 = (lv_coord_t)floorf(x0);
    o->box.y1 = (lv_coord_t)floorf(y0);
    o->box.x2 = (lv_coord_t)ceilf(x1);
    o->box.y2 = (lv_coord_t)ceilf(y1);
    return o;
}

// ── Shapes ──────────────────────────────────────────────────

void Scene::record(const uint16_t *tex, uint16_t texVersion, int angle10, lv_color_t dimTo, uint8_t dim) {
    Op *o = add(RECORD, CX - gfx::RECORD_R, CY - gfx::RECORD_R, CX + gfx::RECORD_R, CY + gfx::RECORD_R);
    if (!o) return;
    o->ptr = tex;
    o->version = texVersion;
    o->p[0] = angle10;
    o->col = dimTo;
    o->opa = dim;
}

// Box around an arc: its two ends plus every quarter point it passes
static void arcBox(float cx, float cy, float r, float w, float a0, float a1, float *b) {
    b[0] = b[1] = 1e6f;
    b[2] = b[3] = -1e6f;
    auto take = [&](float a) {
        const float x = cx + r * sinf(a * 0.017453293f), y = cy - r * cosf(a * 0.017453293f);
        if (x < b[0]) b[0] = x;
        if (y < b[1]) b[1] = y;
        if (x > b[2]) b[2] = x;
        if (y > b[3]) b[3] = y;
    };
    take(a0);
    take(a1);
    for (int q = (int)ceilf(a0 / 90); q * 90 < a1; q++) take(q * 90);
    const float pad = w / 2 + 1.5f;
    b[0] -= pad; b[1] -= pad; b[2] += pad; b[3] += pad;
}

void Scene::ring(float r, float w, float a0, float a1, lv_color_t col, uint8_t opa, bool caps) {
    ringAt(CX, CY, r, w, a0, a1, col, opa, caps);
}

void Scene::ringAt(float cx, float cy, float r, float w, float a0, float a1, lv_color_t col,
                   uint8_t opa, bool caps) {
    if (a1 - a0 <= 0.01f) return;
    float b[4];
    arcBox(cx, cy, r, w, a0, a1, b);
    Op *o = add(RING, b[0], b[1], b[2], b[3]);
    if (!o) return;
    o->p[0] = cx; o->p[1] = cy; o->p[2] = r; o->p[3] = w; o->p[4] = a0; o->p[5] = a1;
    o->col = col;
    o->opa = opa;
    o->flag = caps;
}

void Scene::disc(float cx, float cy, float r, lv_color_t col, uint8_t opa) {
    Op *o = add(DISC, cx - r - 1, cy - r - 1, cx + r + 1, cy + r + 1);
    if (!o) return;
    o->p[0] = cx; o->p[1] = cy; o->p[2] = r;
    o->col = col;
    o->opa = opa;
}

void Scene::rrect(float x, float y, float w, float h, float r, lv_color_t fill, uint8_t fillOpa,
                  lv_color_t stroke, float sw, uint8_t strokeOpa) {
    const float pad = sw / 2 + 1;
    Op *o = add(RRECT, x - pad, y - pad, x + w + pad, y + h + pad);
    if (!o) return;
    o->p[0] = x; o->p[1] = y; o->p[2] = w; o->p[3] = h; o->p[4] = r; o->p[5] = sw;
    o->col = fill;
    o->col2 = stroke;
    o->opa = fillOpa;
    o->opa2 = strokeOpa;
}

void Scene::triangle(float x, float y, int dir, float s, lv_color_t col) {
    Op *o = add(TRIANGLE, x - s / 2 - 1, y - s - 1, x + s / 2 + 1, y + s + 1);
    if (!o) return;
    o->p[0] = x; o->p[1] = y; o->p[2] = s;
    o->flag = dir > 0;
    o->col = col;
}

void Scene::ticks(lv_color_t col) {
    Op *o = add(TICKS, CX - 101, CY - 101, CX + 101, CY + 101);
    if (o) o->col = col;
}

void Scene::icon(const gfx::Icon &ic, float cx, float cy, lv_color_t col, uint8_t opa) {
    const int x = (int)lroundf(cx), y = (int)lroundf(cy);
    Op *o = add(ICON, x - ic.size / 2, y - ic.size / 2, x + ic.size / 2 + 1, y + ic.size / 2 + 1);
    if (!o) return;
    o->p[0] = x; o->p[1] = y;
    o->ptr = &ic;
    o->col = col;
    o->opa = opa;
}

// ── Text ────────────────────────────────────────────────────

int Scene::textWidth(const char *s, const lv_font_t &font, int letterSpace) {
    lv_point_t sz;
    lv_txt_get_size(&sz, s, &font, letterSpace, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
    return sz.x;
}

// Distance from the vertical middle of a line (SVG's "central" baseline, as
// the mock uses) down to the letter baseline, from the fonts' own metrics.
static float middleToBaseline(const lv_font_t &f) {
    if (&f == &font_mono_12) return 0.341f * 12;
    if (&f == &font_mono_14) return 0.341f * 14;
    if (&f == &font_serif_14) return 0.3615f * 14;
    if (&f == &font_serif_16) return 0.3615f * 16;
    if (&f == &font_serif_24) return 0.3615f * 24;
    if (&f == &font_serif_48) return 0.3615f * 48;
    return (f.line_height - f.base_line) / 2.0f;
}

void Scene::text(float cx, float cy, const char *s, const lv_font_t &font, lv_color_t col,
                 uint8_t opa, int letterSpace) {
    if (!s || !*s) return;
    const int w = textWidth(s, font, letterSpace);
    const int x = (int)lroundf(cx - w / 2.0f);
    const int n = next->count;
    textClipped(x, cy, s, font, col, x - 2, x + w + 2);
    if (next->count == n) return;
    next->ops[n].opa = opa;
    next->ops[n].flag = letterSpace;
}

void Scene::textClipped(int x, float cy, const char *s, const lv_font_t &font, lv_color_t col,
                        int clipX0, int clipX1) {
    if (!s || !*s) return;
    const int len = strlen(s) + 1;
    if (next->used + len > POOL) {
        lost++;
        return;
    }
    const int y = (int)lroundf(cy + middleToBaseline(font)) - (font.line_height - font.base_line);
    Op *o = add(TEXT, clipX0, y - 2, clipX1, y + font.line_height + 2);
    if (!o) return;
    o->text = next->used;
    memcpy(next->pool + next->used, s, len);
    next->used += len;
    o->p[0] = x; o->p[1] = y;
    o->ptr = &font;
    o->col = col;
    o->opa = 255;
}

// ── Compare and invalidate ──────────────────────────────────

void Scene::invalidate(const lv_area_t &a) {
    lv_obj_invalidate_area(obj, &a);
}

void Scene::commit() {
    const int n = next->count > cur->count ? next->count : cur->count;
    for (int i = 0; i < n; i++) {
        const Op *a = i < cur->count ? &cur->ops[i] : nullptr;
        const Op *b = i < next->count ? &next->ops[i] : nullptr;
        if (a && b) {
            if (a->type == TEXT && b->type == TEXT) {
                // Same text at another pool offset is still the same text
                Op c = *a;
                c.text = b->text;
                if (memcmp(&c, b, sizeof(Op)) == 0 &&
                    strcmp(cur->pool + a->text, next->pool + b->text) == 0) continue;
            } else if (memcmp(a, b, sizeof(Op)) == 0) {
                continue;
            } else if (a->type == RING && b->type == RING && a->opa == b->opa && a->flag == b->flag &&
                       a->col.full == b->col.full && memcmp(a->p, b->p, 4 * sizeof(float)) == 0) {
                // Only the ends moved: redraw what they swept over
                for (int k = 4; k < 6; k++) {
                    if (a->p[k] == b->p[k]) continue;
                    float bx[4];
                    arcBox(a->p[0], a->p[1], a->p[2], a->p[3],
                           fminf(a->p[k], b->p[k]), fmaxf(a->p[k], b->p[k]), bx);
                    lv_area_t s = {(lv_coord_t)floorf(bx[0]), (lv_coord_t)floorf(bx[1]),
                                   (lv_coord_t)ceilf(bx[2]), (lv_coord_t)ceilf(bx[3])};
                    invalidate(s);
                }
                continue;
            }
        }
        if (a) invalidate(a->box);
        if (b) invalidate(b->box);
    }
    List *t = cur;
    cur = next;
    next = t;
}

// ── Drawing ─────────────────────────────────────────────────

void Scene::drawCb(lv_event_t *e) {
    ((Scene *)lv_event_get_user_data(e))->draw(lv_event_get_draw_ctx(e));
}

void Scene::draw(lv_draw_ctx_t *d) {
    for (int i = 0; i < cur->count; i++) {
        const Op &o = cur->ops[i];
        lv_area_t clip;
        if (!_lv_area_intersect(&clip, d->clip_area, &o.box)) continue;
        const float *p = o.p;
        switch (o.type) {
            case RECORD:
                gfx::record(d, (const uint16_t *)o.ptr, (int)CX, (int)CY, (int)p[0], o.col, o.opa);
                break;
            case RING:
                gfx::ring(d, p[0], p[1], p[2], p[3], p[4], p[5], o.col, o.opa, o.flag);
                break;
            case DISC:
                gfx::disc(d, p[0], p[1], p[2], o.col, o.opa);
                break;
            case RRECT:
                gfx::rrect(d, p[0], p[1], p[2], p[3], p[4], o.col, o.opa, o.col2, p[5], o.opa2);
                break;
            case TRIANGLE:
                gfx::triangle(d, p[0], p[1], o.flag ? 1 : -1, p[2], o.col);
                break;
            case TICKS:
                gfx::dialTicks(d, CX, CY, o.col);
                break;
            case ICON:
                gfx::icon(d, *(const gfx::Icon *)o.ptr, (int)p[0], (int)p[1], o.col, o.opa);
                break;
            case TEXT: {
                const lv_font_t *font = (const lv_font_t *)o.ptr;
                lv_draw_label_dsc_t dsc;
                lv_draw_label_dsc_init(&dsc);
                dsc.font = font;
                dsc.color = o.col;
                // LVGL 8.4 applies a letter's opacity twice (to the glyph, then
                // to the blend), so hand it the square root
                dsc.opa = o.opa == 255 ? 255 : (lv_opa_t)sqrtf(o.opa * 255.0f);
                dsc.letter_space = o.flag;
                dsc.flag = LV_TEXT_FLAG_EXPAND;
                lv_area_t at = {(lv_coord_t)p[0], (lv_coord_t)p[1], (lv_coord_t)(p[0] + 2000),
                                (lv_coord_t)(p[1] + font->line_height)};
                const lv_area_t *was = d->clip_area;
                d->clip_area = &clip;   // keeps scrolling text inside its plate
                lv_draw_label(d, &dsc, &at, cur->pool + o.text, nullptr);
                d->clip_area = was;
                break;
            }
        }
    }
}
