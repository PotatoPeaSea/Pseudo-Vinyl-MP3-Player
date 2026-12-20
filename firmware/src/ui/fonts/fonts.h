#pragma once
#include <lvgl.h>

/**
 * Fonts of the Ring UI, converted with lv_font_conv 1.5.3 (4 bpp, the exact
 * options are in the header of each .c file).
 *
 *   font_serif_*     Fraunces, instanced at weight 500, SOFT 0, WONK 0 and an
 *                    optical size equal to the pixel size (fontTools)
 *   font_mono_*      DM Mono Regular
 *   font_fallback_14 Noto Sans Medium: Greek, Cyrillic and the few Latin
 *                    letters the other two lack. Reached through .fallback.
 *
 * Coverage of the 12/14/16 sizes: ASCII, Latin-1, Latin Extended-A and
 * typographic punctuation. font_serif_24 only holds the ring's item names and
 * font_serif_48 only digits, ':' and "Focus": extend the --symbols list when a
 * new big text is added. CJK is not covered and draws as boxes.
 *
 * All three are under the SIL Open Font License 1.1 (OFL-*.txt here).
 */
#ifdef __cplusplus
extern "C" {
#endif
extern const lv_font_t font_serif_14;
extern const lv_font_t font_serif_16;
extern const lv_font_t font_serif_24;
extern const lv_font_t font_serif_48;
extern const lv_font_t font_mono_12;
extern const lv_font_t font_mono_14;
extern const lv_font_t font_fallback_14;
#ifdef __cplusplus
}
#endif
