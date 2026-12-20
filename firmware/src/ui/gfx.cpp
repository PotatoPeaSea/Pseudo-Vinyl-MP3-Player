#include "gfx.h"
#include <math.h>

namespace gfx {

// ── Helpers ─────────────────────────────────────────────────

struct Target {
    lv_area_t clip;
    lv_color_t *origin;   // address of screen pixel (0, 0), may be out of range
    int stride;

    explicit Target(lv_draw_ctx_t *d) : clip(*d->clip_area) {
        stride = lv_area_get_width(d->buf_area);
        origin = (lv_color_t *)d->buf - (intptr_t)d->buf_area->y1 * stride - d->buf_area->x1;
    }
    lv_color_t *row(int y) const { return origin + (intptr_t)y * stride; }

    // Intersect the clip with a float box; false if nothing is left
    bool limit(float x0, float y0, float x1, float y1, lv_area_t &out) const {
        int ax = (int)floorf(x0), ay = (int)floorf(y0);
        int bx = (int)ceilf(x1) - 1, by = (int)ceilf(y1) - 1;
        out.x1 = ax > clip.x1 ? ax : clip.x1;
        out.y1 = ay > clip.y1 ? ay : clip.y1;
        out.x2 = bx < clip.x2 ? bx : clip.x2;
        out.y2 = by < clip.y2 ? by : clip.y2;
        return out.x1 <= out.x2 && out.y1 <= out.y2;
    }
};

static inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

static inline void put(lv_color_t *p, lv_color_t col, uint32_t a) {
    if (a >= 253) *p = col;
    else if (a > 2) *p = lv_color_mix(col, *p, a);
}

static const float DEG = 0.017453293f;

// ── Ring ────────────────────────────────────────────────────

void ring(lv_draw_ctx_t *d, float cx, float cy, float r, float w, float a0, float a1,
          lv_color_t col, uint8_t opa, bool roundCaps) {
    if (a1 - a0 <= 0.01f || opa == 0) return;
    Target t(d);
    const bool full = a1 - a0 >= 359.9f;
    const float Ro = r + w / 2 + 0.5f;         // coverage falls 1..0 up to here
    const float Ri = r - w / 2 - 0.5f;
    lv_area_t b;
    if (!t.limit(cx - Ro, cy - Ro, cx + Ro, cy + Ro, b)) return;

    const float s0 = sinf(a0 * DEG), c0 = -cosf(a0 * DEG);
    const float s1 = sinf(a1 * DEG), c1 = -cosf(a1 * DEG);
    const bool wide = a1 - a0 > 180;
    // Each end is a line through the centre, so it also shows on the far side
    // of the ring, where it means nothing. This direction (the middle of the
    // arc, or of the gap in a wide one) tells the two sides apart.
    const float mid = ((a0 + a1) / 2 + (wide ? 180 : 0)) * DEG;
    const float sm = sinf(mid), cm = -cosf(mid);
    const float capR = w / 2 + 0.5f;
    const float solidO = (Ro - 1) > 0 ? (Ro - 1) * (Ro - 1) : 0;
    const float solidI = Ri > -1 ? (Ri + 1) * (Ri + 1) : 0;

    for (int y = b.y1; y <= b.y2; y++) {
        const float dy = y + 0.5f - cy;
        const float oo = Ro * Ro - dy * dy;
        if (oo <= 0) continue;
        const float xo = sqrtf(oo);
        const float ii = Ri > 0 ? Ri * Ri - dy * dy : 0;
        const float xi = ii > 0 ? sqrtf(ii) : 0;
        lv_color_t *row = t.row(y);

        // Left part of the ring, then the right part (one run if no hole)
        for (int side = 0; side < 2; side++) {
            int x0, x1;
            if (side == 0) {
                x0 = (int)floorf(cx - xo);
                x1 = xi > 0 ? (int)ceilf(cx - xi) : (int)ceilf(cx + xo);
            } else {
                if (xi <= 0) break;
                x0 = (int)floorf(cx + xi);
                x1 = (int)ceilf(cx + xo);
            }
            if (x0 < b.x1) x0 = b.x1;
            if (x1 > b.x2) x1 = b.x2;
            for (int x = x0; x <= x1; x++) {
                const float dx = x + 0.5f - cx;
                const float r2 = dx * dx + dy * dy;
                float cov = 1;
                if (r2 > solidO || r2 < solidI) {
                    const float dist = sqrtf(r2);
                    cov = clamp01(Ro - dist);
                    const float in = clamp01(dist - Ri);
                    if (in < cov) cov = in;
                    if (cov <= 0) continue;
                }
                if (!full) {
                    const float e0 = clamp01(s0 * dy - c0 * dx + 0.5f);    // past the start
                    const float e1 = clamp01(c1 * dx - s1 * dy + 0.5f);    // before the end
                    float ang = wide ? (e0 > e1 ? e0 : e1) : (e0 < e1 ? e0 : e1);
                    if (dx * sm + dy * cm < -1) ang = wide ? 1 : 0;
                    cov *= ang;
                    if (roundCaps && ang < 1) {
                        const float ax = dx - r * s0, ay = dy - r * c0;
                        const float bx = dx - r * s1, by = dy - r * c1;
                        const float qa = ax * ax + ay * ay, qb = bx * bx + by * by;
                        const float q = qa < qb ? qa : qb;
                        if (q < capR * capR) {
                            const float cap = clamp01(capR - sqrtf(q));
                            if (cap > cov) cov = cap;
                        }
                    }
                }
                put(row + x, col, (uint32_t)(cov * opa + 0.5f));
            }
        }
    }
}

// ── Disc ────────────────────────────────────────────────────

void disc(lv_draw_ctx_t *d, float cx, float cy, float r, lv_color_t col, uint8_t opa) {
    Target t(d);
    const float Ro = r + 0.5f;
    lv_area_t b;
    if (!t.limit(cx - Ro, cy - Ro, cx + Ro, cy + Ro, b)) return;
    const float solid = r > 0.5f ? (r - 0.5f) * (r - 0.5f) : 0;
    for (int y = b.y1; y <= b.y2; y++) {
        const float dy = y + 0.5f - cy;
        const float oo = Ro * Ro - dy * dy;
        if (oo <= 0) continue;
        const float xo = sqrtf(oo);
        int x0 = (int)floorf(cx - xo), x1 = (int)ceilf(cx + xo);
        if (x0 < b.x1) x0 = b.x1;
        if (x1 > b.x2) x1 = b.x2;
        lv_color_t *row = t.row(y);
        for (int x = x0; x <= x1; x++) {
            const float dx = x + 0.5f - cx;
            const float r2 = dx * dx + dy * dy;
            const float cov = r2 <= solid ? 1 : clamp01(Ro - sqrtf(r2));
            put(row + x, col, (uint32_t)(cov * opa + 0.5f));
        }
    }
}

// ── Rounded rectangle ───────────────────────────────────────

void rrect(lv_draw_ctx_t *d, float x, float y, float w, float h, float r,
           lv_color_t fill, uint8_t fillOpa, lv_color_t stroke, float sw, uint8_t strokeOpa) {
    Target t(d);
    const float pad = sw / 2 + 0.5f;
    lv_area_t b;
    if (!t.limit(x - pad, y - pad, x + w + pad, y + h + pad, b)) return;
    const float mx = x + w / 2, my = y + h / 2;
    const float hx = w / 2 - r, hy = h / 2 - r;
    for (int py = b.y1; py <= b.y2; py++) {
        const float qy = fabsf(py + 0.5f - my) - hy;
        lv_color_t *row = t.row(py);
        for (int px = b.x1; px <= b.x2; px++) {
            const float qx = fabsf(px + 0.5f - mx) - hx;
            // Signed distance to the outline, negative inside
            float dist;
            if (qx > 0 && qy > 0) dist = sqrtf(qx * qx + qy * qy) - r;
            else dist = (qx > qy ? qx : qy) - r;
            if (dist >= pad) continue;
            if (fillOpa) put(row + px, fill, (uint32_t)(clamp01(0.5f - dist) * fillOpa + 0.5f));
            if (sw > 0) {
                const float e = fabsf(dist);
                if (e < pad) put(row + px, stroke, (uint32_t)(clamp01(pad - e) * strokeOpa + 0.5f));
            }
        }
    }
}

// ── Small shapes ────────────────────────────────────────────

void triangle(lv_draw_ctx_t *d, float x, float y, int dir, float s, lv_color_t col) {
    Target t(d);
    lv_area_t b;
    if (!t.limit(x - s / 2, y - s, x + s / 2, y + s, b)) return;
    for (int py = b.y1; py <= b.y2; py++) {
        lv_color_t *row = t.row(py);
        for (int px = b.x1; px <= b.x2; px++) {
            int hit = 0;   // 4x4 samples: the shape is only a few pixels
            for (int i = 0; i < 16; i++) {
                const float sx = px + ((i & 3) + 0.5f) / 4, sy = py + ((i >> 2) + 0.5f) / 4;
                const float along = dir > 0 ? (x + s / 2 - sx) : (sx - (x - s / 2));   // 0 at the tip
                if (along >= 0 && along <= s && fabsf(sy - y) <= along) hit++;
            }
            put(row + px, col, hit * 255 / 16);
        }
    }
}

void dialTicks(lv_draw_ctx_t *d, float cx, float cy, lv_color_t col) {
    Target t(d);
    for (int i = 0; i < 60; i++) {
        const bool major = i % 5 == 0;
        const float r0 = major ? 91 : 95, r1 = 99, hw = major ? 0.8f : 0.5f;
        const uint8_t opa = major ? 179 : 71;
        const float s = sinf(i * 6 * DEG), c = -cosf(i * 6 * DEG);
        const float ax = cx + r0 * s, ay = cy + r0 * c, bx = cx + r1 * s, by = cy + r1 * c;
        lv_area_t b;
        if (!t.limit(fminf(ax, bx) - 1.5f, fminf(ay, by) - 1.5f,
                     fmaxf(ax, bx) + 1.5f, fmaxf(ay, by) + 1.5f, b)) continue;
        for (int py = b.y1; py <= b.y2; py++) {
            lv_color_t *row = t.row(py);
            for (int px = b.x1; px <= b.x2; px++) {
                const float dx = px + 0.5f - cx, dy = py + 0.5f - cy;
                const float along = dx * s + dy * c, across = fabsf(dx * c - dy * s);
                float cov = clamp01(along - r0 + 0.5f) * clamp01(r1 - along + 0.5f) *
                            clamp01(hw + 0.5f - across);
                put(row + px, col, (uint32_t)(cov * opa + 0.5f));
            }
        }
    }
}

void icon(lv_draw_ctx_t *d, const Icon &ic, int cx, int cy, lv_color_t col, uint8_t opa) {
    Target t(d);
    const int x0 = cx - ic.size / 2, y0 = cy - ic.size / 2;
    const int bytes = (ic.size + 1) / 2;
    for (int y = 0; y < ic.size; y++) {
        const int py = y0 + y;
        if (py < t.clip.y1 || py > t.clip.y2) continue;
        lv_color_t *row = t.row(py);
        const uint8_t *src = ic.data + y * bytes;
        for (int x = 0; x < ic.size; x++) {
            const int px = x0 + x;
            if (px < t.clip.x1 || px > t.clip.x2) continue;
            const uint32_t a = (x & 1) ? (src[x / 2] & 15) : (src[x / 2] >> 4);
            if (a) put(row + px, col, a * 17 * opa / 255);
        }
    }
}

// ── Record texture ──────────────────────────────────────────
//
// Pixels are native RGB565 in 4x4 tiles, 32 bytes each: one tile is exactly
// one ESP32 external-memory cache line. Row-major storage in PSRAM costs a
// cache miss per pixel whenever the record is turned near 90 degrees; tiled,
// a line of the screen crosses a tile every ~4 pixels at any angle.

static const int TILES = TEX / 4;
static_assert(TEX % 4 == 0, "texture is stored in 4x4 tiles");
static_assert(TEX * TEX <= 65536, "tile offsets are uint16_t");

static uint16_t colOfs[TEX], rowOfs[TEX];
static bool tablesReady = false;

static void initTables() {
    if (tablesReady) return;
    for (int i = 0; i < TEX; i++) {
        colOfs[i] = (uint16_t)((i >> 2) * 16 + (i & 3));
        rowOfs[i] = (uint16_t)((i >> 2) * TILES * 16 + (i & 3) * 4);
    }
    tablesReady = true;
}

static inline uint16_t native(lv_color_t c) {
#if LV_COLOR_16_SWAP
    return (uint16_t)((c.full << 8) | (c.full >> 8));
#else
    return c.full;
#endif
}
static inline void store(lv_color_t *p, uint16_t v) {
#if LV_COLOR_16_SWAP
    p->full = (uint16_t)((v << 8) | (v >> 8));
#else
    p->full = v;
#endif
}

// RGB565 spread to 32 bits with gaps, so one multiply scales all channels
static const uint32_t MASK = 0x07E0F81F;
static inline uint32_t spread(uint16_t c) { return (c | ((uint32_t)c << 16)) & MASK; }
static inline uint16_t pack(uint32_t s) { return (uint16_t)(s | (s >> 16)); }
static inline uint32_t lerp(uint32_t a, uint32_t b, uint32_t f) {   // f 0..32
    return ((a * (32 - f) + b * f) >> 5) & MASK;
}

// Black edge and two faint grooves, at the mock's radii. Baked in because
// they do not change when the record turns.
static uint16_t dress(uint16_t c, float dist) {
    float dark = 0;
    if (dist > 99.5f) dark = clamp01(dist - 99.5f);
    else {
        dark = 0.22f * clamp01(1 - fabsf(dist - 94));
        const float g2 = 0.16f * clamp01(1 - fabsf(dist - 86));
        if (g2 > dark) dark = g2;
    }
    return pack(lerp(spread(c), 0, (uint32_t)(dark * 32 + 0.5f)));
}

void buildTexture(uint16_t *tex, const lv_color_t *src, int side) {
    initTables();
    // The cover spans the record's diameter, centred in the texture
    const int step = (side << 16) / (2 * RECORD_R);
    const int margin = TEX / 2 - RECORD_R;
    for (int y = 0; y < TEX; y++) {
        int sv = (y - margin) * step + step / 2 - 32768;
        if (sv < 0) sv = 0;
        if (sv > (side - 1) << 16) sv = (side - 1) << 16;
        const int v0 = sv >> 16, v1 = v0 + 1 < side ? v0 + 1 : v0;
        const uint32_t fv = (sv >> 11) & 31;
        for (int x = 0; x < TEX; x++) {
            int su = (x - margin) * step + step / 2 - 32768;
            if (su < 0) su = 0;
            if (su > (side - 1) << 16) su = (side - 1) << 16;
            const int u0 = su >> 16, u1 = u0 + 1 < side ? u0 + 1 : u0;
            const uint32_t fu = (su >> 11) & 31;
            const uint32_t top = lerp(spread(native(src[v0 * side + u0])), spread(native(src[v0 * side + u1])), fu);
            const uint32_t bot = lerp(spread(native(src[v1 * side + u0])), spread(native(src[v1 * side + u1])), fu);
            const float dx = x + 0.5f - TEX / 2, dy = y + 0.5f - TEX / 2;
            tex[colOfs[x] + rowOfs[y]] = dress(pack(lerp(top, bot, fv)), sqrtf(dx * dx + dy * dy));
        }
    }
}

void buildDefaultTexture(uint16_t *tex) {
    initTables();
    const uint32_t vinyl = spread(0x18C3), sheen = spread(0x39E7);    // near black, dark grey
    const uint32_t gold = spread(0xDD45), kraft = spread(0xC52F), ink = spread(0x1081);
    for (int y = 0; y < TEX; y++) {
        for (int x = 0; x < TEX; x++) {
            const float dx = x + 0.5f - TEX / 2, dy = y + 0.5f - TEX / 2;
            const float dist = sqrtf(dx * dx + dy * dy);
            uint32_t c;
            if (dist < 46) {
                c = dist > 43 ? kraft : gold;
                // Three bars on the label, so the turning can be seen
                if (dist < 40 && fabsf(dx) < 24 && ((dy > 17 && dy < 20) || (dy > 24 && dy < 27))) c = ink;
                if (dist < 40 && dy < -20 && dy > -27 && fabsf(dx) < 12) c = ink;
            } else {
                // Two soft light streaks across the grooves
                const float s = fabsf(dx * 0.82f - dy * 0.57f) / dist;
                c = lerp(vinyl, sheen, (uint32_t)(clamp01(1 - s * 3.2f) * 26));
                if ((int)dist % 5 == 0) c = lerp(c, 0, 10);
            }
            tex[colOfs[x] + rowOfs[y]] = dress(pack(c), dist);
        }
    }
}

void record(lv_draw_ctx_t *d, const uint16_t *tex, int cx, int cy, int angle10,
            lv_color_t dimTo, uint8_t dim) {
    if (!tex) return;
    initTables();
    Target t(d);
    lv_area_t b;
    if (!t.limit(cx - RECORD_R, cy - RECORD_R, cx + RECORD_R, cy + RECORD_R, b)) return;
    const float a = angle10 * 0.1f * DEG;
    const int32_t cs = (int32_t)lroundf(cosf(a) * 65536), sn = (int32_t)lroundf(sinf(a) * 65536);
    const uint32_t ink = spread(native(dimTo));

    for (int y = b.y1; y <= b.y2; y++) {
        const float dy = y + 0.5f - cy;
        const float oo = (float)RECORD_R * RECORD_R - dy * dy;
        if (oo <= 0) continue;
        const float xo = sqrtf(oo);
        int x0 = (int)ceilf(cx - xo - 0.5f), x1 = (int)floorf(cx + xo - 0.5f);
        if (x0 < b.x1) x0 = b.x1;
        if (x1 > b.x2) x1 = b.x2;
        if (x0 > x1) continue;

        // Texture position of the first pixel, 16.16, texel centres at .5.
        // In whole numbers: a pixel must come out the same whichever part of
        // the record is being redrawn.
        const int32_t dx2 = 2 * (x0 - cx) + 1, dy2 = 2 * (y - cy) + 1;
        int32_t u = ((dx2 * cs + dy2 * sn) >> 1) + (TEX / 2) * 65536 - 32768;
        int32_t v = ((dy2 * cs - dx2 * sn) >> 1) + (TEX / 2) * 65536 - 32768;
        lv_color_t *p = t.row(y) + x0;
        for (int x = x0; x <= x1; x++, p++, u += cs, v -= sn) {
            const int ui = u >> 16, vi = v >> 16;
            const uint32_t fu = (u >> 11) & 31, fv = (v >> 11) & 31;
            const uint16_t *r0 = tex + rowOfs[vi], *r1 = tex + rowOfs[vi + 1];
            const uint32_t c0 = colOfs[ui], c1 = colOfs[ui + 1];
            uint32_t px = lerp(lerp(spread(r0[c0]), spread(r0[c1]), fu),
                               lerp(spread(r1[c0]), spread(r1[c1]), fu), fv);
            if (dim) px = lerp(px, ink, dim);
            store(p, pack(px));
        }
    }
}

}  // namespace gfx
