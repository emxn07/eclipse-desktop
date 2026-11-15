#!/usr/bin/env bash
# record.sh screen|area [sound]
# Press once to start recording, again to stop. Saves to ~/Videos/Recordings.
# Uses gpu-screen-recorder if you have it (light on the CPU), otherwise wf-recorder.
set -euo pipefail

# Already recording? Stop it.
for p in gpu-screen-recorder wf-recorder; do
    if pkill -INT -x "$p" 2>/dev/null; then
        notify-send -a Recorder "Recording saved" "In ~/Videos/Recordings"
        exit 0
    fi
done

dir="${XDG_VIDEOS_DIR:-$HOME/Videos}/Recordings"
mkdir -p "$dir"
file="$dir/$(date +%Y-%m-%d_%H-%M-%S).mp4"
what="${1:-screen}"
sound="${2:-}"

region=""
if [ "$what" = area ]; then
    region=$(slurp) || exit 0   # Escape cancels
fi

if command -v gpu-screen-recorder >/dev/null; then
    args=(-f 60 -o "$file")
    if [ -n "$region" ]; then
        # slurp gives "X,Y WxH"; gpu-screen-recorder wants -w region -region WxH+X+Y
        xy=${region%% *}; wh=${region##* }
        args=(-w region -region "${wh}+${xy%,*}+${xy#*,}" "${args[@]}")
    else
        mon=$(hyprctl activeworkspace | sed -n '1s/.* on monitor \(.*\):$/\1/p')
        args=(-w "${mon:-screen}" "${args[@]}")
    fi
    [ "$sound" = sound ] && args+=(-a default_output)
    gpu-screen-recorder "${args[@]}" >/dev/null 2>&1 &
elif command -v wf-recorder >/dev/null; then
    args=(-f "$file")
    [ -n "$region" ] && args+=(-g "$region")
    [ "$sound" = sound ] && args+=(--audio)
    wf-recorder "${args[@]}" >/dev/null 2>&1 &
else
    notify-send -a Recorder "Screen recording needs one package" "Install it with:  sudo pacman -S wf-recorder"
    exit 1
fi

notify-send -a Recorder "Recording…" "Press the same keys again to stop"
