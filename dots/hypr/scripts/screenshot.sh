#!/usr/bin/env bash
# screenshot.sh area|screen
# Saves to ~/Pictures/Screenshots and copies the image to the clipboard.
set -euo pipefail
dir="${XDG_PICTURES_DIR:-$HOME/Pictures}/Screenshots"
mkdir -p "$dir"
file="$dir/$(date +%Y-%m-%d_%H-%M-%S).png"

case "${1:-area}" in
    area)   region=$(slurp) || exit 0          # Escape cancels
            grim -g "$region" "$file" ;;
    screen) grim "$file" ;;
    *)      echo "usage: screenshot.sh area|screen" >&2; exit 1 ;;
esac

wl-copy < "$file"
notify-send -a Screenshot "Screenshot saved" "Copied to clipboard and saved to ${file/#$HOME/\~}"
