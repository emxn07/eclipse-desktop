#!/usr/bin/env bash
# The launcher's dmenu mode, emoji picker and media seek bar, in a throwaway nested Hyprland and a private
# D-Bus session (the emoji picker's "copied" notification must not reach your screen).
#   launch-test.sh <build>
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: launch-test.sh <build>}" && pwd)"
if [ -z "${LAUNCH_TEST_INNER:-}" ]; then
    command -v dbus-run-session >/dev/null && command -v wl-paste >/dev/null || { echo "launch-test: needs dbus-run-session and wl-clipboard"; exit 77; }
    exec env LAUNCH_TEST_INNER=1 dbus-run-session -- "$0" "$@"
fi
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

real_runtime="$XDG_RUNTIME_DIR"
# No Xwayland: in a nested Hyprland it can take the compositor down when a client goes away
# while a virtual keyboard is still typing (seen with Hyprland 0.57.2; not on the real desktop).
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false }, xwayland = { enabled = false } })\n' > "$work/hypr.lua"
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 90 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
cleanup() { kill "$hypr_pid" 2>/dev/null; rm -rf "$work" "$real_runtime/ecl-lt"; }
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "launch-test: the test compositor didn't start"; exit 1; }
mkdir -p "$real_runtime/ecl-lt" "$work/config/eclipse" "$work/data"
ln -s "$real_runtime/hypr" "$real_runtime/ecl-lt/hypr"
# short runtime dir (socket paths), own config and launch history
L() { env XDG_RUNTIME_DIR="$real_runtime/ecl-lt" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data" XDG_STATE_HOME="$work/data" \
          WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$build/eclipse-launch" "$@"; }
keys() { sleep 1.5; WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" "$@"; }
# The launcher in the background, the keys in the foreground; then its exit status
run() { local input="$1"; shift; local k="$1"; shift
        printf "$input" | L "$@" > "$work/out" & local lp=$!
        keys $k; wait $lp; }

echo "launcher: dmenu and emoji (test compositor on $sock)"
run 'apple\nbanana\ncherry\n' "ban enter" --dmenu --prompt Fruit; st=$?
check "dmenu prints the line picked" '[ $st -eq 0 ] && [ "$(cat "$work/out")" = banana ]'
run 'apple\nbanana\n' escape --dmenu; st=$?
check "Escape prints nothing, status 1" '[ $st -eq 1 ] && [ ! -s "$work/out" ]'
run 'apple\nbanana\n' "kiwi enter" --dmenu; st=$?
check "nothing matching: what was typed is printed" '[ $st -eq 0 ] && [ "$(cat "$work/out")" = kiwi ]'

run '' "fire enter" --emoji
sleep 0.5
got="$(WAYLAND_DISPLAY="$sock" timeout 3 wl-paste -n 2>/dev/null)"
check "the emoji picker copies the emoji (fire: $got)" '[ "$got" = "🔥" ]'
run '' "heart enter" --emoji
sleep 0.5
got="$(WAYLAND_DISPLAY="$sock" timeout 3 wl-paste -n 2>/dev/null)"
check "heart finds a different one ($got)" '[ -n "$got" ] && [ "$got" != "🔥" ]'
# The media panel's seek bar, against the stand-in player (tests/media-player.py, 3:00 long)
python3 "$(dirname "$0")/media-player.py" Tester "Test Song" "Test Artist" "" > "$work/player.log" 2>&1 & player=$!
for _ in $(seq 50); do grep -q ready "$work/player.log" && break; sleep 0.1; done
L --media > /dev/null 2>&1 & lp=$!
keys up up up right        # to the top: the player card; Right moves on 5 % of the track
sleep 1.5
keys escape; wait $lp 2>/dev/null
kill $player 2>/dev/null
pos="$(grep -o 'SetPosition /track/1 [0-9]*' "$work/player.log" | tail -1 | awk '{print $3}')"
check "Right on the seek bar asks the player to move on (to ${pos:-nothing} µs)" '[ -n "$pos" ] && [ "$pos" -gt 30000000 ] && [ "$pos" -lt 180000000 ]'
# Into the dock from the launcher: Ctrl + D (as a right-click) on an app puts it at the end of
# dock_apps; again, takes it out (foot: installed for the tests' terminals)
conf="$work/config/eclipse/eclipse.conf"
printf 'dock_apps = kitty\n' >> "$conf"
L > /dev/null 2>&1 & lp=$!
keys foot ctrl+d
sleep 0.6
check "Ctrl + D on an app in the launcher: into the dock ($(sed -n 's/^dock_apps *= *//p' "$conf" | tail -1))" \
      '[ "$(sed -n "s/^dock_apps *= *//p" "$conf" | tail -1)" = "kitty foot" ]'
keys ctrl+d
sleep 0.6
check "  again: out of it ($(sed -n 's/^dock_apps *= *//p' "$conf" | tail -1))" '[ "$(sed -n "s/^dock_apps *= *//p" "$conf" | tail -1)" = kitty ]'
keys escape; wait $lp 2>/dev/null
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
