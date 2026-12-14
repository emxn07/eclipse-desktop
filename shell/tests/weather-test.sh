#!/usr/bin/env bash
# The `weather` widget's fetching (eclipsed/forecast), against Open-Meteo, with a separate
# eclipsed in a throwaway nested Hyprland and its own cache folder. Needs the internet.
#   1. no place set: it says what to set;  2. a town: looked up, then the forecast;
#   3. latitude,longitude: no lookup;  4. a place nobody knows: says so;
#   5. units changed to fahrenheit: fetched again.
#
#   weather-test.sh <build>
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: weather-test.sh <build>}" && pwd)"
work="$(mktemp -d)"
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; [ -n "${daemon:-}" ] && { echo "    eclipsed says: $(msg weather 2>&1)"; ls -la --time-style=+%T "$work/cache/eclipse/weather" | sed "s/^/    /"; echo "    key: $(cat "$work/cache/eclipse/weather/key" 2>/dev/null)  place: $(cat "$work/cache/eclipse/weather/place.json" 2>/dev/null)"; }; fi; }
command -v Hyprland >/dev/null && [ -n "${WAYLAND_DISPLAY:-}" ] || { echo "weather-test: needs Hyprland and a Wayland session"; exit 77; }
curl -sf -m 5 -o /dev/null "https://api.open-meteo.com/v1/forecast?latitude=0&longitude=0&current=temperature_2m" || { echo "weather-test: Open-Meteo can't be reached"; exit 77; }

real_runtime="$XDG_RUNTIME_DIR"
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false } })\n' > "$work/hypr.lua"
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
timeout 90 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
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
[ -n "$sig" ] && [ -n "$sock" ] || { echo "weather-test: the test compositor didn't start"; exit 1; }

mkdir -p "$work/run" "$work/config/eclipse" "$work/state" "$work/cache" "$work/bin"
ln -s "$real_runtime/hypr" "$work/run/hypr"
ln -s "$build/eclipse-msg" "$work/bin/eclipse-msg" # curl reports back with it: to OUR eclipsed
conf="$work/config/eclipse/eclipse.conf"
printf 'wallpaper = none\ndesk_clock = off\ndesk_media = off\nlauncher_standby = off\nidle_lock = 0\nidle_suspend = 0\nbar_right = weather\n' > "$conf"
touch "$work/config/eclipse/.welcomed"
env PATH="$work/bin:$PATH" XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" XDG_CACHE_HOME="$work/cache" \
    WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$build/eclipsed" 2> "$work/eclipsed.log" &
daemon=$!
msg() { XDG_RUNTIME_DIR="$work/run" "$build/eclipse-msg" "$@"; }
set_conf() { sed -i "/^$1 *=/d" "$conf"; echo "$1 = $2" >> "$conf"; msg reload; }
until_says() { for _ in $(seq 400); do msg weather 2>&1 | grep -q "$1" && return 0; sleep 0.1; done; return 1; }

echo "weather (test compositor on $sock)"
sleep 1
check "no place set: it says what to set" 'msg weather 2>&1 | grep -q "Set weather_location"'
set_conf weather_location London
check "a town: looked up and fetched" 'until_says "°C .* · London, United Kingdom"'
echo "    $(msg weather)"
check "the place was remembered" 'grep -q "\"query\":\"London\"" "$work/cache/eclipse/weather/place.json"'
set_conf weather_location "48.85,2.35"
check "latitude,longitude: no lookup" 'until_says "°C .* · 48.85,2.35"'
set_conf weather_units fahrenheit
check "fahrenheit: fetched again" 'until_says "°F "'
set_conf weather_location Xqzzvwplk
check "a place nobody knows: says so" 'until_says "doesn.t know"'
check "eclipsed is still running" 'kill -0 $daemon 2>/dev/null && msg ping'
[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
