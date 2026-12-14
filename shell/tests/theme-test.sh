#!/usr/bin/env bash
# Tests carrying the theme to the rest of the desktop, without touching yours.
#
# A separate eclipsed, with its own config folder, runs inside a second Hyprland that loads
# Eclipse's real Hyprland config (dots/hypr) pointed at that folder. Settings writes go to
# memory (GSETTINGS_BACKEND=memory), so your own dark/light preference is untouched.
#   1. eclipsed writes colors.lua and foot.ini for the theme in eclipse.conf;
#   2. Hyprland's borders take the theme's accent, set live by eclipsed (no config reload);
#   3. changing the theme rewrites the files and Hyprland follows;
#   4. foot accepts the generated file;
#   5. theme_desktop = off writes nothing.
#
#   theme-test.sh <build>
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: theme-test.sh <build>}" && pwd)"
dots="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../dots" && pwd)"
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
command -v Hyprland >/dev/null && [ -n "${WAYLAND_DISPLAY:-}" ] || { echo "theme-test: needs Hyprland and a Wayland session"; exit 77; }

real_runtime="$XDG_RUNTIME_DIR"
mkdir -p "$work/config/eclipse" "$work/run" "$work/state" "$work/bin"
cp -r "$dots/hypr" "$work/config/hypr"
# the shipped config, minus what would start programs or bind keys in a test
printf 'return {}\n' > "$work/config/hypr/conf/autostart.lua"
cat > "$work/config/eclipse/eclipse.conf" <<'CONF'
wallpaper = none
desk_clock = off
launcher_standby = off
idle_lock = 0
idle_screen_off = 0
theme = gruvbox
theme_mode = dark
CONF
touch "$work/config/eclipse/.welcomed"
cp "$build/eclipsed" "$work/bin/eclipsed"

before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
XDG_CONFIG_HOME="$work/config" timeout 90 Hyprland --config "$work/config/hypr/hyprland.lua" > "$work/hypr.log" 2>&1 &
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
[ -n "$sig" ] && [ -n "$sock" ] || { echo "theme-test: the test compositor didn't start"; tail -5 "$work/hypr.log"; exit 1; }
ln -s "$real_runtime/hypr" "$work/run/hypr"
border() { hyprctl -i "$sig" -j getoption general:col.active_border 2>/dev/null | python3 -c "import json,sys; print((json.load(sys.stdin).get('gradient') or '?').split()[0])" 2>/dev/null; }
wait_border() { for _ in $(seq 40); do [ "$(border)" = "$1" ] && return 0; sleep 0.1; done; return 1; }
start() {
    env XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" GSETTINGS_BACKEND=memory \
        WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$work/bin/eclipsed" 2> "$work/eclipsed.log" &
    daemon=$!
    sleep 1.2
}
msg() { XDG_RUNTIME_DIR="$work/run" "$build/eclipse-msg" "$@"; }
gen="$work/config/eclipse/theme"

echo "theming the desktop (test compositor on $sock)"
check "before eclipsed: Hyprland has the built-in border (Catppuccin lavender)" '[ "$(border)" = "ffb4befe" ]'
start
check "eclipsed wrote colors.lua and foot.ini" '[ -s "$gen/colors.lua" ] && [ -s "$gen/foot.ini" ]'
check "the files carry gruvbox's accent" 'grep -q "lavender *= \"fabd2f\"" "$gen/colors.lua" && grep -q "cursor=282828 fabd2f" "$gen/foot.ini"'
check "Hyprland took it (set live, no config reload)" 'wait_border fffabd2f'
msg theme nord >/dev/null
check "a new theme: the file follows" 'grep -q "lavender *= \"88c0d0\"" "$gen/colors.lua"'
check "and so does Hyprland" 'wait_border ff88c0d0'
check "its config has no errors" '[ -z "$(hyprctl -i "$sig" configerrors 2>/dev/null | tr -d "[:space:]")" ]'
if command -v foot >/dev/null; then
    printf 'include=%s/foot.ini\n[colors-dark]\nalpha=0.9\n' "$gen" > "$work/foot.ini"
    check "foot accepts the generated file (and a section of your own after it)" 'foot --check-config -c "$work/foot.ini" 2>/dev/null'
fi
stamp="$(stat -c %Y "$gen/colors.lua")"
msg reload >/dev/null; sleep 0.5
check "nothing is rewritten when nothing changed" '[ "$(stat -c %Y "$gen/colors.lua")" = "$stamp" ]'
kill "$daemon"; wait "$daemon" 2>/dev/null
rm -rf "$gen"; echo "theme_desktop = off" >> "$work/config/eclipse/eclipse.conf"
start
check "theme_desktop = off writes nothing" '[ ! -e "$gen/colors.lua" ]'
grep -v "PipeWire\|notification daemon\|pipewire\|system tray" "$work/eclipsed.log" | sed 's/^/  log: /' | head -5
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
