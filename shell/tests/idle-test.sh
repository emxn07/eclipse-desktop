#!/usr/bin/env bash
# Tests locking when idle, without touching the session you are sitting in.
#
# A second Hyprland is started (an ordinary window) and a separate eclipsed runs inside it
# with its own config, runtime and state folders: lock after two seconds idle, never
# suspend. Its "eclipse-lock" is the test build that accepts any password.
#   1. before the lock screen has ever been verified, idling must NOT lock;
#   2. once it has, idling locks;
#   3. while "awake" is on, idling does not lock;
#   4. eclipsed holds a logind inhibitor so it can lock before the machine sleeps.
# Leave the pointer outside the test window while it runs: moving over it counts as activity.
#
#   idle-test.sh <build>      (the folder holding eclipsed and tests/)
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: idle-test.sh <build>}" && pwd)"
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
command -v Hyprland >/dev/null && [ -n "${WAYLAND_DISPLAY:-}" ] || { echo "idle-test: needs Hyprland and a Wayland session"; exit 77; }

real_runtime="$XDG_RUNTIME_DIR"
cat > "$work/hypr.lua" <<'LUA'
hl.config({
    misc = { disable_hyprland_logo = true, disable_splash_rendering = true, allow_session_lock_restore = true },
    animations = { enabled = false },
})
LUA
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 120 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
daemon=""
cleanup() { [ -n "$daemon" ] && kill "$daemon" 2>/dev/null; pkill -f "$work/bin/" 2>/dev/null; kill "$hypr_pid" 2>/dev/null; rm -rf "$work"; }
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "idle-test: the test compositor didn't start"; exit 1; }
locked() { [ "$(hyprctl -i "$sig" locked 2>/dev/null)" = "$1" ]; }
wait_locked() { for _ in $(seq "${2:-60}"); do locked "$1" && return 0; sleep 0.1; done; return 1; }

# An eclipsed of its own: nothing shared with the real one except the compositor socket.
mkdir -p "$work/bin" "$work/run" "$work/config/eclipse" "$work/state"
ln -s "$real_runtime/hypr" "$work/run/hypr"
cp "$build/eclipsed" "$work/bin/eclipsed"
ln -s "$build/tests/eclipse-lock-accept" "$work/bin/eclipse-lock"
cat > "$work/config/eclipse/eclipse.conf" <<'CONF'
wallpaper = none
desk_clock = off
launcher_standby = off
idle_lock = 0.03
idle_screen_off = 0
idle_suspend = 0
lock_before_sleep = on
CONF
touch "$work/config/eclipse/.welcomed"
start() {
    env XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" \
        WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$work/bin/eclipsed" 2> "$work/eclipsed.log" &
    daemon=$!
    sleep 1
}
msg() { XDG_RUNTIME_DIR="$work/run" "$build/eclipse-msg" "$@"; }
type_into() { WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" "$@"; }

inhibitors() { systemd-inhibit --list --no-pager 2>/dev/null | grep -c "Eclipse.*sleep.*delay"; }
had="$(inhibitors)"   # the real eclipsed may hold one already

echo "idle and sleep (test compositor on $sock)"
start
check "eclipsed is running in the test compositor" 'kill -0 $daemon 2>/dev/null && [ "$(msg ping; echo $?)" = 0 ]'
check "it holds a logind sleep inhibitor" '[ "$(inhibitors)" -eq $((had + 1)) ]'

sleep 4
check "never verified: idling does not lock" 'locked false'

mkdir -p "$work/state/eclipse"; touch "$work/state/eclipse/lock-verified"
type_into a          # activity, so the idle clock starts again
check "verified: idling locks" 'wait_locked true 60'
type_into x enter
check "and it unlocks again" 'wait_locked false 30'

check "awake mode switches on" '[ "$(msg awake on)" = on ]'
type_into a
sleep 4
check "awake: idling does not lock" 'locked false'
msg awake off >/dev/null

kill "$daemon"; wait "$daemon" 2>/dev/null; daemon=""
sleep 0.3
check "the inhibitor is released when eclipsed exits" '[ "$(inhibitors)" -eq "$had" ]'
[ -s "$work/eclipsed.log" ] && grep -v "PipeWire\|notification daemon\|pipewire" "$work/eclipsed.log" | sed 's/^/  log: /' | head -5
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
