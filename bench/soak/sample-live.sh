#!/usr/bin/env bash
# sample-live.sh MINUTES OUT.tsv: every minute, the running eclipsed's memory (PSS, RSS, from
# smaps_rollup), threads and open files, with its pid (so restarts show). Read-only.
set -u
minutes="${1:?minutes}"; out="${2:?out.tsv}"
printf 'time\tpid\tpss_kb\trss_kb\tthreads\tfds\n' > "$out"
for _ in $(seq "$minutes"); do
    pid="$(pgrep -x eclipsed | head -1)"
    if [ -n "$pid" ]; then
        pss="$(awk '/^Pss:/{print $2}' /proc/$pid/smaps_rollup 2>/dev/null)"
        rss="$(awk '/^Rss:/{print $2}' /proc/$pid/smaps_rollup 2>/dev/null)"
        thr="$(awk '/^Threads:/{print $2}' /proc/$pid/status 2>/dev/null)"
        fds="$(ls /proc/$pid/fd 2>/dev/null | wc -l)"
        printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$(date +%H:%M)" "$pid" "$pss" "$rss" "$thr" "$fds" >> "$out"
    fi
    sleep 60
done
