#!/usr/bin/env bash
# The agent's plumbing, in a throwaway Hyprland with its own D-Bus session and a sandboxed
# eclipsed: eclipse-msg get / set / unset (and that settings which run commands are refused),
# the agent's state as eclipsed keeps it, the Claude panel (eclipse-launch --agent) drawing an
# answer and following it as it is written, and `? request` in the launcher handing it to
# eclipse-agent. Claude itself is not run: a stand-in eclipse-agent records what it was asked.
#
#   shell/tests/agent-test.sh shell/build
set -u
build="$(cd "${1:?usage: agent-test.sh <build>}" && pwd)"
if [ -z "${AGENT_TEST_INNER:-}" ]; then
    command -v dbus-run-session >/dev/null || { echo "agent-test: needs dbus-run-session"; exit 77; }
    exec env AGENT_TEST_INNER=1 dbus-run-session -- "$0" "$@"
fi
# The test compositor is a window in your session: while that is locked it gets no frames, so
# nothing in it is drawn again after the first frame
if [ "$(hyprctl locked 2>/dev/null)" = true ]; then echo "agent-test: the screen is locked; unlock it and run this again"; exit 77; fi
work="$(mktemp -d)"
fails=0
ok()    { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()   { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

real_runtime="$XDG_RUNTIME_DIR"
# Hyprland writes its WAYLAND_DISPLAY, DISPLAY and HYPRLAND_INSTANCE_SIGNATURE into the systemd
# user manager (past dbus-run-session): put the real session's back afterwards
saved_env="$(systemctl --user show-environment 2>/dev/null | grep -E '^(WAYLAND_DISPLAY|DISPLAY|HYPRLAND_INSTANCE_SIGNATURE)=')"
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false }, xwayland = { enabled = false } })\n' > "$work/hypr.lua"
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 120 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
daemon=""
cleanup() {
    [ -n "$daemon" ] && kill "$daemon" 2>/dev/null
    pkill -P "$hypr_pid" 2>/dev/null; kill "$hypr_pid" 2>/dev/null
    for _ in 1 2 3 4 5; do # (Hyprland forks; on NixOS it runs as .Hyprland-wrapp)
        pgrep -f -- "$work/hypr.lua" > /dev/null || break
        pkill -f -- "$work/hypr.lua"; sleep 0.5
    done
    pkill -9 -f -- "$work/hypr.lua" 2>/dev/null; sleep 0.3 # it can ignore a polite one
    pgrep -f -- "$work/hypr.lua" > /dev/null && echo "agent-test: the test compositor is still running: kill it by hand"
    [ -n "$saved_env" ] && systemctl --user set-environment $saved_env 2>/dev/null
    [ -n "$sig" ] && rm -rf "${real_runtime:?}/hypr/${sig:?}"
    [ -n "$sock" ] && ! ss -xlH 2>/dev/null | grep -q "$real_runtime/$sock " && rm -f "${real_runtime:?}/${sock:?}" "${real_runtime:?}/${sock:?}.lock"
    rm -rf "$work"
}
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "agent-test: the test compositor didn't start"; exit 1; }

mkdir -p "$work/run" "$work/config/eclipse" "$work/state" "$work/bin"
ln -s "$real_runtime/hypr" "$work/run/hypr"
conf="$work/config/eclipse/eclipse.conf"
cat > "$conf" <<'CONF'
wallpaper = none
desk_clock = off
desk_media = off
launcher_standby = off
idle_lock = 0
idle_suspend = 0
bar_style = plain
CONF
touch "$work/config/eclipse/.welcomed"
# the stand-in agent: records its arguments
cat > "$work/bin/eclipse-agent" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$work/agent-calls"
EOF
chmod +x "$work/bin/eclipse-agent"
E() { env PATH="$work/bin:$build:$PATH" XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" \
          WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$@"; }
E "$build/eclipsed" 2> "$work/eclipsed.log" &
daemon=$!
msg() { XDG_RUNTIME_DIR="$work/run" "$build/eclipse-msg" "$@"; }
for _ in $(seq 50); do [ "$(msg ping 2>/dev/null)" = ok ] && break; sleep 0.1; done

