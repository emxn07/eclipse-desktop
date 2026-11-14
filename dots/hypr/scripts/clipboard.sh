#!/usr/bin/env bash
# Pick something you copied earlier and copy it again.
# Shows the list in fuzzel (or rofi if that is what you have).
set -euo pipefail
if command -v fuzzel >/dev/null; then pick=(fuzzel --dmenu --prompt "clipboard  ")
elif command -v rofi >/dev/null; then pick=(rofi -dmenu -p clipboard)
else notify-send -a Clipboard "Clipboard history" "Install fuzzel to browse clipboard history"; exit 1; fi
choice=$(cliphist list | "${pick[@]}") || exit 0
printf '%s' "$choice" | cliphist decode | wl-copy
