#!/usr/bin/env bash
# Notification rules and placement, with a separate eclipsed in a throwaway nested Hyprland
# and a private D-Bus session (so it can be the notification daemon while yours runs):
#   notify_position = bottom-left; notify_app.chatty = silent, .spam = ignore, .brief = 1000
#
#   notify-test.sh <build>
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: notify-test.sh <build>}" && pwd)"
if [ -z "${NOTIFY_TEST_INNER:-}" ]; then
    command -v dbus-run-session >/dev/null && command -v notify-send >/dev/null || { echo "notify-test: needs dbus-run-session and notify-send"; exit 77; }
    exec env NOTIFY_TEST_INNER=1 dbus-run-session -- "$0" "$@"
fi
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

real_runtime="$XDG_RUNTIME_DIR"
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false } })\n' > "$work/hypr.lua"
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
[ -n "$sig" ] && [ -n "$sock" ] || { echo "notify-test: the test compositor didn't start"; exit 1; }

mkdir -p "$work/run" "$work/config/eclipse" "$work/state"
ln -s "$real_runtime/hypr" "$work/run/hypr"
cat > "$work/config/eclipse/eclipse.conf" <<'CONF'
wallpaper = none
desk_clock = off
desk_media = off
launcher_standby = off
idle_lock = 0
idle_suspend = 0
notify_position = bottom-left
notify_app.chatty = silent
notify_app.Spam = ignore
notify_app.brief = 1000
CONF
touch "$work/config/eclipse/.welcomed"
env XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" \
    WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$build/eclipsed" 2> "$work/eclipsed.log" &
daemon=$!
msg() { XDG_RUNTIME_DIR="$work/run" "$build/eclipse-msg" "$@"; }
popup() { hyprctl -i "$sig" -j layers | python3 -c '
import json, sys
for mon in json.load(sys.stdin).values():
    for level in mon["levels"].values():
        for l in level:
            if l["namespace"] == "eclipse-notifications": print(l["x"], l["y"], l["w"], l["h"])'; }
screen_h() { hyprctl -i "$sig" -j monitors | python3 -c 'import json,sys; m = json.load(sys.stdin)[0]; print(int(m["height"] / m["scale"]))'; }  # logical, like the layer's
history() { cat "$work/state/eclipse/notifications" 2>/dev/null; }
wait_for() { for _ in $(seq 30); do eval "$1" && return 0; sleep 0.1; done; return 1; }

echo "notification rules (test compositor on $sock)"
sleep 1
notify-send -a normal "Hello" "an ordinary one"
check "an ordinary notification pops up" 'wait_for "[ -n \"\$(popup)\" ]"'
read -r x y w h <<< "$(popup)"
check "bottom-left: at the left edge, near the bottom" '[ "$x" -le 20 ] && [ $((y + h)) -ge $(( $(screen_h) - 20 )) ]'
msg notifications dismiss
wait_for '[ -z "$(popup)" ]'

notify-send -a chatty "Chatter" "silenced app"
sleep 0.6
check "a silent app doesn't pop up" '[ -z "$(popup)" ]'
check "but is kept in the history" 'history | grep -q "Chatter"'

notify-send -a spam "Junk" "ignored app"
sleep 0.6
check "an ignored app doesn't pop up" '[ -z "$(popup)" ]'
check "and isn't kept either (any case of its name)" '! history | grep -q "Junk"'

notify-send -a brief "Quick" "1 s rule"
check "an app with its own time pops up" 'wait_for "[ -n \"\$(popup)\" ]"'
sleep 1.6
check "and goes after its 1000 ms" '[ -z "$(popup)" ]'

notify-send -a chatty -u critical "Alarm" "critical from a silenced app"
check "a critical one from a silenced app still pops up" 'wait_for "[ -n \"\$(popup)\" ]"'
msg notifications dismiss
check "eclipsed is still running" 'kill -0 $daemon 2>/dev/null && msg ping'
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
