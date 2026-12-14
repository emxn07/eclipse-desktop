#!/usr/bin/env bash
# The main panels, checked for what they DRAW, not only what they hold: each is opened on a
# 1920 x 1080 screen (a headless one added to a throwaway nested Hyprland) with
# ECLIPSE_DRAWLOG set, so eclipse-launch writes what each frame drew (a line per row, tile,
# card, sidebar page, dashboard part), and the expected pieces are looked for there. Its own
# D-Bus session (a stand-in music player) and its own settings, cache and runtime folders.
#
# Written after 2026-11-28, when the control centre's tiles were still there to the keyboard
# (so the other tests passed) but no longer drawn, and its weather tile said "not fetched yet".
#
#   panels-test.sh <build>      (the folder holding eclipse-launch and tests/)
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
if [ -z "${PANELS_INNER:-}" ]; then
    command -v dbus-run-session >/dev/null || { echo "panels-test: needs dbus-run-session"; exit 77; }
    exec env PANELS_INNER=1 dbus-run-session -- "$0" "$@"
fi
build="$(cd "${1:?usage: panels-test.sh <build>}" && pwd)"
here="$(cd "$(dirname "$0")" && pwd)"
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
command -v Hyprland >/dev/null && [ -n "${WAYLAND_DISPLAY:-}" ] || { echo "panels-test: needs Hyprland and a Wayland session"; exit 77; }

real_runtime="$XDG_RUNTIME_DIR"
run="$real_runtime/ecl-pt" # short: socket paths
rm -rf "$run"; mkdir -p "$run"
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false } })\n' > "$work/hypr.lua"
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 120 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
player=""
cleanup() { [ -n "$player" ] && kill "$player" 2>/dev/null; kill "$hypr_pid" 2>/dev/null; rm -rf "$work" "$run"; }
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "panels-test: the test compositor didn't start"; exit 1; }
ln -s "$real_runtime/hypr" "$run/hypr"
HYPRLAND_INSTANCE_SIGNATURE="$sig" hyprctl output create headless BIG > /dev/null
sleep 0.5
hyprctl -i "$sig" eval 'hl.monitor({ output = "BIG", mode = "1920x1080@60", position = "3000x0", scale = 1 })' > /dev/null 2>&1
sleep 1

# settings; a weather forecast in the cache (made up: 4.2 °C, overcast) for the place they name
mkdir -p "$work/config/eclipse" "$work/cache/eclipse/weather" "$work/data"
cat > "$work/config/eclipse/eclipse.conf" <<'CONF'
theme = catppuccin
theme_mode = dark
weather_location = Testville
weather_units = celsius
launcher_standby = off
idle_lock = 0
idle_screen_off = 0
idle_suspend = 0
CONF
touch "$work/config/eclipse/.welcomed"
python3 -I - "$work/cache/eclipse/weather" <<'PY'
import datetime, json, sys
d = sys.argv[1]; today = datetime.date.today()
days = [(today + datetime.timedelta(i)).isoformat() for i in range(6)]
hours = [f"{day}T{h:02d}:00" for day in days for h in range(24)]
json.dump({"current": {"temperature_2m": 4.2, "apparent_temperature": 1.0, "weather_code": 3, "is_day": 1, "relative_humidity_2m": 87, "wind_speed_10m": 14},
           "current_units": {"temperature_2m": "°C", "wind_speed_10m": "km/h"},
           "daily": {"time": days, "weather_code": [3] * 6, "temperature_2m_max": [6] * 6, "temperature_2m_min": [1] * 6,
                     "precipitation_probability_max": [20] * 6, "wind_speed_10m_max": [18] * 6, "relative_humidity_2m_mean": [85] * 6,
                     "apparent_temperature_max": [3] * 6},
           "hourly": {"time": hours, "temperature_2m": [5.0] * len(hours), "weather_code": [3] * len(hours), "is_day": [1] * len(hours)}},
          open(d + "/forecast.json", "w"))
json.dump({"query": "Testville", "name": "Testville", "lat": 52.4, "lon": -1.5}, open(d + "/place.json", "w"))
open(d + "/key", "w").write("Testville|celsius|2") # weather::cache_key()
PY
python3 "$here/media-player.py" Tester "Test Song" "Test Artist" "" > /dev/null 2>&1 & player=$!

