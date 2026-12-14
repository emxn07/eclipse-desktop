#!/usr/bin/env bash
# Leak check: a separate eclipsed (with its standby launcher) in a throwaway nested Hyprland
# and a private D-Bus session, put through ROUNDS rounds of what a day brings: notifications
# (some with icons), panels opened and closed, popups, theme changes, config reloads, the bar
# hidden and shown. Its memory (PSS) and open files are taken after a warm-up and again at the
# end; open files must come back, and memory must not keep growing.
#
#   soak-test.sh <build> [ROUNDS]        (default 300; about two seconds a round)
#   SOAK_ONLY=notify|panel|osd|theme|reload|bar soak-test.sh ...   one kind of event alone; notify+theme: those together
#   SOAK_CONF='desk_clock = off\\nbar_left = clock' soak-test.sh ...   extra settings for the run
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: soak-test.sh <build> [ROUNDS]}" && pwd)"
rounds="${2:-300}"
if [ -z "${SOAK_TEST_INNER:-}" ]; then
    command -v dbus-run-session >/dev/null && command -v notify-send >/dev/null || { echo "soak-test: needs dbus-run-session and notify-send"; exit 77; }
    exec env SOAK_TEST_INNER=1 dbus-run-session -- "$0" "$@"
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
timeout $((rounds * 4 + 120)) Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
daemon=""
cleanup() { [ -n "$daemon" ] && kill "$daemon" 2>/dev/null; kill "$hypr_pid" 2>/dev/null; rm -rf "$work" "$real_runtime/ecl-soak"; }
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "soak-test: the test compositor didn't start"; exit 1; }

run="$real_runtime/ecl-soak"   # short: socket paths
mkdir -p "$run" "$work/config/eclipse" "$work/state" "$work/cache" "$work/bin"
ln -s "$real_runtime/hypr" "$run/hypr"
ln -s "$real_runtime/pipewire-0" "$run/pipewire-0"
for p in eclipse-msg eclipse-launch; do ln -s "$build/$p" "$work/bin/$p"; done
cat > "$work/config/eclipse/eclipse.conf" <<'CONF'
wallpaper = none
idle_lock = 0
idle_suspend = 0
theme_desktop = off
CONF
[ -n "${SOAK_CONF:-}" ] && printf '%b\n' "$SOAK_CONF" >> "$work/config/eclipse/eclipse.conf" # extra settings: SOAK_CONF='desk_clock = off'
touch "$work/config/eclipse/.welcomed"
env PATH="$work/bin:$PATH" XDG_RUNTIME_DIR="$run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" XDG_CACHE_HOME="$work/cache" \
    PIPEWIRE_RUNTIME_DIR="$real_runtime" WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" \
    "$build/eclipsed" 2> "$work/eclipsed.log" &
daemon=$!
msg() { XDG_RUNTIME_DIR="$run" "$build/eclipse-msg" "$@"; }
pss() { awk '/^Pss:/{print $2}' "/proc/$daemon/smaps_rollup"; }
fds() { ls "/proc/$daemon/fd" | wc -l; }
close_panel() { local pid; pid="$(cut -d' ' -f1 "$run/eclipse-launch.pid" 2>/dev/null)"; [ -n "$pid" ] && kill "$pid" 2>/dev/null; }

panels=(--battery --audio --notifications --calendar --brightness --power --settings --media --system "")
themes=(catppuccin nord tokyo-night gruvbox dracula)
only="${SOAK_ONLY:-}" # notify, panel, osd, theme, reload or bar: just that, to find what grows
day() { # one round of a day's events
    local i=$1
    if [ -n "$only" ]; then
      local kind
      for kind in ${only//+/ }; do # several kinds: notify+theme
        case "$kind" in
            notify) notify-send -a soak "Message $i" "round $i"; notify-send -a soak -i dialog-information "Icon" "round $i"
                    [ $((i % 25)) = 0 ] && msg notifications dismiss >/dev/null ;;
            panel)  msg launch ${panels[$((i % ${#panels[@]}))]} >/dev/null; sleep 0.5; close_panel ;;
            osd)    msg osd volume >/dev/null ;;
            theme)  msg theme "${themes[$((i % ${#themes[@]}))]}" >/dev/null ;;
            reload) msg reload >/dev/null ;;
            bar)    msg bar hide >/dev/null; msg bar show >/dev/null ;;
        esac
      done
        sleep 0.3
        return
    fi
    notify-send -a "soak" "Message $i" "Something happened, round $i"
    [ $((i % 3)) = 0 ] && notify-send -a "soak" -i dialog-information "With an icon" "round $i"
    msg launch ${panels[$((i % ${#panels[@]}))]} >/dev/null; sleep 0.5; close_panel
    msg osd volume >/dev/null
    [ $((i % 10)) = 0 ] && msg theme "${themes[$(( (i / 10) % ${#themes[@]} ))]}" >/dev/null
    [ $((i % 10)) = 5 ] && msg reload >/dev/null
    [ $((i % 20)) = 0 ] && { msg bar hide >/dev/null; msg bar show >/dev/null; }
    [ $((i % 25)) = 0 ] && msg notifications dismiss >/dev/null
    sleep 0.3
}

echo "soak: $rounds rounds (test compositor on $sock)"
sleep 2
for i in $(seq 1 30); do day "$i"; done # warm-up: caches, fonts, the first of everything
msg notifications dismiss >/dev/null; sleep 2
p0="$(pss)" f0="$(fds)"
echo "  after warm-up: ${p0} kB PSS, $f0 open files; $(msg memory)"
for i in $(seq 31 $((30 + rounds))); do
    day "$i"
    [ $((i % 100)) = 0 ] && echo "  round $i: $(pss) kB PSS, $(fds) open files; $(msg memory)"
done
msg notifications dismiss >/dev/null; sleep 3
p1="$(pss)" f1="$(fds)"
echo "  at the end:    ${p1} kB PSS, $f1 open files  (growth $((p1 - p0)) kB over $rounds rounds); $(msg memory)"
echo "$rounds $p0 $p1 $f0 $f1" > "${SOAK_RESULT:-/dev/null}"
check "eclipsed survived" 'kill -0 $daemon 2>/dev/null && msg ping'
if [ -n "${SOAK_LOG:-}" ]; then # let it exit cleanly and keep what it said (a sanitizer's leak report)
    kill "$daemon"; wait "$daemon" 2>/dev/null; daemon=""; cp "$work/eclipsed.log" "$SOAK_LOG"
fi
check "open files back where they were ($f0 -> $f1)" '[ "$f1" -le $((f0 + 2)) ]'
check "memory didn't keep growing ($((p1 - p0)) kB over $rounds rounds; limit 1024)" '[ $((p1 - p0)) -lt 1024 ]'
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
