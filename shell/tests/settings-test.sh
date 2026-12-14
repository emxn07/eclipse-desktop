#!/usr/bin/env bash
# The Settings panel's typed values (weather town, calendars, notification rules, your own
# widgets), moving bar widgets, and the rows that step through choices, in a throwaway nested Hyprland with its
# own eclipse.conf. Rows are reached with Down, so a new row above one of these moves it:
# update the counts below with it.
#   settings-test.sh <build>
# typekeys types lower case only, and separate words get no space between them: quote "a b".
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: settings-test.sh <build>}" && pwd)"
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

real_runtime="$XDG_RUNTIME_DIR"
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false }, xwayland = { enabled = false } })\n' > "$work/hypr.lua"
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 300 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
cleanup() { kill "$hypr_pid" 2>/dev/null; rm -rf "$work" "$real_runtime/ecl-st"; }
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "settings-test: the test compositor didn't start"; exit 1; }
mkdir -p "$real_runtime/ecl-st" "$work/config/eclipse" "$work/data"
ln -s "$real_runtime/hypr" "$real_runtime/ecl-st/hypr"
conf="$work/config/eclipse/eclipse.conf"
: > "$conf"
# short runtime dir (socket paths); own config, state and history; no eclipsed to tell
L() { env XDG_RUNTIME_DIR="$real_runtime/ecl-st" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data" XDG_STATE_HOME="$work/data" \
          WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$build/eclipse-launch" "$@"; }
