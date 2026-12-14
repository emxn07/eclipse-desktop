#!/usr/bin/env bash
# Custom bar widgets (custom.NAME.*) and calendar reminders, with a separate eclipsed in a
# throwaway nested Hyprland and a private D-Bus session. About 90 seconds: a reminder is
# checked at the next whole minute.
#   widgets-test.sh <build>
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: widgets-test.sh <build>}" && pwd)"
if [ -z "${WIDGETS_TEST_INNER:-}" ]; then
    command -v dbus-run-session >/dev/null || { echo "widgets-test: needs dbus-run-session"; exit 77; }
    exec env WIDGETS_TEST_INNER=1 dbus-run-session -- "$0" "$@"
fi
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

real_runtime="$XDG_RUNTIME_DIR"
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false }, xwayland = { enabled = false } })\n' > "$work/hypr.lua"
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 200 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
daemon=""
cleanup() { [ -n "$daemon" ] && kill "$daemon" 2>/dev/null; kill "$hypr_pid" 2>/dev/null; rm -rf "$work" "$real_runtime/ecl-wt"; }
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "widgets-test: the test compositor didn't start"; exit 1; }
run="$real_runtime/ecl-wt"
mkdir -p "$run" "$work/config/eclipse" "$work/state" "$work/cache" "$work/bin"
ln -s "$real_runtime/hypr" "$run/hypr"
ln -s "$build/eclipse-msg" "$work/bin/eclipse-msg" # the widgets report back with it

# An event 10 minutes and 30 seconds from now: its reminder is due at the next whole minute
start="$(date -u -d '+10 min 30 sec' +%Y%m%dT%H%M%SZ)"
end="$(date -u -d '+70 min' +%Y%m%dT%H%M%SZ)"
printf 'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\nUID:t1\r\nSUMMARY:Test seminar\r\nLOCATION:Room 1\r\nDTSTART:%s\r\nDTEND:%s\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n' "$start" "$end" > "$work/test.ics"
echo first > "$work/value"
cat > "$work/config/eclipse/eclipse.conf" <<CONF
wallpaper = none
desk_clock = off
desk_media = off
launcher_standby = off
idle_lock = 0
idle_suspend = 0
bar_right = custom.hello custom.ticks custom.value custom.empty clock
custom.hello.exec = echo hello; echo the tooltip
custom.ticks.exec = echo x >> $work/ticks; wc -l < $work/ticks
custom.ticks.interval = 1
custom.value.exec = cat $work/value
custom.empty.exec = true
calendar.test = $work/test.ics
calendar_remind = 10
CONF
touch "$work/config/eclipse/.welcomed"
env PATH="$work/bin:$PATH" XDG_RUNTIME_DIR="$run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" XDG_CACHE_HOME="$work/cache" \
    WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$build/eclipsed" 2> "$work/eclipsed.log" &
daemon=$!
msg() { XDG_RUNTIME_DIR="$run" "$build/eclipse-msg" "$@"; }
wait_for() { for _ in $(seq "${2:-30}"); do eval "$1" && return 0; sleep 0.1; done; return 1; }

echo "custom widgets and calendar (test compositor on $sock)"
sleep 1.5
check "a widget shows its command's first line" '[ "$(msg custom hello)" = hello ]'
check "an interval of 1 s runs it again and again" 'sleep 3.5; [ "$(wc -l < "$work/ticks")" -ge 4 ]'
echo second > "$work/value"
msg custom value >/dev/null
check "eclipse-msg custom NAME runs it again now" 'wait_for "[ \"\$(msg custom value)\" = second ]"'
check "a command that prints nothing shows nothing" '[ "$(msg custom empty)" = "(nothing shown yet)" ]'
check "an unknown widget is refused" 'msg custom nope 2>&1 | grep -q "no custom.nope"'

check "the next event is known" 'msg calendar | grep -q "^Test seminar at .* (in 10 min)"'
echo "    waiting for the next whole minute (the reminder)…"
check "a reminder 10 minutes before" 'wait_for "grep -qs \"In 10 min: Test seminar\" \"$work/state/eclipse/notifications\"" 750'
check "eclipsed is still running" 'kill -0 $daemon 2>/dev/null && msg ping'
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