log="$work/drawn.txt"
# open a panel on the big screen, let its intro finish, keep what the last frame drew, close it
panel() {
    rm -f "$log"
    env ECLIPSE_DRAWLOG="$log" XDG_RUNTIME_DIR="$run" XDG_CONFIG_HOME="$work/config" XDG_CACHE_HOME="$work/cache" \
        XDG_DATA_HOME="$work/data" XDG_STATE_HOME="$work/data" WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" \
        "$build/eclipse-launch" "$1" --output BIG > /dev/null 2>&1 &
    local lp=$!
    for _ in $(seq 50); do [ -s "$log" ] && break; sleep 0.1; done
    sleep 1.8 # (the dashboard's intro takes 1.3 s; the network cards fly out in 1.2)
    cp "$log" "$work/shown.txt" 2>/dev/null || : > "$work/shown.txt"
    local pf="$run/eclipse-launch.pid"
    [ -f "$pf" ] && kill "$(cut -d' ' -f1 "$pf")" 2>/dev/null
    kill $lp 2>/dev/null; wait $lp 2>/dev/null; rm -f "$pf"
}
has()   { grep -qF -- "$1" "$work/shown.txt"; }
count() { grep -c -- "$1" "$work/shown.txt"; }

echo "panels, by what they draw (test compositor on $sock)"
panel --control
for t in "tile:Wi-Fi" "tile:Bluetooth" "tile:Do Not Disturb" "tile:Stay awake" "tile:Power mode" "tile:Dark mode" "tile:Screenshot" "tile:Settings" "tile:Processor" "tile:Memory"; do
    check "control centre: $t drawn" 'has "$t"'
done
check "  its weather tile shows the temperature ($(grep -m1 'tile:.*°C' "$work/shown.txt"))" 'has "tile:4°C"'

panel --settings
check "Settings: the sidebar's pages (Look the one shown; $(count '^page') in all)" 'has "page*:Look" && has "page:Bar" && has "page:Clock" && [ "$(count "^page")" -ge 12 ]'
check "  the page's title and its rows" 'has "title:Look" && has "row:Wallpaper"'
check "  no row from another page" '! has "row:Bar position: top"'

panel --dashboard
month="$(date +'%B %Y' | tr '[:lower:]' '[:upper:]')"
check "dashboard: the month ($month)" 'has "month:$month"'
check "  the clock ($(grep -m1 '^clock:' "$work/shown.txt"))" 'grep -q "^clock:[0-9]" "$work/shown.txt"'
check "  the day's hours round it, today's nearest one in front ($(count '^hour') drawn)" '[ "$(count "^hour")" -ge 6 ] && has "hour*:"'
check "  the weather: today, and its tiles" 'has "day:TODAY" && has "weather-tile:Wind 14 km/h" && has "weather-tile:Humidity 87%"'

panel --wifi
check "Wi-Fi: the tabs (Wi-Fi the one shown) and the core ($(grep -m1 '^core:' "$work/shown.txt"))" 'has "tab*:Wi-Fi" && has "tab:Bluetooth" && grep -q "^core:" "$work/shown.txt"'
panel --bluetooth
check "Bluetooth: its tab shown, and the core" 'has "tab*:Bluetooth" && grep -q "^core:" "$work/shown.txt"'

panel --media
check "media: the music card shows the song" 'grep -q "Test Song" "$work/shown.txt"'

# the reworked panels: a dial, hero cards, tiles
panel --brightness
check "brightness: the dial ($(grep -m1 '^dial:' "$work/shown.txt"))" 'grep -q "^dial:Brightness" "$work/shown.txt" || grep -q "^row:This screen" "$work/shown.txt"'
panel --weather
check "weather: one card with now, the hours and the days ($(grep -m1 '^hero:' "$work/shown.txt"))" 'has "hero:weather 4°"'
panel --system
check "system: the rings card, and the graphs under it" 'has "hero:system" && has "row:Network"'
panel --battery
check "battery: its card, or no battery ($(grep -m1 '^hero:\|^row:No battery' "$work/shown.txt"))" 'has "hero:battery" || has "row:No battery"'

# the notification history: cards grouped by app (two from Chat, one from Mail)
mkdir -p "$work/data/eclipse"; now=$(date +%s)
printf '%s\tChat\tSam\tsee you at 2\n%s\tChat\tAlex\tsent a photo\n%s\tMail\tInvoice\tyour invoice is ready\n' \
    $((now - 60)) $((now - 120)) $((now - 600)) > "$work/data/eclipse/notifications"
panel --notifications
check "notifications: grouped by app, a card each ($(grep -c '^row:' "$work/shown.txt") rows)" \
      'has "header:Chat  ·  2" && has "header:Mail" && has "row:Sam | see you at 2" && has "row:Invoice | your invoice is ready"'

[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
