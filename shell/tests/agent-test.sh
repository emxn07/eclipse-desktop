#!/usr/bin/env bash
# The agent's plumbing, in a throwaway Hyprland with its own D-Bus session and a sandboxed
# eclipsed: eclipse-msg get / set / unset (and that settings which run commands are refused),
# the agent's state as eclipsed keeps it, the Claude panel (eclipse-launch --agent) drawing an
# answer and following it as it is written, and `? request` in the launcher handing it to
# eclipse-agent. Claude itself is not run: a stand-in eclipse-agent records what it was asked.
#
#   shell/tests/agent-test.sh shell/build
set -u
# the test compositor leaves the real session's systemd target and variables alone
export HYPRLAND_NO_SD_VARS=1 HYPRLAND_NO_SD_TARGET=1
build="$(cd "${1:?usage: agent-test.sh <build>}" && pwd)"
if [ -z "${AGENT_TEST_INNER:-}" ]; then
    command -v dbus-run-session >/dev/null || { echo "agent-test: needs dbus-run-session"; exit 77; }
    exec env AGENT_TEST_INNER=1 dbus-run-session -- "$0" "$@"
fi
# The test compositor is a window in your session: while that is locked it gets no frames, so
# nothing in it is drawn again after the first frame
if [ "$(hyprctl locked 2>/dev/null)" = true ]; then echo "agent-test: the screen is locked; unlock it and run this again"; exit 77; fi
work="$(mktemp -d)"
fails=0
ok()    { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()   { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

real_runtime="$XDG_RUNTIME_DIR"
# Hyprland writes its WAYLAND_DISPLAY, DISPLAY and HYPRLAND_INSTANCE_SIGNATURE into the systemd
# user manager (past dbus-run-session): put the real session's back afterwards
saved_env="$(systemctl --user show-environment 2>/dev/null | grep -E '^(WAYLAND_DISPLAY|DISPLAY|HYPRLAND_INSTANCE_SIGNATURE)=')"
printf 'hl.config({ misc = { disable_hyprland_logo = true, disable_splash_rendering = true }, animations = { enabled = false }, xwayland = { enabled = false } })\n' > "$work/hypr.lua"
before_inst="$(ls "$real_runtime/hypr" 2>/dev/null)"
before_sock="$(ls "$real_runtime" | grep -E '^wayland-[0-9]+$')"
PATH="$work/bin:$PATH" timeout 120 Hyprland --config "$work/hypr.lua" > "$work/hypr.log" 2>&1 &
hypr_pid=$!
daemon=""
cleanup() {
    [ -n "$daemon" ] && kill "$daemon" 2>/dev/null
    pkill -P "$hypr_pid" 2>/dev/null; kill "$hypr_pid" 2>/dev/null
    for _ in 1 2 3 4 5; do # (Hyprland forks; on NixOS it runs as .Hyprland-wrapp)
        pgrep -f -- "$work/hypr.lua" > /dev/null || break
        pkill -f -- "$work/hypr.lua"; sleep 0.5
    done
    pkill -9 -f -- "$work/hypr.lua" 2>/dev/null; sleep 0.3 # it can ignore a polite one
    pgrep -f -- "$work/hypr.lua" > /dev/null && echo "agent-test: the test compositor is still running: kill it by hand"
    [ -n "$saved_env" ] && systemctl --user set-environment $saved_env 2>/dev/null
    [ -n "$sig" ] && rm -rf "${real_runtime:?}/hypr/${sig:?}"
    [ -n "$sock" ] && ! ss -xlH 2>/dev/null | grep -q "$real_runtime/$sock " && rm -f "${real_runtime:?}/${sock:?}" "${real_runtime:?}/${sock:?}.lock"
    rm -rf "$work"
}
trap cleanup EXIT
sig="" sock=""
for _ in $(seq 100); do
    sig="$(comm -13 <(echo "$before_inst") <(ls "$real_runtime/hypr") | head -1)"
    sock="$(comm -13 <(echo "$before_sock") <(ls "$real_runtime" | grep -E '^wayland-[0-9]+$') | head -1)"
    [ -n "$sig" ] && [ -n "$sock" ] && [ -S "$real_runtime/hypr/$sig/.socket.sock" ] && break
    sleep 0.1
done
[ -n "$sig" ] && [ -n "$sock" ] || { echo "agent-test: the test compositor didn't start"; exit 1; }

mkdir -p "$work/run" "$work/config/eclipse" "$work/state" "$work/bin"
ln -s "$real_runtime/hypr" "$work/run/hypr"
conf="$work/config/eclipse/eclipse.conf"
# (side_drawer off: the real pointer may rest on the test window's edge, and the drawer would replace the panel)
cat > "$conf" <<'CONF'
wallpaper = none
desk_clock = off
desk_media = off
launcher_standby = off
idle_lock = 0
idle_suspend = 0
side_drawer = off
bar_style = plain
CONF
touch "$work/config/eclipse/.welcomed"
# the stand-in agent: records its arguments
cat > "$work/bin/eclipse-agent" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$work/agent-calls"
EOF
chmod +x "$work/bin/eclipse-agent"
E() { env PATH="$work/bin:$build:$PATH" XDG_RUNTIME_DIR="$work/run" XDG_CONFIG_HOME="$work/config" XDG_STATE_HOME="$work/state" \
          WAYLAND_DISPLAY="$real_runtime/$sock" HYPRLAND_INSTANCE_SIGNATURE="$sig" "$@"; }
E "$build/eclipsed" 2> "$work/eclipsed.log" &
daemon=$!
msg() { XDG_RUNTIME_DIR="$work/run" "$build/eclipse-msg" "$@"; }
for _ in $(seq 50); do [ "$(msg ping 2>/dev/null)" = ok ] && break; sleep 0.1; done

echo "eclipse-msg: settings"
check "get reads a setting as written" '[ "$(msg get bar_style)" = plain ]'
check "get of a setting not in the file" '[ "$(msg get dock)" = "(not set)" ]'
# (eclipse-msg prints nothing for "ok": its exit status says it was done)
check "set changes it in eclipse.conf" 'msg set bar_style islands && grep -qx "bar_style *= *islands" "$conf"'
check "set takes a value with spaces" 'msg set clock_format "%H:%M %a" && [ "$(msg get clock_format)" = "%H:%M %a" ]'
check "unset takes it out again" 'msg unset clock_format && ! grep -q "^clock_format" "$conf"'
check "a setting that runs a command is refused" '! msg set claude rm -rf ~ 2>/dev/null && ! grep -q "^claude" "$conf"'
check "so is a custom widget" '! msg set custom.x.command touch /tmp/x 2>/dev/null'
check "and a name that isn't one" '! msg set "bad;name" 1 2>/dev/null'

echo "eclipse-msg: the agent"
check "idle at first" '[ "$(msg agent status)" = idle ]'
msg agent working what is my battery level > /dev/null
check "working: the question is kept" '[ "$(msg agent status)" = "working what is my battery level" ]'
mkdir -p "$work/run/eclipse-agent"
printf 'what is my battery level' > "$work/run/eclipse-agent/question"
printf 'It is at 80%% and charging.' > "$work/run/eclipse-agent/answer"
echo done > "$work/run/eclipse-agent/state"
msg agent done > /dev/null
check "done: idle again" '[ "$(msg agent status)" = idle ]'
sleep 0.5
check "done: the answer comes as a notification" 'hyprctl -i "$sig" -j layers | grep -q "eclipse-notification"'
msg notifications dismiss > /dev/null

echo "the Claude panel"
log="$work/draw.log"
E env ECLIPSE_DRAWLOG="$log" "$build/eclipse-launch" --agent > /dev/null 2>&1 & lp=$!
sleep 1.5
check "it draws the answer" 'grep -q "line:It is at 80% and charging." "$log"'
viewer="$(cat "$work/run/eclipse-agent/viewing" 2>/dev/null)"
check "it says it is showing it (no notification needed; $viewer: $(cat /proc/$viewer/comm 2>/dev/null))" '[ -n "$viewer" ] && [ "$(cat /proc/$viewer/comm 2>/dev/null)" = eclipse-launch ]'
# a new answer being written: the panel follows it
sleep 300 & fake=$!
echo $fake > "$work/run/eclipse-agent/pid"
echo working > "$work/run/eclipse-agent/state"
printf 'Turning it' > "$work/run/eclipse-agent/answer"
sleep 0.6
check "while it works, the words so far" 'grep -q "line:Turning it" "$log"'
printf ' down to 30%%.' >> "$work/run/eclipse-agent/answer"
sleep 0.6
check "and more as they arrive" 'grep -q "line:Turning it down to 30%." "$log"'
kill $fake 2>/dev/null
echo done > "$work/run/eclipse-agent/state"
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" "what next" enter
sleep 0.6
check "typing and Enter asks a follow-up" 'grep -qx -- "ask --follow what next" "$work/agent-calls"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" escape
wait $lp 2>/dev/null
check "closed: no longer marked as showing it" '[ ! -e "$work/run/eclipse-agent/viewing" ]'

echo "approval"
: > "$work/agent-calls"
echo approval > "$work/run/eclipse-agent/state"
printf 'Run: touch ~/x.txt\n' > "$work/run/eclipse-agent/denied"
printf 'I would like to create ~/x.txt.' > "$work/run/eclipse-agent/answer"
E env ECLIPSE_DRAWLOG="$log" "$build/eclipse-launch" --agent > /dev/null 2>&1 & lp=$!
sleep 1.5
check "the panel says what Claude wants to do" 'grep -q "line:Run: touch ~/x.txt" "$log"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" enter
sleep 0.6
check "Enter allows it (eclipse-agent approve)" 'grep -qx -- "approve" "$work/agent-calls"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" escape
wait $lp 2>/dev/null
echo done > "$work/run/eclipse-agent/state"

echo "the launcher's ?"
: > "$work/agent-calls"
E env ECLIPSE_DRAWLOG="$log" "$build/eclipse-launch" > /dev/null 2>&1 & lp=$!
sleep 1.5
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" shift+slash "turn it down" enter
sleep 0.8
check "? and a request: eclipse-agent is asked" 'grep -qx -- "ask turn it down" "$work/agent-calls"'
check "and the launcher becomes the Claude panel" 'hyprctl -i "$sig" -j layers | grep -q eclipse-launcher && kill -0 $lp 2>/dev/null'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" escape
wait $lp 2>/dev/null

echo "calendar today/week, routines, workspace, doc"
today_ymd="$(date +%Y%m%d)"
cat > "$work/today.ics" <<ICS
BEGIN:VCALENDAR
VERSION:2.0
BEGIN:VEVENT
UID:test-1@eclipse
DTSTART:${today_ymd}T140000
DTEND:${today_ymd}T150000
SUMMARY:Daily standup
LOCATION:Room 2
END:VEVENT
END:VCALENDAR
ICS
printf 'calendar.work = %s/today.ics\n' "$work" >> "$conf"
msg reload > /dev/null
sleep 0.2
check "calendar today lists today's event" 'msg calendar today | grep -q "Daily standup (Room 2)"'
check "calendar week includes the date" 'msg calendar week | grep -q "Daily standup"'

real_agent="$(cd "$(dirname "$0")/../.." && pwd)/bin/eclipse-agent"
R() { E env XDG_DATA_HOME="$work/data" "$real_agent" "$@"; }
check "routine add saves entry" 'R routine add morning 08:30 daily "briefing" > /dev/null && R routine list | grep -q "\[on\] morning"'
check "routine disable toggles off" 'R routine disable morning > /dev/null && R routine list | grep -q "\[off\] morning"'
check "routine enable toggles on" 'R routine enable morning > /dev/null && R routine list | grep -q "\[on\] morning"'
check "routine remove deletes it" 'R routine remove morning > /dev/null && R routine list | grep -q "No routines"'

printf '<html><body><h1>Notes</h1><p>Hello world</p></body></html>\n' > "$work/note.html"
check "doc extracts readable html text" 'R doc "$work/note.html" | grep -q "Hello world"'
check "workspace list shows workspaces" 'R workspace list | grep -q "Workspace "'
check "workspace empty finds a workspace" 'R workspace empty | grep -Eq "^[1-9][0-9]*$"'

printf 'greet | unlock | daily | on | say hello\n' > "$work/config/eclipse/agent-routines"
: > "$work/agent-calls"
msg unlocked > /dev/null
sleep 0.4
check "eclipsed runs unlock routine once" 'grep -qx -- "routine run greet" "$work/agent-calls"'
: > "$work/agent-calls"
msg unlocked > /dev/null
sleep 0.3
check "eclipsed does not repeat unlock routine same day" '! grep -q "routine run greet" "$work/agent-calls"'

rm -f "$work/run/eclipse-agent/question" "$work/run/eclipse-agent/answer"
E env ECLIPSE_DRAWLOG="$log" "$build/eclipse-launch" --agent > /dev/null 2>&1 & lp=$!
sleep 1.2
check "idle panel shows Daily briefing and Daily routines" 'grep -q "Daily briefing" "$log" && grep -q "Daily routines" "$log"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" escape
wait $lp 2>/dev/null

echo "names that try to leave the folder, and other people's text"
mkdir -p "$work/config/eclipse/agent-workspaces"; echo keep > "$work/config/eclipse/precious"
check "workspace remove can't reach another file" '! R workspace remove ../precious 2>/dev/null && [ -f "$work/config/eclipse/precious" ]'
check "workspace open can't either" '! R workspace open ../precious 2>/dev/null'
check "a workspace must be a number" '! R workspace gather foot "2 }) --" 2>/dev/null'
touch "$work/a file.txt"
check "find looks by name" 'R find "a file" "$work" | grep -qx "$work/a file.txt"'
check "find takes no options" 'R find --exec "$work" | grep -q "^Nothing in"'

if command -v foot > /dev/null; then # save a workspace with a terminal (in a folder with a space) and an app, then reopen it
    mkdir -p "$work/a dir"
    printf '#!/bin/sh\nexec foot --app-id stand-app sleep 60\n' > "$work/bin/stand-app"; chmod +x "$work/bin/stand-app"
    (cd "$work/a dir" && E foot sleep 60 > /dev/null 2>&1 &) ; (E stand-app > /dev/null 2>&1 &); sleep 1.5
    check "workspace save keeps the folder, and an app without one" 'R workspace save code > /dev/null && grep -qxF "$work/a dir	foot" "$work/config/eclipse/agent-workspaces/code" && grep -qxF -- "-	stand-app" "$work/config/eclipse/agent-workspaces/code"'
    R workspace open code 5 > /dev/null; sleep 2
    on5() { hyprctl -i "$sig" -j clients | jq -r '.[] | select(.workspace.id == 5) | .class' | sort | paste -sd ' '; }
    check "workspace open starts the terminal again ($(on5))" 'on5 | grep -qw foot'
    check "  and the app" 'on5 | grep -qw stand-app'
    check "  in its folder" '[ "$(readlink "/proc/$(pgrep -P "$(hyprctl -i "$sig" -j clients | jq -r ".[] | select(.workspace.id == 5 and .class == \"foot\") | .pid")" | head -1)/cwd")" = "$work/a dir" ]'
    for p in $(hyprctl -i "$sig" -j clients | jq -r '.[].pid'); do kill "$p" 2>/dev/null; done
fi

echo "who answers"
printf '#!/bin/sh\nexit 1\n' > "$work/bin/codex"; chmod +x "$work/bin/codex" # (not signed in, whatever this computer has)
# stand-ins: each says who it is, and records what it was given
cat > "$work/bin/claude" <<EOF
#!/bin/sh
printf '%s\n' "\$@" > "$work/claude-args"; cat > /dev/null
case "\$*" in *stream-json*) echo '{"type":"result","is_error":false,"result":"claude here","session_id":"s1"}' ;; *) echo "claude here" ;; esac
EOF
cat > "$work/bin/agy" <<EOF
#!/bin/sh
printf '%s\n' "\$@" > "$work/agy-args"; cp "$work/data/eclipse/agent/agy-settings.json" "$work/agy-rules" 2>/dev/null
echo '{"status":"SUCCESS","response":"gemini here","conversation_id":"c1"}'
EOF
printf '#!/bin/sh\nexec "$@"\n' > "$work/bin/stand-in-term"
printf '#!/bin/sh\nprintf "%%s\\n" "$*" >> "%s/said"\n' "$work" > "$work/bin/notify-send"
chmod +x "$work/bin/claude" "$work/bin/agy" "$work/bin/stand-in-term" "$work/bin/notify-send"
printf 'claude = stand-in-term claude\n' >> "$conf"
limit="$work/state/eclipse/agent-claude-back-at"; mkdir -p "$work/state/eclipse"
says() { R ask hello > /dev/null 2>&1; grep -q "$1 here" "$work/run/eclipse-agent/answer"; }
ran() { for _ in $(seq 20); do [ -s "$work/$1-args" ] && return 0; sleep 0.1; done; return 1; }
check "auto: Claude" 'says claude'
echo $(( $(date +%s) + 3600 )) > "$limit"
check "auto at Claude's limit, Codex not signed in: Gemini" 'says gemini'
check "Gemini's rules are valid, and don't allow find or fd" 'jq -e ".permissions.allow | index(\"command(eclipse-msg)\") and (index(\"command(find)\") or index(\"command(fd)\") | not)" "$work/agy-rules" > /dev/null'
rm -f "$work/agy-args" "$work/claude-args"
(cd "$work" && R chat --new "it's me")
check "auto at the limit: a full chat opens Gemini, asking before commands" 'ran agy && grep -qx "accept-edits" "$work/agy-args" && grep -qx "it.s me" "$work/agy-args" && [ ! -e "$work/claude-args" ]'
cp "$work/bin/agy" "$work/agy-works"
printf '#!/bin/sh\necho "{\\"status\\":\\"ERROR\\",\\"error\\":\\"Individual quota reached. Resets in 49h2m3s.\\"}"\n' > "$work/bin/agy"
cat > "$work/bin/ollama" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$work/ollama-args"
EOF
chmod +x "$work/bin/ollama"
R ask hello > /dev/null 2>&1
check "Gemini's quota is out: it says until when" 'grep -q "Gemini.s limit is reached: it is back at .* on " "$work/run/eclipse-agent/answer"'
check "and that is remembered (49 hours)" '[ $(( ($(cat "$work/state/eclipse/agent-gemini-back-at") - $(date +%s)) / 3600 )) = 49 ]'
(cd "$work" && R chat --new); sleep 0.5
check "a full chat then opens the local model" 'grep -q "^run qwen" "$work/ollama-args"'
cat > "$work/bin/codex" <<EOF
#!/bin/sh
[ "\$1" = login ] && exit 0
printf '%s\n' "\$@" > "$work/codex-args"
while [ \$# -gt 0 ]; do [ "\$1" = -o ] && out="\$2"; shift; done
if [ -e "$work/codex-out" ]; then echo '{"type":"turn.failed","error":{"message":"You'"'"'ve hit your usage limit. Upgrade to Plus, or try again at Dec 20th, 2099 3:05 PM."}}'; exit 1; fi
echo '{"type":"thread.started","thread_id":"t1"}'; [ -n "\$out" ] && echo "codex here" > "\$out"
EOF
check "with Codex signed in, auto asks Codex" 'says codex'
check "its rules let the everyday commands out, not find" 'grep -qF "pattern = [\"systemctl\",\"--failed\"]" "$work/data/eclipse/agent/.codex/rules/eclipse.rules" && ! grep -qF "[\"find\"]" "$work/data/eclipse/agent/.codex/rules/eclipse.rules"'
check "in the read-only sandbox, never asking" 'grep -qx "read-only" "$work/codex-args" && grep -qx "approval_policy=.never." "$work/codex-args" && grep -q "trust_level" "$work/codex-args"'
R briefing > /dev/null 2>&1
check "with other people's text, nothing leaves the sandbox" 'grep -qx -- "--ignore-rules" "$work/codex-args" && ! grep -q "trust_level" "$work/codex-args"'
rm -f "$work/codex-args"; (cd "$work" && R chat --new "hi there")
check "a full chat opens Codex" 'ran codex && grep -qx "hi there" "$work/codex-args"'
touch "$work/codex-out"; E env XDG_DATA_HOME="$work/data" AGENT_PROVIDER=codex "$real_agent" ask hello > /dev/null 2>&1; rm -f "$work/codex-out"
check "Codex's limit is said and remembered" 'grep -q "Codex.s limit is reached: it is back at 15:05 on" "$work/run/eclipse-agent/answer" && [ "$(date -d "@$(cat "$work/state/eclipse/agent-codex-back-at")" "+%F %R")" = "2099-12-20 15:05" ]'
mv "$work/agy-works" "$work/bin/agy"; rm -f "$work/state/eclipse/agent-gemini-back-at"
check "then auto goes on to Gemini" 'says gemini'
rm -f "$work/state/eclipse/agent-codex-back-at"
check "with both able to answer, Codex comes first" 'says codex'
rm -f "$limit" "$work/agy-args" "$work/claude-args"
(cd "$work" && R chat --new)
check "after it resets: Claude Code again" 'ran claude && [ ! -e "$work/agy-args" ]'
msg set agent_provider gemini
check "agent_provider = gemini: always Gemini" 'says gemini'
: > "$work/agent-calls"; msg claude hello there > /dev/null; sleep 0.4
check "and SUPER + A hands over to eclipse-agent" 'grep -qx -- "chat --new hello there" "$work/agent-calls"'
msg set agent_provider claude
echo $(( $(date +%s) + 3600 )) > "$limit"
check "agent_provider = claude: Claude, even at its limit" 'says claude'
rm -f "$limit"; msg unset agent_provider
now="$(date +%s)"
printf '%s\tMail\tOne\tfirst\n%s\tMail\tTwo\tsecond\n' "$now" "$now" > "$work/state/eclipse/notifications"
R digest 1
check "the digest gives Claude no tools" 'grep -qx -- "--tools" "$work/claude-args" && grep -q "While you were away" "$work/said"'
rm -f "$work/codex-args"; echo $(( now + 3600 )) > "$limit"; R digest 1; rm -f "$limit"
check "at Claude's limit Codex sums it up, in the sandbox" 'grep -qx -- "--ignore-rules" "$work/codex-args"'
E env XDG_DATA_HOME="$work/data" AGENT_PROVIDER=gemini "$real_agent" digest 1
check "nor Gemini any commands" 'jq -e ".permissions | (.allow == []) and (.deny | index(\"command(*)\"))" "$work/agy-rules" > /dev/null'
R briefing > /dev/null 2>&1
check "nor does the briefing" 'grep -qx -- "--tools" "$work/claude-args" && ! grep -q "eclipse-msg:" "$work/claude-args"'

cp "$work/bin/claude" "$work/claude-works"
cat > "$work/bin/claude" <<EOF
#!/bin/sh
echo run >> "$work/probes"; cat "$work/probe-says"
EOF
soon=$(( now + 7200 )); rm -f "$limit"
echo '{"type":"rate_limit_event","rate_limit_info":{"status":"allowed","resetsAt":'$soon'}}' > "$work/probe-says"
R limit-check
check "limit-check: a short hiccup isn't the limit" '[ ! -e "$limit" ] && [ "$(wc -l < "$work/probes")" = 1 ]'
E env ECLIPSE_LIMIT_CHECK=1 XDG_DATA_HOME="$work/data" "$real_agent" limit-check
check "  and it never sets itself off" '[ "$(wc -l < "$work/probes")" = 1 ]'
echo '{"type":"rate_limit_event","rate_limit_info":{"status":"rejected","resetsAt":'$soon'}}' > "$work/probe-says"
: > "$work/said"; R limit-check; R limit-check
check "  the real limit is remembered, said once, with who answers" '[ "$(cat "$limit")" = "$soon" ] && [ "$(grep -c "Until then Codex answers" "$work/said")" = 1 ]'
rm -f "$limit"; mv "$work/claude-works" "$work/bin/claude"

rm -f "$work/run/eclipse-agent/question" "$work/run/eclipse-agent/answer"; : > "$log"
E env ECLIPSE_DRAWLOG="$log" "$build/eclipse-launch" --agent > /dev/null 2>&1 & lp=$!
sleep 1.2
check "the Claude panel shows who answers" 'grep -q "Who answers: Automatic" "$log"'
WAYLAND_DISPLAY="$real_runtime/$sock" "$build/tests/typekeys" escape
wait $lp 2>/dev/null

[ "$fails" -eq 0 ] && echo "agent-test: all passed" || echo "agent-test: $fails failed"
exit $((fails > 0))
