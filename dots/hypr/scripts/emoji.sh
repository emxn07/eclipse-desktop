#!/usr/bin/env bash
# emoji.sh: pick an emoji and copy it (and type it, if ydotool is running).
# Uses the caelestia CLI if you have it, otherwise fuzzel + the unicode-emoji package's list.
set -euo pipefail

pkill -x fuzzel 2>/dev/null && exit 0   # pressing the key again closes it

if command -v caelestia >/dev/null; then
    exec caelestia emoji -p
fi

data=/usr/share/unicode/emoji/emoji-test.txt
if [ ! -r "$data" ]; then
    notify-send -a Emoji "Emoji picker needs one package" "Install it with:  sudo pacman -S unicode-emoji"
    exit 1
fi

# lines look like:  1F600   ; fully-qualified  # 😀 E1.0 grinning face
choice=$(grep -E '; fully-qualified' "$data" | sed -E 's/.*# ([^ ]+) E[0-9.]+ (.*)/\1  \2/' |
         fuzzel --dmenu --prompt "emoji  ") || exit 0
emoji=${choice%%  *}
printf '%s' "$emoji" | wl-copy
notify-send -a Emoji "$emoji copied" "Paste it with CTRL + V"