keys() { sleep 1.5; WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" "$@"; }
downs() { local n="$1" s=""; for _ in $(seq "$n"); do s="$s down"; done; echo $s; }
ups()   { local n="$1" s=""; for _ in $(seq "$n"); do s="$s up"; done; echo $s; }
# open Settings, press the keys, close it. The test compositor's pointer rests over the panel
# and hovering selects the row under it (which row depends on how big the test compositor's
# window is on your screen), so start with plenty of Up to reach the top.
settings() { L --settings > /dev/null 2>&1 & local lp=$!; keys $(ups 90) "$@" escape; sleep 0.5
              # still open (a step went wrong): close it by its pid file. $lp is the subshell
              # around it, and an orphaned panel would make the next open close both.
              local pf="$real_runtime/ecl-st/eclipse-launch.pid"
              [ -f "$pf" ] && kill "$(cut -d' ' -f1 "$pf")" 2>/dev/null
              wait $lp 2>/dev/null; rm -f "$pf"; }
val() { sed -n "s/^$1 *= *//p" "$conf" | tail -1; }

# Selectable rows, from the top, with an empty eclipse.conf and no notification history
WALL_DIR=1          # Look: Wallpaper folder (then Wallpaper fill)
WALL_FILL=2
WALL_CHANGE=3       # Look: Wallpaper change (fade, circle, wipe, none)
AUTOHIDE=11         # Look: Hide the bar (then Bar height)
BAR_HEIGHT=12
NOTIFY_ANOTHER=22   # Notifications: "Another app…" (no apps yet)
CLOCK_STACKED=24    # Desktop clock: Clock face (line, then stacked, digital)
LOCK_GRACE=33       # When you're away: unlock without a password
DESK_ANALOG=38      # On the desktop: An analog clock (then Processor, memory and disk)
TOWN=44             # Weather: Town
CAL_ADD=46          # Calendars: Add a calendar (none yet)
# From the bottom (Down past the end stays on the last row): Edit keybinds, Edit the settings
# file, Keyboard shortcuts, then Hot corners (4 corners, the right edge), then Apps: Who answers, Claude starts in,
# System monitor, Text editor, Terminal
END=200
TERMINAL_UP=13

echo "settings panel (test compositor on $sock)"

settings $(downs $TOWN) enter leeds enter
check "a town typed in is saved ($(val weather_location))" '[ "$(val weather_location)" = leeds ]'
check "and the weather widget goes on the bar" 'grep -q "^bar_right *=.*weather" "$conf"'

# The row starts with the town in it; after Enter the list is back where it was, so Enter
# again edits the same row
settings $(downs $TOWN) enter x enter enter y enter
check "the current town is there to edit, and the list keeps its place ($(val weather_location))" '[ "$(val weather_location)" = leedsxy ]'

settings $(downs $TOWN) enter z escape
check "Esc while typing saves nothing" '[ "$(val weather_location)" = leedsxy ]'

settings $(downs $TOWN) enter backspace backspace backspace backspace backspace backspace backspace enter
check "an emptied town is removed" '! grep -q "^weather_location" "$conf"'

settings $(downs $CAL_ADD) enter /tmp/uni.ics enter enter
check "a calendar is added, named after its file ($(grep '^calendar\.' "$conf"))" '[ "$(val calendar.uni)" = /tmp/uni.ics ]'
settings $(downs $CAL_ADD) delete
check "Delete on a calendar removes it" '! grep -q "^calendar\." "$conf"'

# addresses are pasted, not typed: Ctrl + V takes the clipboard's first line (the test
# compositor's clipboard, held by a wl-copy of our own)
url='https://Calendar.Example.com/ical/A%40B/private-XYZ/basic.ics'
WAYLAND_DISPLAY="$real_runtime/$sock" wl-copy --foreground "$url" & copier=$!
sleep 0.5
settings $(downs $CAL_ADD) enter ctrl+v enter enter
kill $copier 2>/dev/null; wait $copier 2>/dev/null
check "Ctrl + V pastes an address; named after its site ($(grep '^calendar\.' "$conf" | cut -c1-40)...)" '[ "$(val calendar.example-com)" = "$url" ]'
settings $(downs $CAL_ADD) delete

# with no calendars, the next selectable row after "Add a calendar" is "Add a widget"
settings $(downs $((CAL_ADD + 1))) enter disk enter "echo hi" enter
check "a widget of your own: its command" '[ "$(val custom.disk.exec)" = "echo hi" ]'
check "  updated every minute" '[ "$(val custom.disk.interval)" = 60 ]'
check "  and on the bar" 'grep -q "^bar_right *=.*custom\.disk" "$conf"'
settings $(downs $((CAL_ADD + 1))) delete
check "Delete on it removes all its lines and takes it off the bar" '! grep -q "custom\.disk" "$conf"'

settings $(downs $NOTIFY_ANOTHER) enter discord enter
check "a rule for an app typed in: silent" '[ "$(val notify_app.discord)" = silent ]'
settings $(downs $NOTIFY_ANOTHER) enter
check "Enter on its row: ignore" '[ "$(val notify_app.discord)" = ignore ]'
settings $(downs $NOTIFY_ANOTHER) enter
check "and again: back to as usual (the line goes)" '! grep -q "^notify_app" "$conf"'

settings $(downs $LOCK_GRACE) enter
check "unlock without a password: 5 s -> 10 s" '[ "$(val lock_grace)" = 10 ]'

# The bar's widgets in their order: left (claude logo search wallpaper workspaces taskbar title),
# middle (clock), right. Shift + Up/Down moves the selected one, and it stays selected.
FIRST_WIDGET=$((CAL_ADD + 2))   # claude, after "Add a widget"
TITLE=$((FIRST_WIDGET + 6))
CLOCK=$((FIRST_WIDGET + 7))
settings $(downs $FIRST_WIDGET) shift+down shift+down
check "Shift + Down twice moves a widget two places ($(val bar_left))" '[ "$(val bar_left)" = "logo search claude wallpaper workspaces taskbar title" ]'
settings $(downs $FIRST_WIDGET) shift+up
check "Shift + Up on the first one does nothing" '[ "$(val bar_left)" = "logo search claude wallpaper workspaces taskbar title" ]'
settings $(downs $TITLE) shift+down
check "the window title skips the middle: to the start of the right ($(val bar_right | cut -c1-20)...)" \
      '[ "$(val bar_left)" = "logo search claude wallpaper workspaces taskbar" ] && [ "$(val bar_right | cut -d" " -f1)" = title ] && ! grep -q "^bar_center" "$conf"'
settings $(downs $((TITLE + 1))) shift+up   # it is now below the clock, first on the right
check "  and back to the end of the left" '[ "$(val bar_left)" = "logo search claude wallpaper workspaces taskbar title" ] && [ "$(val bar_right | cut -d" " -f1)" = privacy ]'
settings $(downs $CLOCK) shift+up
check "the clock up to the end of the left; the middle stays empty" \
      '[ "$(val bar_left)" = "logo search claude wallpaper workspaces taskbar title clock" ] && grep -q "^bar_center *= *$" "$conf"'
settings $(downs $CLOCK) shift+down
check "  and down into the empty middle" '[ "$(val bar_center)" = clock ] && [ "$(val bar_left | wc -w)" = 7 ]'

settings $(downs $WALL_DIR) enter /x enter
check "the wallpaper folder ($(val wallpaper_dir))" '[ "$(val wallpaper_dir)" = "~/Pictures/Wallpapers/x" ]'
settings $(downs $WALL_DIR) enter ctrl+u enter
check "  emptied: back to the usual one" '! grep -q "^wallpaper_dir" "$conf"'

settings $(downs $WALL_CHANGE) enter
check "wallpaper change: fade -> circle" '[ "$(val wallpaper_transition)" = circle ]'
settings $(downs $DESK_ANALOG) enter
check "an analog clock on the desktop: on" '[ "$(val desk_analog)" = on ]'
sed -i '/^desk_analog/d' "$conf" # (it adds a row under itself; off again for the counts below)
settings $(downs $CLOCK_STACKED) enter
check "clock face, Enter once: stacked" '[ "$(val desk_clock_style)" = stacked ]'
settings $(downs $AUTOHIDE) enter
check "hide the bar: on" '[ "$(val bar_autohide)" = on ]'
settings $(downs $BAR_HEIGHT) enter
check "bar height: 34 -> 38" '[ "$(val bar_height)" = 38 ]'

settings $(downs $WALL_FILL) enter enter
check "wallpaper fill: cover -> fit -> center ($(val wallpaper_fill))" '[ "$(val wallpaper_fill)" = center ]'

settings $(downs $END) $(ups $TERMINAL_UP) enter ctrl+u kitty enter
check "the terminal ($(val terminal))" '[ "$(val terminal)" = kitty ]'
settings $(downs $END) $(ups $TERMINAL_UP) enter ctrl+u enter
check "  emptied: back to the usual one" '! grep -q "^terminal" "$conf"'

# A second screen (headless, in the test compositor): the Screens rows appear above
# "Your own widgets": Bar on A, A has its own, Bar on B, B has its own
HYPRLAND_INSTANCE_SIGNATURE="$sig" hyprctl output create headless > /dev/null
sleep 1
mapfile -t mons < <(HYPRLAND_INSTANCE_SIGNATURE="$sig" hyprctl -j monitors | python3 -c 'import json,sys; [print(m["name"]) for m in json.load(sys.stdin)]')
second="${mons[1]:-}"
if [ -z "$second" ]; then bad "a second screen in the test compositor"; else
    OWN2=$((CAL_ADD + 4))
    ARRANGE=$((CAL_ADD + 6))  # after "Add a widget": which bar is being arranged
    settings $(downs $OWN2) enter
    check "$second gets widgets of its own, copied from the shared bar" \
          '[ "$(val "bar_left\.$second")" = "$(val bar_left)" ] && grep -q "^bar_right\.$second" "$conf"'
    # Arranging: shared -> the second screen's; Down skips the hint and heading to its first widget
    settings $(downs $ARRANGE) enter down shift+down
    check "  Shift + Down moves a widget on that screen only ($(val "bar_left\.$second" | cut -d" " -f1-3)...)" \
          '[ "$(val "bar_left\.$second" | cut -d" " -f1-2)" = "search logo" ] && [ "$(val bar_left | cut -d" " -f1-2)" = "logo search" ]'
    settings $(downs $OWN2) enter
    check "  switched off: its lines go" '! grep -q "^bar_[a-z]*\.$second" "$conf"'
fi

# ---- the control centre (eclipse-launch --control). Its tiles: Wi-Fi, Bluetooth (with an
# adapter), Do Not Disturb, Night light (with hyprsunset), Stay awake, Power mode (with
# power-profiles-daemon), Dark mode, Screenshot, Settings, three to a line. Only Dark mode and
# Settings are pressed here: the others act on this computer for real.
echo "control centre"
control() { L --control > /dev/null 2>&1 & local lp=$!; keys $(ups 90) "$@" escape; sleep 0.5
            local pf="$real_runtime/ecl-st/eclipse-launch.pid"
            [ -f "$pf" ] && kill "$(cut -d' ' -f1 "$pf")" 2>/dev/null
            wait $lp 2>/dev/null; rm -f "$pf"; }
before=2 # Wi-Fi, Do Not Disturb
busctl --system tree org.bluez 2>/dev/null | grep -qE 'hci[0-9]+$' && before=$((before + 1))
command -v hyprsunset > /dev/null && before=$((before + 1))
before=$((before + 1)) # Stay awake
for svc in "org.freedesktop.UPower.PowerProfiles /org/freedesktop/UPower/PowerProfiles" "net.hadess.PowerProfiles /net/hadess/PowerProfiles"; do
    set -- $svc
    if busctl --system get-property "$1" "$2" "$1" ActiveProfile > /dev/null 2>&1; then before=$((before + 1)); break; fi
done
# Dark mode is tile number $before (from 0): from the first tile, Down a line at a time, then Right
to_dark="down $(downs $((before / 3))) $(for _ in $(seq $((before % 3))); do printf 'right '; done)"
: > "$conf"
control $to_dark enter
check "Dark mode tile, reached a line at a time with Down and then Right: light mode" '[ "$(val theme_mode)" = light ]'
control $to_dark enter
check "  pressed again: dark" '[ "$(val theme_mode)" = dark ]'
# Settings is two tiles on: Right, Right, Enter opens it; there, Wallpaper fill is the third row
control $to_dark right right enter $(ups 90) down down enter
check "the Settings tile opens Settings (whose third row then changes the fill: $(val wallpaper_fill))" '[ "$(val wallpaper_fill)" = fit ]'

# ---- the wallpaper carousel: Down picks the first colour chip (red), Enter sets the middle card
# (it lists the pictures in your own wallpaper folder; only this test's settings file is written)
echo "wallpaper carousel"
: > "$conf"
L --wallpaper > /dev/null 2>&1 & lp=$!
keys down enter escape; sleep 0.5
pf="$real_runtime/ecl-st/eclipse-launch.pid"; [ -f "$pf" ] && kill "$(cut -d' ' -f1 "$pf")" 2>/dev/null; wait $lp 2>/dev/null; rm -f "$pf"
picked="$(val wallpaper)"
hues="${XDG_CACHE_HOME:-$HOME/.cache}/eclipse/wallpaper-colours"
if grep -q "	0$" "$hues" 2>/dev/null; then
    check "the red chip, then Enter: a red picture is set ($(basename "$picked"))" '[ -n "$picked" ] && grep -F " $picked	" "$hues" | tail -1 | grep -q "	0$"'
else
    ok "(no red pictures in the wallpaper folder: the red chip has nothing to set)"
fi

# ---- Settings as a window, on a screen big enough for its sidebar (a headless 1920 x 1080
# screen added to the test compositor): Down still walks every row, page after page, and a
# click on a sidebar entry goes to that page
echo "the Settings window"
HYPRLAND_INSTANCE_SIGNATURE="$sig" hyprctl output create headless BIG > /dev/null
sleep 0.5
hyprctl -i "$sig" eval 'hl.monitor({ output = "BIG", mode = "1920x1080@60", position = "3000x0", scale = 1 })' > /dev/null 2>&1
sleep 1
: > "$conf"
big() { L --settings --output BIG > /dev/null 2>&1 & local lp=$!; keys "$@" escape; sleep 0.5
        local pf="$real_runtime/ecl-st/eclipse-launch.pid"
        [ -f "$pf" ] && kill "$(cut -d' ' -f1 "$pf")" 2>/dev/null
        wait $lp 2>/dev/null; rm -f "$pf"; }
# Look (7 rows), Bar (9), then Clock: its first row is the 24-hour clock
big $(downs 16) enter
check "Down walks on into the next pages: the 17th row is Clock's 24-hour switch ($(val clock_format))" 'val clock_format | grep -q "%I:%M %p"'
: > "$conf"
# (the virtual pointer spans the box round all the screens: its corner and size)
read -r lx ly lw lh bx < <(hyprctl -i "$sig" -j monitors | python3 -c '
import json, sys
ms = json.load(sys.stdin)
x0, y0 = min(m["x"] for m in ms), min(m["y"] for m in ms)
x1 = max(round(m["x"] + m["width"] / m["scale"]) for m in ms); y1 = max(round(m["y"] + m["height"] / m["scale"]) for m in ms)
big = [m for m in ms if m["name"] == "BIG"][0]
print(x0, y0, x1 - x0, y1 - y0, big["x"])')
L --settings --output BIG > /dev/null 2>&1 & lp=$!; sleep 1.5
# the window is 1000 x 640, in the middle of the screen; under its 52-high title, the search box
# (34 high, 2 below it, 8 above the pages), then the pages: as high as 16 of them fit (at most
# 36: 536 / 16 = 33.5). Clock is the third
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/pointerdrag" "$lw" "$lh" click $((bx - lx + 460 + 100)) $((220 + 52 + 2 + 34 + 8 + 2 * 67 / 2 + 67 / 4 - ly)) > /dev/null 2>&1
keys enter escape; sleep 0.5
pf="$real_runtime/ecl-st/eclipse-launch.pid"; [ -f "$pf" ] && kill "$(cut -d' ' -f1 "$pf")" 2>/dev/null; wait $lp 2>/dev/null; rm -f "$pf"
check "a click on Clock in the sidebar, then Enter: its first row ($(val clock_format))" 'val clock_format | grep -q "%I:%M %p"'
: > "$conf"
big material enter
check "typing searches every page: \"material\", then Enter, switches the material clock on ($(val bar_clock))" '[ "$(val bar_clock)" = material ]'

# The dock's apps, typed in: names that find no installed app are named while typing (foot is
# installed for the tests; nosuchapp isn't)
: > "$conf"
rm -f "$work/drawn.txt"
ECLIPSE_DRAWLOG="$work/drawn.txt" L --settings --output BIG > /dev/null 2>&1 & lp=$!
keys "its apps" enter ctrl+u "foot nosuchapp" # (the box starts with the list as it is)
sleep 0.8
check "the dock's apps, typed: the one not installed is named ($(grep -m1 'Not installed\|found' "$work/drawn.txt" | cut -c1-60))" \
      'grep -q "Not installed (left out): nosuchapp" "$work/drawn.txt"'
keys escape escape; sleep 0.5
pf="$real_runtime/ecl-st/eclipse-launch.pid"; [ -f "$pf" ] && kill "$(cut -d' ' -f1 "$pf")" 2>/dev/null; wait $lp 2>/dev/null; rm -f "$pf"

[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
