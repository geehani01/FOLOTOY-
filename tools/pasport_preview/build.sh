#!/usr/bin/env bash
# tools/pasport_preview/build.sh -- build and run the host screen preview.
# Output: build/preview/*.png (one per screen) and build/preview/semua.png.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
here="${root}/tools/pasport_preview"
obj="${root}/build/preview/obj"
out="${root}/build/preview"
lvgl="${root}/managed_components/lvgl__lvgl"
ps="${root}/main/app_pasport_solat"
[ -d "${lvgl}/src" ] || { echo "LVGL missing: run a firmware build first (idf.py reconfigure)"; exit 1; }
mkdir -p "${obj}/lvgl" "${out}"
cflags=(-std=gnu11 -O1 -w -DLV_CONF_INCLUDE_SIMPLE -I"${here}" -I"${lvgl}" -I"${lvgl}/src")
# LVGL (compiled once, in parallel).
if [ ! -f "${obj}/lvgl/.done" ]; then
    find "${lvgl}/src" -name '*.c' | while read -r f; do
        echo "$f"
    done | xargs -P 8 -I{} sh -c 'o="$1/lvgl/$(echo "$2" | shasum | cut -c1-16).o"; cc '"$(printf '%q ' "${cflags[@]}")"' -c "$2" -o "$o"' _ "${obj}" {}
    touch "${obj}/lvgl/.done"
fi
python3 "${ps}/avatar_gen.py" "${root}/assets/avatar.png" "${obj}/avatar_img.c" >/dev/null
python3 "${ps}/nex_gen.py" "${root}/assets/nex_ai.png" "${obj}/nex_frames.c" >/dev/null
cc "${cflags[@]}" -I"${ps}" -Wall -Wno-unused-parameter \
    "${here}/preview.c" "${ps}/ui_pasport.c" "${ps}/ui_solat.c" "${ps}/ui_tetapan.c" "${ps}/ui_ai.c" \
    "${ps}/theme_pixel.c" "${ps}/icons_wifi.c" "${ps}/solat_logic.c" "${ps}/sample_data.c" \
    "${ps}/fonts/pixel_font_8.c" "${ps}/fonts/pixel_font_16.c" "${obj}/avatar_img.c" "${obj}/nex_frames.c" \
    "${obj}"/lvgl/*.o -lz -lm -o "${obj}/preview"
"${obj}/preview" "${out}"
