#!/usr/bin/env bash
# Tests showing and hiding the bar (`eclipse-msg bar ...`, SUPER + SHIFT + B), without
# touching the session you are sitting in.
#
# A second Hyprland is started (an ordinary window) and a separate eclipsed runs inside it
# with its own config, runtime and state folders. Hiding must remove the bar's surface and
# give its space back to windows; showing must bring both back.
#
#   bar-test.sh <build>      (the folder holding eclipsed and eclipse-msg)
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: bar-test.sh <build>}" && pwd)"
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
command -v Hyprland >/dev/null && [ -n "${WAYLAND_DISPLAY:-}" ] || { echo "bar-test: needs Hyprland and a Wayland session"; exit 77; }

real_runtime="$XDG_RUNTIME_DIR"
cat > "$work/hypr.lua" <<'LUA'
hl.config({
    misc = { disable_hyprland_logo = true, disable_splash_rendering = true },
    animations = { enabled = false },
})
LUA
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 60 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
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
[ -n "$sig" ] && [ -n "$sock" ] || { echo "bar-test: the test compositor didn't start"; exit 1; }
# One screen of a fixed size (1920 x 1080, headless), the test window's own output switched off:
# otherwise the test window's size, so where things land, depends on what else is on the desktop
HYPRLAND_INSTANCE_SIGNATURE="$sig" hyprctl output create headless BIG > /dev/null; sleep 0.5
hyprctl -i "$sig" eval 'hl.monitor({ output = "BIG", mode = "1920x1080@60", position = "3000x0", scale = 1 })' > /dev/null 2>&1; sleep 0.3
hyprctl -i "$sig" eval 'hl.monitor({ output = "WAYLAND-1", disabled = true })' > /dev/null 2>&1; sleep 0.3
hyprctl -i "$sig" eval 'hl.monitor({ output = "BIG", mode = "1920x1080@60", position = "0x0", scale = 1 })' > /dev/null 2>&1; sleep 0.5
hyprctl -i "$sig" dismissnotify > /dev/null 2>&1
[ "$(hyprctl -i "$sig" -j monitors | python3 -c 'import json,sys; m=json.load(sys.stdin); print(len(m), m[0]["name"], m[0]["x"], m[0]["width"])')" = "1 BIG 0 1920" ] ||
    { echo "bar-test: couldn't set up the 1920 x 1080 test screen"; hyprctl -i "$sig" monitors; exit 1; }

