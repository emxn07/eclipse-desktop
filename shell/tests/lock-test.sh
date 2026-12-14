#!/usr/bin/env bash
# Tests the lock screen without ever locking the session you are sitting in.
#
# It starts a second Hyprland (it shows up as an ordinary window), and inside that one:
#   1. locks with a build whose PAM folder rejects every password, types one, and checks
#      the session is still locked and the lock screen is still there;
#   2. kills that lock screen outright and checks the session is STILL locked: the
#      compositor holds the lock, so a crashed lock screen opens nothing;
#   3. checks a second lock screen is refused while one is up;
#   4. locks with a build that accepts any password, types one, and checks the session
#      unlocks and the program exits cleanly.
# The real PAM stack is not involved; `eclipse-lock --check` tests that with your password.
#
#   lock-test.sh <build>/tests [screenshot-dir]
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
bin="${1:?usage: lock-test.sh <build>/tests [screenshot-dir]}"
shots="${2:-}"
work="$(mktemp -d)"
fails=0
say()  { printf '  %s\n' "$*"; }
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

command -v Hyprland >/dev/null || { echo "lock-test: Hyprland isn't installed"; exit 77; }
[ -n "${WAYLAND_DISPLAY:-}" ] || { echo "lock-test: run this inside a Wayland session"; exit 77; }

cat > "$work/hypr.lua" <<'LUA'
hl.config({
    misc = { disable_hyprland_logo = true, disable_splash_rendering = true, allow_session_lock_restore = true },
    animations = { enabled = false },
})
LUA
before_inst="$(ls "$XDG_RUNTIME_DIR/hypr" 2>/dev/null)"
before_sock="$(ls "$XDG_RUNTIME_DIR" | grep -E '^wayland-[0-9]+$')"
timeout 120 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
cleanup() { kill "$hypr_pid" 2>/dev/null; pkill -f "$bin/eclipse-lock-" 2>/dev/null; rm -rf "$work"; }
trap cleanup EXIT

sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$XDG_RUNTIME_DIR/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$XDG_RUNTIME_DIR" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$XDG_RUNTIME_DIR/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "lock-test: the test compositor didn't start"; cat "$work/hypr.log" | tail -5; exit 1; }
export WAYLAND_DISPLAY="$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig"
sleep 0.5
locked() { [ "$(hyprctl -i "$sig" locked 2>/dev/null)" = "$1" ]; }
wait_locked() { for _ in $(seq 50); do locked "$1" && return 0; sleep 0.1; done; return 1; }
shot() { [ -n "$shots" ] && grim "$shots/$1.png" 2>/dev/null; }

echo "lock screen (test compositor on $sock)"
check "starts unlocked" 'locked false'

# 1. wrong password
"$bin/eclipse-lock-reject" 2> "$work/reject.log" &
reject=$!
check "the compositor reports the session locked" 'wait_locked true'
sleep 0.4; shot lock-empty
"$bin/typekeys" hunter2
sleep 0.2; shot lock-typing
"$bin/typekeys" enter
sleep 0.8; shot lock-wrong
check "a rejected password leaves it locked" 'locked true'
check "and the lock screen still running" 'kill -0 $reject 2>/dev/null'

# 3. (while one is up) a second one is refused
"$bin/eclipse-lock-accept" 2> "$work/second.log"
check "a second lock screen is refused (exit status 2)" '[ $? -eq 2 ]'
check "the first is unaffected" 'kill -0 $reject 2>/dev/null && locked true'

# 2. kill it
kill -9 "$reject"; wait "$reject" 2>/dev/null
sleep 0.5
check "killing the lock screen does NOT unlock the session" 'locked true'
shot lock-killed

# 4. right password
"$bin/eclipse-lock-accept" 2> "$work/accept.log" &
accept=$!
sleep 0.8
check "a new lock screen can take the dead one's place" 'kill -0 $accept 2>/dev/null && locked true'
"$bin/typekeys" letmein enter
wait "$accept"; status=$?
check "an accepted password exits cleanly (status $status)" '[ $status -eq 0 ]'
check "and the session is unlocked" 'wait_locked false'

# 5. the grace period after an idle lock (eclipse-lock --grace N). With the build that
#    rejects every password, unlocking can only have come from the grace period.
"$bin/eclipse-lock-reject" --grace 4 2> "$work/grace.log" &
grace=$!
check "--grace: locks like any other" 'wait_locked true'
sleep 0.5
"$bin/typekeys" a
wait "$grace"; status=$?
check "a key within the grace period unlocks (status $status)" '[ $status -eq 0 ] && wait_locked false'

"$bin/eclipse-lock-reject" --grace 1 2> "$work/late.log" &
late=$!
wait_locked true
sleep 2
"$bin/typekeys" a
sleep 0.5
check "after it, a key does not unlock" 'locked true && kill -0 $late 2>/dev/null'
"$bin/typekeys" hunter2 enter
sleep 1
check "and the password is asked for as usual (rejected here)" 'locked true'
shot lock-screen
kill -9 "$late"; wait "$late" 2>/dev/null
"$bin/eclipse-lock-accept" 2>> "$work/late.log" &
accept=$!
sleep 1
"$bin/typekeys" letmein enter
wait "$accept"
check "unlocked again with the password" 'wait_locked false'

# 6. showing the password (Tab) changes only what is drawn: the same password still works
"$bin/eclipse-lock-accept" 2> "$work/reveal.log" &
accept=$!
wait_locked true
sleep 0.5
"$bin/typekeys" let tab mein
sleep 0.3
shot lock-revealed
"$bin/typekeys" enter
wait "$accept"; status=$?
check "with the password shown (Tab), it still unlocks (status $status)" '[ $status -eq 0 ] && wait_locked false'

for f in reject second accept grace late reveal; do [ -s "$work/$f.log" ] && { say "$f: $(tr '\n' ' ' < "$work/$f.log")"; }; done
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
