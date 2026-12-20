#pragma once
#include <lvgl.h>
#include "icons.h"

/**
 * Pixel-level drawing for the Ring UI, straight into LVGL's draw buffer.
 *
 * LVGL 8 draws arcs and circles through line masks over their whole bounding
 * box and rotates images with a generic per-pixel transform. The record
 * redraws most of the screen every frame with two lanes on top of it, so the
 * few shapes the design needs are drawn here directly: a ring touches only
 * the pixels of the ring. Text still goes through LVGL.
 *
 * All coordinates are screen coordinates as in the mock's 240x240 SVG: pixel
 * n covers n..n+1, angles are degrees clockwise from 12 o'clock. Every call
 * clips to draw_ctx->clip_area and allocates nothing.
 */
namespace gfx {

/// Ring or arc on centre line r, stroke width w, from a0 to a1 (a1 > a0)
void ring(lv_draw_ctx_t *d, float cx, float cy, float r, float w, float a0, float a1,
          lv_color_t col, uint8_t opa, bool roundCaps);

void disc(lv_draw_ctx_t *d, float cx, float cy, float r, lv_color_t col, uint8_t opa);

/// Rounded rectangle; the stroke is centred on the edge (sw 0 = none)
void rrect(lv_draw_ctx_t *d, float x, float y, float w, float h, float r,
           lv_color_t fill, uint8_t fillOpa, lv_color_t stroke, float sw, uint8_t strokeOpa);

/// Small arrow head, s wide and 2s high, pointing right (dir > 0) or left
void triangle(lv_draw_ctx_t *d, float x, float y, int dir, float s, lv_color_t col);

/// The 60 marks of the minute dial
void dialTicks(lv_draw_ctx_t *d, float cx, float cy, lv_color_t col);

void icon(lv_draw_ctx_t *d, const Icon &ic, int cx, int cy, lv_color_t col, uint8_t opa);

// ── The record ──────────────────────────────────────────────

/// Side of the record texture. The visible disc is RECORD_R in radius; the
/// rest is margin for the bilinear filter.
static const int TEX = 212;
static const int RECORD_R = 103;
static const size_t TEX_BYTES = TEX * TEX * 2;

/// Fill a texture from a square RGB565 image in display byte order (the .art
/// files), scaled to the record and with edge and grooves baked in.
void buildTexture(uint16_t *tex, const lv_color_t *src, int side);

/// The same for a song without a cover: a plain record with a gold label
void buildDefaultTexture(uint16_t *tex);

/// Draw the record rotated by angle10 (tenths of a degree), mixed with `dimTo`
/// by dim/32
void record(lv_draw_ctx_t *d, const uint16_t *tex, int cx, int cy, int angle10,
            lv_color_t dimTo, uint8_t dim);

}  // namespace gfx
