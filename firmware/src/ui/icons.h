#pragma once
#include <stdint.h>

namespace gfx {

/// Square 4-bit alpha icon, see icons.cpp
struct Icon {
    uint8_t size;
    const uint8_t *data;
};

extern const Icon icon_normal_24;
extern const Icon icon_normal_20;
extern const Icon icon_shuffle_24;
extern const Icon icon_shuffle_20;
extern const Icon icon_repeatall_24;
extern const Icon icon_repeatall_20;
extern const Icon icon_repeatone_24;
extern const Icon icon_repeatone_20;
extern const Icon icon_timer_24;
extern const Icon icon_timer_20;
extern const Icon icon_bt_24;
extern const Icon icon_bt_20;
extern const Icon icon_settings_24;
extern const Icon icon_settings_20;
extern const Icon icon_songs_24;
extern const Icon icon_songs_20;
extern const Icon icon_shuffle_16;
extern const Icon icon_repeatall_16;
extern const Icon icon_repeatone_16;
extern const Icon icon_speaker_26;
extern const Icon icon_bt_38;
extern const Icon icon_pause_13;

}  // namespace gfx
