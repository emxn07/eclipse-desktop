#!/usr/bin/env bash
# The wallpaper's fill modes (wallpaper_fill: cover, fit, center, tile), changed live, checked
# by the colours of a screenshot. A second Hyprland is started (an ordinary window) and a
# separate eclipsed runs inside it with its own config, runtime and state folders.
#   wallpaper-test.sh <build>
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: wallpaper-test.sh <build>}" && pwd)"
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
command -v Hyprland >/dev/null && command -v grim >/dev/null || { echo "wallpaper-test: needs Hyprland and grim"; exit 77; }

real_runtime="$XDG_RUNTIME_DIR"
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false } })\n' > "$work/hypr.lua"
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 90 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
daemon=""
cleanup() { [ -n "$daemon" ] && kill "$daemon" 2>/dev/null; kill "$hypr_pid" 2>/dev/null; rm -rf "$work"; }
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "wallpaper-test: the test compositor didn't start"; exit 1; }

# Test pictures, written without any image library:
#   wide.png  400 x 100, red         (fit: bands above and below)
#   small.png  50 x 50,  red         (center: dark round it)
#   halves.png 50 x 50,  left half red, right half blue (tile: the pattern repeats every 50 px)
python3 -I - "$work" <<'PY'
import struct, sys, zlib
def png(path, w, h, px):
    raw = b"".join(b"\0" + b"".join(bytes(px(x, y)) for x in range(w)) for y in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
d = sys.argv[1]
png(d + "/wide.png", 400, 100, lambda x, y: (255, 0, 0))
png(d + "/small.png", 50, 50, lambda x, y: (255, 0, 0))
png(d + "/halves.png", 50, 50, lambda x, y: (255, 0, 0) if x < 25 else (0, 0, 255))
PY

mkdir -p "$work/bin" "$work/run" "$work/config/eclipse" "$work/state"
ln -s "$real_runtime/hypr" "$work/run/hypr"
cp "$build/eclipsed" "$work/bin/eclipsed"
conf="$work/config/eclipse/eclipse.conf"
setconf() { # wallpaper, fill[, transition]
    cat > "$conf.tmp" <<CONF
wallpaper = $1
wallpaper_fill = $2
wallpaper_transition = ${3:-fade}
bar.$(HYPRLAND_INSTANCE_SIGNATURE="$sig" hyprctl -j monitors | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["name"])') = off
theme = catppuccin
theme_mode = ${MODE:-dark}
desk_usage = ${USAGE:-off}
desk_usage_position = center
desk_clock = off
desk_media = off
dock = off
launcher_standby = off
idle_lock = 0
idle_screen_off = 0
idle_suspend = 0
CONF
    mv "$conf.tmp" "$conf"
}
setconf "$work/wide.png" cover
touch "$work/config/eclipse/.welcomed"
env XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" \
    WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$work/bin/eclipsed" 2> "$work/eclipsed.log" &
daemon=$!

# The colour at fractions of the screen (fx, fy), or at device pixels "px:X,Y": r g b
shot() { sleep 1.5; WAYLAND_DISPLAY="$real_runtime/$sock" grim -t ppm "$work/shot.ppm"; }
at() {
    python3 -I - "$work/shot.ppm" "$@" <<'PY'
import sys
data = open(sys.argv[1], "rb").read()
parts = data.split(b"\n", 3)          # P6, "w h", "255", pixels (grim writes no comments)
w, h = map(int, parts[1].split()); px = parts[3]
for spec in sys.argv[2:]:
    if spec.startswith("px:"): x, y = map(int, spec[3:].split(","))
    else: fx, fy = map(float, spec.split(",")); x, y = int(fx * (w - 1)), int(fy * (h - 1))
    i = (y * w + x) * 3
    print(*px[i:i + 3])
PY
}
red()  { [ "$1" = "255 0 0" ]; }
blue() { [ "$1" = "0 0 255" ]; }
dark() { set -- $1; [ "$1" -lt 40 ] && [ "$2" -lt 40 ] && [ "$3" -lt 40 ]; } # catppuccin's crust, #11111b
# (the top few rows hold the test compositor's own warning banner: sample below it)

echo "wallpaper fill (test compositor on $sock)"
shot
check "cover: the wide picture fills the screen, corners included" 'red "$(at 0.01,0.01)" && red "$(at 0.99,0.99)" && red "$(at 0.5,0.5)"'

setconf "$work/wide.png" fit; shot
check "fit: the whole picture in the middle, dark bands above and below" 'red "$(at 0.5,0.5)" && dark "$(at 0.5,0.1)" && dark "$(at 0.5,0.9)"'

setconf "$work/small.png" center; shot
read -r W H < <(head -c 64 "$work/shot.ppm" | sed -n 2p)
check "center: the picture at its own size in the middle (${W}x$H)" \
      'red "$(at px:$((W / 2)),$((H / 2)))" && red "$(at px:$((W / 2 + 20)),$((H / 2)))" && dark "$(at px:$((W / 2 + 40)),$((H / 2)))"'

setconf "$work/halves.png" tile; shot
check "tile: the picture repeats every 50 screen pixels from the corner" \
      'red "$(at px:10,300)" && blue "$(at px:35,300)" && red "$(at px:60,300)" && blue "$(at px:$((50 * 7 + 30)),$((H - 5)))"'

# A change of picture: the new one goes on top under its fading name, the old one stays
# underneath until it has faded in, then goes
walls() { hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"].startswith("eclipse-wallpaper"): print(l["namespace"])' | sort | tr '\n' ' '; }
setconf "$work/small.png" cover
sleep 0.4
during="$(walls)"
# (changes less than two seconds apart: the earlier ones wait to be let go too)
check "a new wallpaper goes over the old one, to fade in ($during)" '[ "$(echo "$during" | wc -w)" -ge 2 ] && echo "$during" | grep -q eclipse-wallpaper-fade'
sleep 2.2
after="$(walls)"
check "  two seconds later the old one is gone ($after)" '[ "$after" = "eclipse-wallpaper-fade " ]'
shot
check "  and the new picture is the one on screen" 'red "$(at 0.5,0.5)" && red "$(at 0.05,0.95)"'

# circle: the new picture drawn by eclipsed over the old, a growing circle from the middle
python3 -I - "$work" <<'PY'
import struct, sys, zlib
def png(path, w, h, px):
    raw = b"".join(b"\0" + b"".join(bytes(px(x, y)) for x in range(w)) for y in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
png(sys.argv[1] + "/blue.png", 64, 64, lambda x, y: (0, 0, 255))
PY
setconf "$work/small.png" cover circle; sleep 2.5          # red everywhere to start from
setconf "$work/blue.png" cover circle; sleep 0.2
WAYLAND_DISPLAY="$real_runtime/$sock" grim -t ppm "$work/shot.ppm"
echo "    (partway: middle $(at 0.5,0.5), corners $(at 0.02,0.98) / $(at 0.98,0.98))"
check "circle: partway, the new picture in the middle and the old one in the corners" \
      'blue "$(at 0.5,0.5)" && red "$(at 0.02,0.98)" && red "$(at 0.98,0.98)"'
sleep 1.5; shot
check "  and then everywhere, the old one gone ($(walls))" 'blue "$(at 0.02,0.98)" && blue "$(at 0.5,0.5)" && [ "$(walls)" = "eclipse-wallpaper " ]'

# blinds, pixels, slide: partway (0.2 s of 0.65), the new picture (blue) part of the way over the old (red)
partway() { # transition: from red to blue, a screenshot 0.2 s in
    setconf "$work/small.png" cover "$1"; sleep 2.5
    setconf "$work/blue.png" cover "$1"; sleep 0.2
    WAYLAND_DISPLAY="$real_runtime/$sock" grim -t ppm "$work/shot.ppm"
}
# how the shot is split: "blue red" counts over a grid; or, per slat of 14, whether its top is blue and its foot red
census() { python3 -I -c '
import sys
data = open(sys.argv[1], "rb").read(); parts = data.split(b"\n", 3)
w, h = map(int, parts[1].split()); px = parts[3]
col = lambda x, y: px[(y * w + x) * 3:(y * w + x) * 3 + 3]
B, R = bytes((0, 0, 255)), bytes((255, 0, 0))
if sys.argv[2] == "grid":
    s = [col(x, y) for y in range(h // 4, h, h // 8) for x in range(8, w, 40)]
    print(s.count(B), s.count(R))
else:
    slat = h / 14
    print(sum(col(w // 2, int(k * slat + 3)) == B and col(w // 2, int((k + 1) * slat - 3)) == R for k in range(14)))
' "$work/shot.ppm" "$1"; }
partway slide
check "slide: partway, the new picture in from the right ($(at 0.98,0.5) / $(at 0.02,0.5))" 'blue "$(at 0.98,0.5)" && red "$(at 0.02,0.5)"'
partway blinds
open_slats="$(census slats)"
check "blinds: partway, the slats open at their tops, not yet at their feet ($open_slats of 14)" '[ "$open_slats" -ge 3 ]'
partway pixels
mix="$(census grid)"
check "pixels: partway, scattered blocks of the new picture among the old (blue, red: $mix)" 'read -r nb nr <<< "$mix"; [ "$nb" -gt 3 ] && [ "$nr" -gt 3 ]'
sleep 1; shot
check "  and then all of it" 'blue "$(at 0.5,0.5)" && blue "$(at 0.02,0.98)"'

# the desktop cards follow light and dark (they used to keep the colours they were drawn in)
card_px() { at 0.5,0.5 | awk '{print $1 + $2 + $3}'; } # the middle of the usage card (centred), between its rings
USAGE=on setconf "$work/blue.png" cover none; sleep 1.5; shot; dark_px="$(card_px)"
USAGE=on MODE=light setconf "$work/blue.png" cover none; sleep 1.5; shot; light_px="$(card_px)"
check "the usage card goes light with light mode (brightness $dark_px -> $light_px)" '[ "$dark_px" -lt 200 ] && [ "$light_px" -gt 450 ]'

[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
