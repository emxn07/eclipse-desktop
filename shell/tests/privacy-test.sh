#!/usr/bin/env bash
# The recording indicator (`privacy` widget, `eclipse-msg privacy`), against a separate
# eclipsed in a throwaway nested Hyprland:
#   1. nothing recording: nothing reported;
#   2. pw-record on the microphone (to /dev/null): reported as the microphone in use;
#   3. a recording of the speakers (what cava does): not reported;
#   4. a program holding /dev/video0 open (opened only, never streamed): reported as a camera.
#
#   privacy-test.sh <build>
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: privacy-test.sh <build>}" && pwd)"
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
command -v Hyprland >/dev/null && command -v pw-record >/dev/null && [ -n "${WAYLAND_DISPLAY:-}" ] || { echo "privacy-test: needs Hyprland, pw-record and a Wayland session"; exit 77; }

real_runtime="$XDG_RUNTIME_DIR"
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false } })\n' > "$work/hypr.lua"
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 60 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
daemon="" helpers=""
cleanup() { for p in $helpers $daemon; do kill "$p" 2>/dev/null; done; kill "$hypr_pid" 2>/dev/null; rm -rf "$work"; }
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "privacy-test: the test compositor didn't start"; exit 1; }

mkdir -p "$work/run" "$work/config/eclipse" "$work/state"
ln -s "$real_runtime/hypr" "$work/run/hypr"
ln -s "$real_runtime/pipewire-0" "$work/run/pipewire-0"
printf 'wallpaper = none\ndesk_clock = off\ndesk_media = off\nlauncher_standby = off\nidle_lock = 0\nidle_suspend = 0\nbar_right = privacy\n' > "$work/config/eclipse/eclipse.conf"
touch "$work/config/eclipse/.welcomed"
env XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" PIPEWIRE_RUNTIME_DIR="$real_runtime" \
    WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$build/eclipsed" 2> "$work/eclipsed.log" &
daemon=$!
msg() { XDG_RUNTIME_DIR="$work/run" "$build/eclipse-msg" "$@"; }
until_says() { for _ in $(seq 30); do msg privacy | grep -q "$1" && return 0; sleep 0.1; done; return 1; }
until_quiet() { for _ in $(seq 30); do [ "$(msg privacy)" = nothing ] && return 0; sleep 0.1; done; return 1; }

echo "recording indicator (test compositor on $sock)"
sleep 1
check "nothing recording: nothing reported" '[ "$(msg privacy)" = nothing ]'

pw-record --target "$(pactl get-default-source 2>/dev/null || echo 0)" /dev/null 2>/dev/null & rec=$!; helpers="$helpers $rec"
check "pw-record on the microphone is reported" 'until_says "^mic pw-record"'
kill $rec; wait $rec 2>/dev/null
check "and forgotten when it stops" 'until_quiet'

pw-record -P stream.capture.sink=true /dev/null 2>/dev/null & rec=$!; helpers="$helpers $rec"
sleep 1.5
check "recording the speakers (as cava does) is not the microphone" '[ "$(msg privacy)" = nothing ]'
kill $rec; wait $rec 2>/dev/null

if [ -e /dev/video0 ] && [ -r /dev/video0 ]; then
    sleep 30 < /dev/video0 & cam=$!; helpers="$helpers $cam"
    check "a program holding /dev/video0 is reported as using the camera" 'until_says "^camera-app sleep"'
    kill $cam; wait $cam 2>/dev/null
    check "and forgotten when it lets go" 'until_quiet'
else
    echo "  skip  no readable /dev/video0"
fi
check "eclipsed is still running" 'kill -0 $daemon 2>/dev/null && msg ping'
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
