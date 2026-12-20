#!/bin/sh
# Build and run the PC tests of the Ring UI, the timer and the chime.
#
#   sh firmware/test/host/run.sh <scratch folder> [cover.rgb565]
#
# Compiles the player's own sources against the small stand-ins in stubs/ with
# any g++ (tested with MinGW 6.3). Needs LVGL in .pio/libdeps/pcbv3, so build
# the pcbv3 environment once first. Writes one .ppm per screen to the scratch
# folder; cover.rgb565 is an optional square .art file to show on the record.
set -e
here=$(cd "$(dirname "$0")" && pwd)
fw=$(cd "$here/../.." && pwd)
out=$1
[ -n "$out" ] || { echo "usage: run.sh <scratch folder> [cover.rgb565]"; exit 2; }
mkdir -p "$out/obj" "$out/shots"
lvgl=$fw/.pio/libdeps/pcbv3/lvgl

opt="-O2 -g -w"
def="-DLV_CONF_INCLUDE_SIMPLE -DLV_MEM_PSRAM=0 -DBOARD_ESP32CAM=1 -DDEBUG_MODE=1
     -DTFT_MISO=19 -DTFT_MOSI=12 -DTFT_SCLK=13 -DTFT_CS=-1 -DTFT_DC=0 -DTFT_RST=-1"

cd "$out/obj"
if [ ! -f liblvgl.a ]; then
    find "$lvgl/src" -name '*.c' | while read -r f; do
        gcc $opt $def -I"$here/stubs" -I"$fw/src" -I"$lvgl" -c "$f" -o "lv_$(basename "$f" .c).o"
    done
    ar rcs liblvgl.a lv_*.o
fi
for f in "$fw"/src/ui/fonts/*.c; do
    o=$(basename "$f" .c).o
    [ "$o" -nt "$f" ] || gcc $opt $def -I"$here/stubs" -I"$fw/src" -I"$lvgl" -c "$f" -o "$o"
done
g++ -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -std=gnu++1z $def \
    -isystem "$here/stubs" -isystem "$lvgl" -I"$here" -I"$fw/src" \
    "$here/host_player.cpp" "$here/test_ring.cpp" \
    "$fw/src/display/ui_manager.cpp" "$fw"/src/ui/*.cpp "$fw/src/timer/pomodoro.cpp" \
    "$fw/src/audio/chime.cpp" "$fw/src/audio/audio_manager.cpp" "$fw/src/storage/library.cpp" \
    "$fw/src/settings/app_settings.cpp" "$fw/src/input/input_manager.cpp" \
    font_*.o liblvgl.a -static -o test_ring.exe
./test_ring.exe "$out/shots" "$2"
