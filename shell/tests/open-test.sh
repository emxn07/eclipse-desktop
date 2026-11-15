#!/usr/bin/env bash
# Opening files and addresses by type (core/apps): the launcher must pick the same app that
# xdg-open would, for the types and settings on this machine.
#   open-test.sh <build>      (the folder holding tests/open-test)
set -u
t="$(cd "${1:?usage: open-test.sh <build>}" && pwd)/tests/open-test"
fails=0
ok()  { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad() { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
command -v xdg-mime >/dev/null || { echo "open-test: needs xdg-utils"; exit 77; }

echo "file types from their names"
for pair in a.png:image/png a.JPG:image/jpeg a.pdf:application/pdf a.tar.gz:application/x-compressed-tar \
            a.mp4:video/mp4 a.cpp:text/x-c++src Makefile:text/x-makefile a.md:text/markdown; do
    f="${pair%%:*}" want="${pair#*:}"
    got="$("$t" type "/nonexistent/$f")"
    [ "$got" = "$want" ] && ok "$f is $got" || bad "$f: got $got, want $want"
done
got="$("$t" type /)"; [ "$got" = inode/directory ] && ok "/ is a folder" || bad "/: got $got"

echo "default apps agree with xdg-mime"
for m in x-scheme-handler/https x-scheme-handler/http x-scheme-handler/mailto application/pdf inode/directory \
         image/png image/jpeg text/plain text/x-c++src video/mp4 audio/mpeg application/zip text/html; do
    want="$(xdg-mime query default "$m")"; got="$("$t" default "$m")"
    [ "$got" = "${want:--}" ] && ok "$m -> $got" || bad "$m: got $got, xdg-mime says ${want:--}"
done

echo "commands"
got="$("$t" command firefox.desktop "https://example.com/a b")"
case "$got" in *"firefox 'https://example.com/a b'") ok "firefox: $got";; *) bad "firefox: $got";; esac
got="$("$t" command kitty-open.desktop "/tmp/it's here")"
[ "$got" = "kitty +open '/tmp/it'\\''s here'" ] && ok "a NoDisplay handler, quoted: $got" || bad "kitty-open: $got"

[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