echo "eclipse-msg: settings"
check "get reads a setting as written" '[ "$(msg get bar_style)" = plain ]'
check "get of a setting not in the file" '[ "$(msg get dock)" = "(not set)" ]'
# (eclipse-msg prints nothing for "ok": its exit status says it was done)
check "set changes it in eclipse.conf" 'msg set bar_style islands && grep -qx "bar_style *= *islands" "$conf"'
check "set takes a value with spaces" 'msg set clock_format "%H:%M %a" && [ "$(msg get clock_format)" = "%H:%M %a" ]'
check "unset takes it out again" 'msg unset clock_format && ! grep -q "^clock_format" "$conf"'
check "a setting that runs a command is refused" '! msg set claude rm -rf ~ 2>/dev/null && ! grep -q "^claude" "$conf"'
check "so is a custom widget" '! msg set custom.x.command touch /tmp/x 2>/dev/null'
check "and a name that isn't one" '! msg set "bad;name" 1 2>/dev/null'

echo "eclipse-msg: the agent"
check "idle at first" '[ "$(msg agent status)" = idle ]'
msg agent working what is my battery level > /dev/null
check "working: the question is kept" '[ "$(msg agent status)" = "working what is my battery level" ]'
mkdir -p "$work/run/eclipse-agent"
printf 'what is my battery level' > "$work/run/eclipse-agent/question"
printf 'It is at 80%% and charging.' > "$work/run/eclipse-agent/answer"
echo done > "$work/run/eclipse-agent/state"
msg agent done > /dev/null
check "done: idle again" '[ "$(msg agent status)" = idle ]'
sleep 0.5
check "done: the answer comes as a notification" 'hyprctl -i "$sig" -j layers | grep -q "eclipse-notification"'
msg notifications dismiss > /dev/null

echo "the Claude panel"
log="$work/draw.log"
E env ECLIPSE_DRAWLOG="$log" "$build/eclipse-launch" --agent > /dev/null 2>&1 & lp=$!
sleep 1.5
check "it draws the answer" 'grep -q "line:It is at 80% and charging." "$log"'
viewer="$(cat "$work/run/eclipse-agent/viewing" 2>/dev/null)"
check "it says it is showing it (no notification needed; $viewer: $(cat /proc/$viewer/comm 2>/dev/null))" '[ -n "$viewer" ] && [ "$(cat /proc/$viewer/comm 2>/dev/null)" = eclipse-launch ]'
# a new answer being written: the panel follows it
sleep 300 & fake=$!
echo $fake > "$work/run/eclipse-agent/pid"
echo working > "$work/run/eclipse-agent/state"
printf 'Turning it' > "$work/run/eclipse-agent/answer"
sleep 0.6
check "while it works, the words so far" 'grep -q "line:Turning it" "$log"'
printf ' down to 30%%.' >> "$work/run/eclipse-agent/answer"
sleep 0.6
check "and more as they arrive" 'grep -q "line:Turning it down to 30%." "$log"'
kill $fake 2>/dev/null
echo done > "$work/run/eclipse-agent/state"
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" "what next" enter
sleep 0.6
check "typing and Enter asks a follow-up" 'grep -qx -- "ask --follow what next" "$work/agent-calls"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" escape
wait $lp 2>/dev/null
check "closed: no longer marked as showing it" '[ ! -e "$work/run/eclipse-agent/viewing" ]'

echo "approval"
: > "$work/agent-calls"
echo approval > "$work/run/eclipse-agent/state"
printf 'Run: touch ~/x.txt\n' > "$work/run/eclipse-agent/denied"
printf 'I would like to create ~/x.txt.' > "$work/run/eclipse-agent/answer"
E env ECLIPSE_DRAWLOG="$log" "$build/eclipse-launch" --agent > /dev/null 2>&1 & lp=$!
sleep 1.5
check "the panel says what Claude wants to do" 'grep -q "line:Run: touch ~/x.txt" "$log"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" enter
sleep 0.6
check "Enter allows it (eclipse-agent approve)" 'grep -qx -- "approve" "$work/agent-calls"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" escape
wait $lp 2>/dev/null
echo done > "$work/run/eclipse-agent/state"

echo "the launcher's ?"
: > "$work/agent-calls"
E env ECLIPSE_DRAWLOG="$log" "$build/eclipse-launch" > /dev/null 2>&1 & lp=$!
sleep 1.5
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" shift+slash "turn it down" enter
sleep 0.8
check "? and a request: eclipse-agent is asked" 'grep -qx -- "ask turn it down" "$work/agent-calls"'
check "and the launcher becomes the Claude panel" 'hyprctl -i "$sig" -j layers | grep -q eclipse-launcher && kill -0 $lp 2>/dev/null'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" escape
wait $lp 2>/dev/null

[ "$fails" -eq 0 ] && echo "agent-test: all passed" || echo "agent-test: $fails failed"
exit $((fails > 0))