mkdir -p "$work/bin" "$work/run" "$work/config/eclipse" "$work/state"
ln -s "$real_runtime/hypr" "$work/run/hypr"
cp "$build/eclipsed" "$work/bin/eclipsed"
ln -s "$build/eclipse-launch" "$work/bin/eclipse-launch" # the side drawer is one of its panels
cat > "$work/config/eclipse/eclipse.conf" <<'CONF'
wallpaper = WALLPAPER
desk_clock = off
desk_media = off
dock = off
launcher_standby = off
idle_lock = 0
idle_screen_off = 0
idle_suspend = 0
CONF
# a plain grey wallpaper: something to right-click on
python3 -I - "$work/wall.png" <<'PY2'
import struct, sys, zlib
w = h = 32
raw = b"".join(b"\0" + bytes((60, 60, 70)) * w for _ in range(h))
c = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
open(sys.argv[1], "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw)) + c(b"IEND", b""))
PY2
sed -i "s|^wallpaper = WALLPAPER$|wallpaper = $work/wall.png|" "$work/config/eclipse/eclipse.conf"
touch "$work/config/eclipse/.welcomed"
env PATH="$work/bin:$PATH" XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" \
    ECLIPSE_DRAWLOG="$work/drawn.txt" WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$work/bin/eclipsed" 2> "$work/eclipsed.log" &
daemon=$!
msg() { XDG_RUNTIME_DIR="$work/run" "$build/eclipse-msg" "$@"; }
val() { sed -n "s/^$1 *= *//p" "$work/config/eclipse/eclipse.conf" | tail -1; }
# How many bar surfaces the test compositor has, and the space reserved at the screen's edges
bars()     { hyprctl -i "$sig" -j layers | grep -c '"eclipse-bar"'; }
reserved() { hyprctl -i "$sig" -j monitors | python3 -c 'import json,sys; print(sum(json.load(sys.stdin)[0]["reserved"]))'; }
wait_for() { for _ in $(seq 30); do eval "$1" && return 0; sleep 0.1; done; return 1; }

echo "bar show / hide (test compositor on $sock)"
wait_for '[ "$(bars)" -ge 1 ]'
check "eclipsed draws a bar" '[ "$(bars)" = 1 ]'
check "which reserves space at the edge" '[ "$(reserved)" -gt 0 ]'
check "status says shown" '[ "$(msg bar status)" = shown ]'

check "bar hide replies hidden" '[ "$(msg bar hide)" = hidden ]'
check "the bar surface is gone" 'wait_for "[ \"\$(bars)\" = 0 ]"'
check "and windows get the space back" 'wait_for "[ \"\$(reserved)\" = 0 ]"'
check "hiding twice is harmless" '[ "$(msg bar hide)" = hidden ] && [ "$(bars)" = 0 ]'

check "bar toggle brings it back" '[ "$(msg bar toggle)" = shown ]'
check "one bar again" 'wait_for "[ \"\$(bars)\" = 1 ]"'
check "space reserved again" 'wait_for "[ \"\$(reserved)\" -gt 0 ]"'

msg bar toggle >/dev/null
echo "bar_position = bottom" >> "$work/config/eclipse/eclipse.conf"
msg reload >/dev/null
check "a config reload while hidden doesn't bring it back" '[ "$(bars)" = 0 ] && [ "$(msg bar status)" = hidden ]'
msg bar show >/dev/null
check "shown after the reload, it is one bar" 'wait_for "[ \"\$(bars)\" = 1 ]"'
screen="$(hyprctl -i "$sig" -j monitors | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["name"])')"
echo "bar.$screen = off" >> "$work/config/eclipse/eclipse.conf"
msg reload >/dev/null
check "bar.$screen = off: no bar on that screen" 'wait_for "[ \"\$(bars)\" = 0 ]" && [ "$(reserved)" = 0 ]'
sed -i "/^bar\./d" "$work/config/eclipse/eclipse.conf"
echo "bar_right.$screen = clock" >> "$work/config/eclipse/eclipse.conf"
msg reload >/dev/null
check "a screen with widgets of its own still gets its bar" 'wait_for "[ \"\$(bars)\" = 1 ]"'
type_into() { WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" "$@"; }
check "Caps Lock off at first" '[ "$(msg lock-keys)" = "caps off" ]'
type_into capslock pause & tk=$!
sleep 0.6
check "Caps Lock on: eclipsed sees it" '[ "$(msg lock-keys)" = "caps on" ]'
wait $tk
type_into capslock capslock pause & tk=$!
sleep 0.6
check "pressed again: off" '[ "$(msg lock-keys)" = "caps off" ]'
wait $tk
# Height and hiding (the bar is at the bottom from here on: bar_position = bottom above)
bar_h() { hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"] == "eclipse-bar": print(l["h"])'; }
# moved as a mouse moves it (motion events; a warp to a headless screen may send surfaces none)
pointer() { WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/pointerdrag" 1920 1080 move "$1" "$2"; }
screen_h="$(hyprctl -i "$sig" -j monitors | python3 -c 'import json,sys; m=json.load(sys.stdin)[0]; print(round(m["height"] / m["scale"]))')"
pointer 200 $((screen_h / 2))   # away from the edge
echo "bar_height = 42" >> "$work/config/eclipse/eclipse.conf"
msg reload >/dev/null
check "bar_height = 42: the bar is 42 tall, with that much (and its gap) reserved" 'wait_for "[ \"\$(bar_h)\" = 42 ]" && [ "$(reserved)" = 50 ]'
echo "bar_autohide = on" >> "$work/config/eclipse/eclipse.conf"
msg reload >/dev/null
check "bar_autohide = on: a one-pixel strip at the edge, nothing reserved" 'wait_for "[ \"\$(bar_h)\" = 1 ]" && [ "$(reserved)" = 0 ]'
pointer 200 $((screen_h - 1))
check "the pointer at the edge brings it out (42 + the 8 px gap)" 'wait_for "[ \"\$(bar_h)\" = 50 ]"'
check "  over the windows: still nothing reserved" '[ "$(reserved)" = 0 ]'
pointer 200 $((screen_h - 20))
sleep 1
check "  it stays out while the pointer is on it" '[ "$(bar_h)" = 50 ]'
pointer 200 $((screen_h / 2))
check "  and goes back to the edge after the pointer leaves" 'wait_for "[ \"\$(bar_h)\" = 1 ]"'
pointer 200 $((screen_h - 1)); sleep 0.3; pointer 200 $((screen_h / 2)); sleep 0.2; pointer 200 $((screen_h - 1))
sleep 1
check "  back in quickly: it stays out" '[ "$(bar_h)" = 50 ]'
pointer 200 $((screen_h / 2))
sed -i "/^bar_autohide/d" "$work/config/eclipse/eclipse.conf"
msg reload >/dev/null
check "bar_autohide off again: the full bar, its space reserved" 'wait_for "[ \"\$(bar_h)\" = 42 ]" && [ "$(reserved)" = 50 ]'

# the side drawer: the pointer against the left edge slides it out; away from it, it goes
sides() { hyprctl -i "$sig" -j layers | grep -c '"eclipse-side"'; }
pointer 200 $((screen_h / 2)); sleep 0.5
pointer 0 $((screen_h / 2))
check "the pointer at the left edge slides out the side drawer" 'wait_for "[ \"\$(sides)\" = 1 ]"'
pointer 60 $((screen_h / 2)); sleep 0.6
check "  moving about on it keeps it" '[ "$(sides)" = 1 ]'
pointer 700 $((screen_h / 2))
check "  away from it, it goes" 'wait_for "[ \"\$(sides)\" = 0 ]"'

# hot edges and corners: the right edge slides in the notifications; the top-left corner opens the power menu
screen_w="$(hyprctl -i "$sig" -j monitors | python3 -c 'import json,sys; m=json.load(sys.stdin)[0]; print(round(m["width"] / m["scale"]))')"
printf 'edge_right = notifications\ncorner_top_left = power\n' >> "$work/config/eclipse/eclipse.conf"; msg reload > /dev/null; sleep 0.8
pointer $((screen_w - 1)) $((screen_h / 2))
check "the pointer at the right edge slides in the notifications" 'wait_for "[ \"\$(sides)\" = 1 ]" && sleep 0.4 && grep -q "^mode:--notifications" "$work/drawn.txt"'
pointer 200 $((screen_h / 2))
check "  away from it, they go" 'wait_for "[ \"\$(sides)\" = 0 ]"'
sleep 1.3
# into the top-left corner the way a mouse goes: along the left edge, close to the corner (the side
# drawer's strip stops short of it, so it doesn't open on the way), then into it
pointer 0 60; sleep 0.4
check "near the corner on the left edge: no side drawer" '[ "$(sides)" = 0 ]'
pointer 0 0
check "the pointer in the top-left corner opens its panel (the power menu)" 'wait_for "hyprctl -i $sig -j layers | grep -q \"\\\"eclipse-launcher\\\"\"" && sleep 0.4 && grep -q "^mode:--power" "$work/drawn.txt"'
pointer $((screen_w - 40)) $((screen_h - 60)) # (off the panel: it is 360 wide, at the left)
check "  moving away from it closes it" 'wait_for "! hyprctl -i $sig -j layers | grep -q \"\\\"eclipse-launcher\\\"\""'
pointer 200 $((screen_h / 2))

# the timer, stopwatch and pomodoro
check "the timer starts paused at 5:00" '[ "$(msg timer)" = "timer paused 5:00" ]'
check "timer start 2: running from 2:00" 'msg timer start 2 | grep -qE "^timer running (2:00|1:59)$"'
sleep 1.3
check "  a second on, it has counted down (shown rounded up)" 'msg timer | grep -qE "^timer running 1:5[89]$"'
msg timer pause > /dev/null; t1="$(msg timer)"; sleep 1.2
check "  paused, it holds ($t1)" '[ "$(msg timer)" = "$t1" ] && echo "$t1" | grep -q paused'
msg timer stopwatch > /dev/null; sleep 2.2
check "the stopwatch counts up ($(msg timer))" 'msg timer | grep -qE "^stopwatch running 0:0[23]$"'
check "pomodoro: 25 minutes of focus" 'msg timer pomodoro | grep -qE "^pomodoro running (25:00|24:59) focus$"'
check "reset: back to the start, paused" '[ "$(msg timer reset)" = "pomodoro paused 25:00 focus" ]'
timers() { hyprctl -i "$sig" -j layers | grep -c '"eclipse-desk-timer"'; }
echo "desk_timer = on" >> "$work/config/eclipse/eclipse.conf"; msg reload > /dev/null
check "desk_timer = on: the timer card on the desktop" 'wait_for "[ \"\$(timers)\" = 1 ]"'

# desktop cards moved with the pointer (a virtual one: tests/pointerdrag); a press that doesn't
# move is still a click
screen_w="$(hyprctl -i "$sig" -j monitors | python3 -c 'import json,sys; m=json.load(sys.stdin)[0]; print(round(m["width"] / m["scale"]))')"
pd() { WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/pointerdrag" "$screen_w" "$screen_h" "$@"; }
layer_xy() { hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"] == sys.argv[1]: print(l["x"], l["y"])' "$1"; }
conf="$work/config/eclipse/eclipse.conf"
printf 'desk_usage = on\ndesk_usage_position = 40,20\ndesk_timer_position = 20,%d\n' $((screen_h - 260)) >> "$conf"; msg reload > /dev/null
check "a card at a place of its own (40,20)" 'wait_for "[ \"\$(layer_xy eclipse-desk-usage)\" = \"40 20\" ]"'
# (the card is 300 x 128 at 40,20; dragged 10 right it is at 50,20: more than 12 px from the
# screen's middle and from the timer card (at 20,h-260), whatever the size of the test window)
pd drag 60 40 70 40; sleep 0.5
moved="$(sed -n 's/^desk_usage_position *= *//p' "$conf" | tail -1)"
check "dragged 10 right, it stays there ($moved; on screen $(layer_xy eclipse-desk-usage))" \
      '[ "$moved" = "50,20" ] && [ "$(layer_xy eclipse-desk-usage)" = "50 20" ]'
# snapping (Serpantinum's): dropped with its middle 6 px left of the screen's, it goes to the middle
pd drag 100 40 $((100 + screen_w / 2 - 6 - 200)) 40; sleep 0.5
moved="$(sed -n 's/^desk_usage_position *= *//p' "$conf" | tail -1)"
check "  6 px off the screen's middle, it snaps to it ($moved)" '[ "$moved" = "$(((screen_w - 300) / 2)),20" ]'
# its bottom-right corner dragged 60 px right: 1.2 times the size (300 -> 360 wide), kept as desk_scale.usage
layer_w() { hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"] == sys.argv[1]: print(l["w"])' "$1"; }
cx0="$(((screen_w - 300) / 2))"
pd drag $((cx0 + 300 - 6)) $((20 + 128 - 6)) $((cx0 + 300 - 6 + 60)) $((20 + 128 - 6)); sleep 0.8
check "dragging a card's corner resizes it (desk_scale.usage = $(val desk_scale.usage); $(layer_w eclipse-desk-usage) wide)" \
      '[ "$(val desk_scale.usage)" = 1.20 ] && wait_for "[ \"\$(layer_w eclipse-desk-usage)\" = 360 ]"'
printf 'desk_scale.usage = 1\n' >> "$conf"; msg reload > /dev/null; sleep 0.6
# right-click on a card: the desktop menu there (the panels eclipsed opens write ECLIPSE_DRAWLOG), Remove first
cardx="$(((screen_w - 300) / 2))"
launcher_up() { hyprctl -i "$sig" -j layers | grep -q '"eclipse-launcher"'; }
pd rclick $((cardx + 20)) 80
check "right-click on a card: the menu, with Remove for it" \
      'wait_for launcher_up && sleep 0.5 && grep -q "^row:Remove this widget" "$work/drawn.txt" && grep -q "^tile:Terminal" "$work/drawn.txt"'
pd click $((cardx + 60)) $((80 + 8 + 20)); sleep 0.8
check "  Remove takes the card away (desk_usage = $(val desk_usage))" '[ "$(val desk_usage)" = off ] && wait_for "! hyprctl -i $sig -j layers | grep -q eclipse-desk-usage"'
wait_for "! launcher_up"; rm -f "$work/drawn.txt"
pd rclick $((cardx + 20)) 80 # (where the card was: the bare wallpaper now)
check "right-click on the wallpaper: the desktop menu (no Remove in it)" \
      'wait_for launcher_up && sleep 0.5 && grep -q "^row:Wallpaper" "$work/drawn.txt" && grep -q "^tile:Night light" "$work/drawn.txt" && ! grep -q "Remove this widget" "$work/drawn.txt"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" escape; wait_for "! launcher_up"
msg timer reset > /dev/null; msg timer stopwatch > /dev/null; msg timer reset > /dev/null
pd click $((20 + 145 + 22)) $((screen_h - 260 + 200 - 38)); sleep 0.4
check "a click (no drag) on the timer card's button still starts it ($(msg timer))" 'msg timer | grep -q "^stopwatch running"'

# the dock (smart): up on an empty workspace; with a window open, tucked into the bottom edge
# until the pointer touches it (the bar to the top first, so that the edge is the dock's)
sed -i 's/^bar_position = bottom$/bar_position = top/; s/^dock = off$/dock = smart/' "$conf"; msg reload > /dev/null; sleep 0.8
dock_h() { hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"] == "eclipse-dock": print(l["h"])'; }
check "the dock is up on an empty workspace ($(dock_h))" 'wait_for "[ \"\$(dock_h)\" = 76 ]"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/minimize-client" > /dev/null 2>&1 & win=$!
check "  a window opens: it tucks away ($(dock_h))" 'wait_for "[ \"\$(dock_h)\" = 2 ]"'
pointer $((screen_w / 2)) $((screen_h - 1))
check "  the pointer at the bottom edge brings it up" 'wait_for "[ \"\$(dock_h)\" = 76 ]"'
pointer $((screen_w / 2)) $((screen_h / 3)); sleep 1
check "  away from it, it goes again" 'wait_for "[ \"\$(dock_h)\" = 2 ]"'
kill $win 2>/dev/null; wait $win 2>/dev/null
check "  the window gone, it is back" 'wait_for "[ \"\$(dock_h)\" = 76 ]"'
# right-click on an app in the dock: its menu (the desktop menu's panel, with the app's own rows);
# "Remove from dock" takes just that one out of dock_apps
printf 'dock_apps = foot kitty\n' >> "$conf"; msg reload > /dev/null; sleep 1
read -r dx dy dw dh < <(hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"] == "eclipse-dock": print(l["x"], l["y"], l["w"], l["h"])')
rm -f "$work/drawn.txt"
pd rclick $((dx + 10 + 29)) $((dy + dh - 34)) # the first icon (foot)
check "right-click on a dock app: its menu ($(grep -m1 '^header:' "$work/drawn.txt"))" \
      'wait_for launcher_up && sleep 0.5 && grep -q "^row:Remove from dock" "$work/drawn.txt" && grep -q "^row:New window" "$work/drawn.txt"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" up up up down enter; sleep 0.8 # (New window, then Remove from dock)
check "  Remove from dock takes just that app away (dock_apps = $(val dock_apps))" '[ "$(val dock_apps)" = kitty ]'
wait_for "! launcher_up"

# rearranging the bar with the pointer: the power button dragged from the right end to the left
# end goes into bar_left, in front of the logo
sed -i '/^bar_left\./d; /^bar_center\./d; /^bar_right\./d; /^bar\./d' "$conf" # (no screen's own lists from earlier)
printf 'bar_left = logo\nbar_center =\nbar_right = power\nbar_style = floating\n' >> "$conf"; msg reload > /dev/null; sleep 0.8
read -r bx by bw bh < <(hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"] == "eclipse-bar": print(l["x"], l["y"], l["w"], l["h"])')
pd drag $((bx + bw - 22)) $((by + bh / 2)) $((bx + 4)) $((by + bh / 2)); sleep 0.8
check "a bar widget dragged to the other end goes there (left: $(val bar_left); right: $(val bar_right))" \
      '[ "$(val bar_left)" = "power logo" ] && [ -z "$(val bar_right)" ]'
# the side bar (bar_position = left): down the left edge, the whole height, reserving its width;
# the widgets one above another (the power button at the top now); a click opens its panel beside
# the bar, level with the widget
printf 'bar_position = left\n' >> "$conf"; msg reload > /dev/null; sleep 1.2
bar_box() { hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"] == "eclipse-bar": print(l["x"], l["y"], l["w"], l["h"])'; }
read -r bx by bw bh < <(bar_box)
check "bar_position = left: a side bar down the left edge (${bw} x ${bh} at $bx,$by; $(reserved) px reserved)" \
      '[ "$bx" -le 12 ] && [ "$bw" -le 70 ] && [ "$bh" -ge $((screen_h - 40)) ] && [ "$(reserved)" -ge "$bw" ]'
pd click $((bx + bw / 2)) $((by + 8 + 15))
check "  its top widget (power) opens its panel beside it ($(layer_xy eclipse-launcher))" \
      'wait_for launcher_up && sleep 0.4 && [ "$(layer_xy eclipse-launcher | cut -d" " -f1)" -ge $((bx + bw)) ]'
pf="$work/run/eclipse-launch.pid"; [ -f "$pf" ] && kill "$(cut -d' ' -f1 "$pf")" 2>/dev/null; wait_for "! launcher_up"
printf 'bar_position = top\n' >> "$conf"; msg reload > /dev/null; sleep 0.8
read -r bx by bw bh < <(bar_box)
check "  back to the top: across it again (${bw} x ${bh})" '[ "$bw" -ge $((screen_w - 40)) ] && [ "$bh" -le 60 ]'
check "bad arguments are refused" 'msg bar sideways 2>&1 | grep -q usage'
check "eclipsed is still running" 'kill -0 $daemon 2>/dev/null && msg ping'

[ -s "$work/eclipsed.log" ] && grep -v "PipeWire\|notification daemon\|pipewire\|tray" "$work/eclipsed.log" | sed 's/^/  log: /' | head -5
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
