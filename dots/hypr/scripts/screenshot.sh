#!/usr/bin/env bash
# screenshot.sh area|screen|annotate
#   area      drag a region; saved and copied
#   screen    the whole screen; saved and copied
#   annotate  drag a region and draw on it in swappy before saving
# Saves to ~/Pictures/Screenshots and copies the image to the clipboard.
set -euo pipefail
dir="${XDG_PICTURES_DIR:-$HOME/Pictures}/Screenshots"
mkdir -p "$dir"
file="$dir/$(date +%Y-%m-%d_%H-%M-%S).png"

case "${1:-area}" in
    area)     region=$(slurp) || exit 0          # Escape cancels
              grim -g "$region" "$file" ;;
    screen)   grim "$file" ;;
    annotate) region=$(slurp) || exit 0
              grim -g "$region" - | swappy -f - -o "$file"
              [ -s "$file" ] || exit 0           # closed swappy without saving
              ;;
    *)        echo "usage: screenshot.sh area|screen|annotate" >&2; exit 1 ;;
esac

wl-copy < "$file"
notify-send -a Screenshot -i "$file" "Screenshot saved" "Copied to clipboard and saved to ${file/#$HOME/\~}"
