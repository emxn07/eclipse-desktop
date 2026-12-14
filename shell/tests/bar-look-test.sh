#!/usr/bin/env bash
# The Serpantinum-like bar faces: workspaces as pills (the highlight slides to the current
# one), the media card's buttons, the focus widget (the timer on the bar), the clock opening the
# dashboard. Checked from
# screenshots and with a virtual pointer, in a throwaway nested Hyprland with its own eclipsed
# and its own D-Bus session (the stand-in music player must not reach your real desktop).
#
#   bar-look-test.sh <build>      (the folder holding eclipsed, eclipse-msg and tests/)
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
if [ -z "${BAR_LOOK_INNER:-}" ]; then
    command -v dbus-run-session >/dev/null && command -v grim >/dev/null || { echo "bar-look-test: needs dbus-run-session and grim"; exit 77; }
    exec env BAR_LOOK_INNER=1 dbus-run-session -- "$0" "$@"
fi
build="$(cd "${1:?usage: bar-look-test.sh <build>}" && pwd)"
here="$(cd "$(dirname "$0")" && pwd)"
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
command -v Hyprland >/dev/null && [ -n "${WAYLAND_DISPLAY:-}" ] || { echo "bar-look-test: needs Hyprland and a Wayland session"; exit 77; }

real_runtime="$XDG_RUNTIME_DIR"
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false } })\n' > "$work/hypr.lua"
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 90 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
daemon="" player=""
cleanup() { for p in $daemon $player; do kill "$p" 2>/dev/null; done; kill "$hypr_pid" 2>/dev/null; rm -rf "$work"; }
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "bar-look-test: the test compositor didn't start"; exit 1; }

python3 "$here/media-player.py" Tester "Test Song" "Test Artist" "" > "$work/player.log" 2>&1 & player=$!
mkdir -p "$work/run" "$work/config/eclipse" "$work/state"
ln -s "$real_runtime/hypr" "$work/run/hypr"
conf="$work/config/eclipse/eclipse.conf"
cat > "$conf" <<'CONF'
wallpaper = none
theme = catppuccin
theme_mode = dark
accent = theme
bar_style = floating
bar_left = workspaces
bar_center =
bar_right = media
bar_workspaces = pills
bar_media = card
persistent_workspaces = 5
dock = off
side_drawer = off
theme_apps = off
theme_desktop = off
desk_clock = off
desk_media = off
launcher_standby = off
idle_lock = 0
idle_screen_off = 0
idle_suspend = 0
CONF
touch "$work/config/eclipse/.welcomed"
env PATH="$build:$PATH" XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" XDG_CACHE_HOME="$work/cache" \
    WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$build/eclipsed" 2> "$work/eclipsed.log" &
daemon=$!
msg() { XDG_RUNTIME_DIR="$work/run" "$build/eclipse-msg" "$@"; }
for _ in $(seq 50); do msg ping > /dev/null 2>&1 && break; sleep 0.1; done
sleep 1.5

