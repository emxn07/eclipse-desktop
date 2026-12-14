#!/usr/bin/env bash
# Tests the system tray's app menus, in a second Hyprland so no key press lands in your session.
#
# Needs eclipsed running with the `tray` widget on the bar (it is the tray the stand-in app
# registers with). The stand-in (tray-item.py) logs every request, and its menu is opened
# with the real launcher inside the test compositor and walked with a virtual keyboard:
#   1. the app registers, is asked for its properties, and is listed by the watcher;
#   2. choosing an entry inside a submenu sends that entry's "clicked" to the app;
#   3. when the app exits, the watcher forgets it.
# Clicking icons on the bar itself is not covered: there is no virtual pointer here.
#
#   tray-test.sh <build>
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: tray-test.sh <build>}" && pwd)"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
watcher() { busctl --user get-property org.kde.StatusNotifierWatcher /StatusNotifierWatcher org.kde.StatusNotifierWatcher RegisteredStatusNotifierItems 2>/dev/null; }
watcher >/dev/null || { echo "tray-test: no tray is running (start eclipsed with 'tray' in a bar_* setting)"; exit 77; }

cat > "$work/hypr.lua" <<'LUA'
hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false } })
LUA
real_runtime="$XDG_RUNTIME_DIR"
before_sock="$(ls "$XDG_RUNTIME_DIR" | grep -E '^wayland-[0-9]+$')"
timeout 60 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
item=""
cleanup() { [ -n "$item" ] && kill "$item" 2>/dev/null; kill "$hypr_pid" 2>/dev/null; rm -rf "$work"; }
trap cleanup EXIT
sock=""
for _ in $(seq 100); do
    sock="$(comm -13 <(echo "$before_sock") <(ls "$XDG_RUNTIME_DIR" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sock" ] && break
    sleep 0.1
done
[ -n "$sock" ] || { echo "tray-test: the test compositor didn't start"; exit 1; }
sleep 1

echo "system tray (menus shown in the test compositor on $sock)"
python3 "$here/tray-item.py" > "$work/item.log" 2>&1 &
item=$!
for _ in $(seq 30); do grep -q "^registered" "$work/item.log" && break; sleep 0.1; done
svc="$(sed -n 's/^registered //p' "$work/item.log")"
check "the app registered with the tray" '[ -n "$svc" ]'
sleep 0.3
check "the tray asked it for its icon and title" 'grep -q "^GetAll org.kde.StatusNotifierItem" "$work/item.log"'
check "the watcher lists it" 'watcher | grep -q "$svc/StatusNotifierItem"'

# the launcher's menu panel, in the test compositor (a different runtime folder keeps it clear of your own panels)
mkdir -p "$work/run"
env XDG_RUNTIME_DIR="$work/run" WAYLAND_DISPLAY="$real_runtime/$sock" "$build/eclipse-launch" --tray-menu --service "$svc" --menu /MenuBar 2> "$work/menu.log" &
menu=$!
sleep 1
check "the menu was fetched" 'grep -q "^GetLayout 0" "$work/item.log"'
type_into() { WAYLAND_DISPLAY="$sock" "$build/tests/typekeys" "$@"; }
type_into down down enter      # Open, Show notifications, [More]
sleep 0.4
check "entering a submenu fetches it" 'grep -q "^GetLayout 4" "$work/item.log"'
type_into enter                # Back, [First thing]: a submenu opens with its first entry highlighted
sleep 0.4
check "choosing an entry tells the app" 'grep -q "^Event 41 clicked" "$work/item.log"'
check "and closes the menu" '! kill -0 $menu 2>/dev/null'

kill "$item"; wait "$item" 2>/dev/null; item=""
sleep 0.4
check "the watcher forgets an app that has exited" '! watcher | grep -q "$svc/"'
[ -s "$work/menu.log" ] && sed 's/^/  menu: /' "$work/menu.log" | head -3
[ "$fails" -eq 0 ] && echo "all passed" || { echo "$fails failed"; sed 's/^/  app: /' "$work/item.log"; }
exit "$fails"