read -r screen_w screen_h scale < <(hyprctl -i "$sig" -j monitors | python3 -c '
import json, sys
m = json.load(sys.stdin)[0]
print(round(m["width"] / m["scale"]), round(m["height"] / m["scale"]), m["scale"])')
pd() { WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/pointerdrag" "$screen_w" "$screen_h" "$@"; }
# the middle of the bar, logical px from the top
bar_mid() { hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"] == "eclipse-bar": print(l["y"] + l["h"] // 2)'; }
# Runs of the accent (catppuccin lavender, #b4befe) along the bar's middle line: "start end" in
# logical px, one line each, left to right
runs() {
    WAYLAND_DISPLAY="$real_runtime/$sock" grim -t ppm "$work/shot.ppm"
    python3 -I - "$work/shot.ppm" "$(bar_mid)" "$scale" <<'PY'
import sys
data = open(sys.argv[1], "rb").read()
parts = data.split(b"\n", 3)
w, h = map(int, parts[1].split()); px = parts[3]
scale = float(sys.argv[3]); y = int(int(sys.argv[2]) * scale)
spans = []                            # (a glyph on top splits a run: join gaps of a few px)
for x in range(w):
    i = (y * w + x) * 3
    r, g, b = px[i:i + 3]
    if abs(r - 180) < 14 and abs(g - 190) < 14 and abs(b - 254) < 14:
        if spans and x - spans[-1][1] <= 4 * scale: spans[-1][1] = x
        else: spans.append([x, x])
for a, b in spans:
    if b - a >= 4: print(round(a / scale), round(b / scale))
PY
}

echo "bar faces (test compositor on $sock, ${screen_w}x$screen_h at scale $scale)"
r="$(runs)"
hl="$(echo "$r" | head -1)"; play="$(echo "$r" | tail -1)"
read -r hl_a hl_b <<< "$hl"
check "workspaces as pills: a wide highlight over the first ($hl)" '[ -n "$hl" ] && [ $((hl_b - hl_a)) -ge 28 ] && [ $((hl_b - hl_a)) -le 34 ]'
hyprctl -i "$sig" dispatch 'hl.dsp.focus({ workspace = "3" })' > /dev/null; sleep 0.8
read -r a3 b3 <<< "$(runs | head -1)"
# two dots (16) and their gaps (7) further along
check "  switching to 3, it moves two places along ($hl_a -> ${a3:-?})" '[ -n "${a3:-}" ] && [ $((a3 - hl_a)) -ge 43 ] && [ $((a3 - hl_a)) -le 49 ]'
hyprctl -i "$sig" dispatch 'hl.dsp.focus({ workspace = "1" })' > /dev/null; sleep 0.8
read -r a1 _ <<< "$(runs | head -1)"
check "  and back to 1 ($a1)" '[ "${a1:-}" = "$hl_a" ]'

read -r pa pb <<< "$play"
check "media card: the play button, in the accent ($play)" '[ -n "$play" ] && [ "$play" != "$hl" ] && [ $((pb - pa)) -ge 20 ]'
pd click $(((pa + pb) / 2)) "$(bar_mid)"; sleep 0.6
check "  a click on it reaches the player ($(tr '\n' ' ' < "$work/player.log"))" 'grep -q PlayPause "$work/player.log"'
pd click $(((pa + pb) / 2 + 30)) "$(bar_mid)"; sleep 0.6
check "  the button after it is Next" 'grep -q Next "$work/player.log"'

# the focus widget: the timer on the bar, there only while it has started
sed -i 's/^bar_right = media$/bar_right =/; s/^bar_center =$/bar_center = focus/' "$conf"; msg reload > /dev/null; sleep 0.8
pd click $((screen_w / 2)) "$(bar_mid)"; sleep 0.4
check "focus: nothing on the bar while the timer is idle (a click there starts nothing: $(msg timer))" 'msg timer | grep -q paused'
msg timer pomodoro > /dev/null; sleep 1.2
pd click $((screen_w / 2)) "$(bar_mid)"; sleep 0.4
check "  the pomodoro running, a click on it pauses it ($(msg timer))" 'msg timer | grep -q "^pomodoro paused"'
pd click $((screen_w / 2)) "$(bar_mid)"; sleep 0.4
check "  and another goes on ($(msg timer))" 'msg timer | grep -q "^pomodoro running"'

# the dashboard: dashboard = on, the clock opens it (made smaller to fit this small screen)
launcher_w() { hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"] == "eclipse-launcher": print(l["w"])'; }
msg timer reset > /dev/null
sed -i 's/^bar_center = focus$/bar_center = clock/' "$conf"; echo "dashboard = on" >> "$conf"; msg reload > /dev/null; sleep 0.8
pd click $((screen_w / 2)) "$(bar_mid)"
for _ in $(seq 40); do [ -n "$(launcher_w)" ] && break; sleep 0.1; done
lw="$(launcher_w)"
check "dashboard: a click on the clock opens it, fitted to the screen (${lw:-none} of $screen_w px)" '[ -n "$lw" ] && [ "$lw" -gt $((screen_w * 3 / 4)) ] && [ "$lw" -le "$screen_w" ]'

check "eclipsed is still running" 'kill -0 $daemon 2>/dev/null && msg ping > /dev/null'
[ -s "$work/eclipsed.log" ] && grep -v "PipeWire\|notification daemon\|pipewire\|tray" "$work/eclipsed.log" | sed 's/^/  log: /' | head -5
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
