# Changelog

All notable changes to Eclipse. The format follows [Keep a Changelog](https://keepachangelog.com/),
and versions follow [semantic versioning](https://semver.org/). Every number under
"Performance" was measured with `bench/bench.py`; the raw output is in `bench/results/`.

## [Unreleased]

## [0.5.0] - 2026-12-17

### Added

- **NixOS support.** Eclipse is now a flake (`flake.nix`): the package
  (`packages.<system>.default`), a NixOS module (`nixosModules.default`), an overlay and a dev shell.
  `programs.eclipse-desktop.enable = true` turns on Hyprland and installs Eclipse, what the panels
  and keys call (`extraPackages`), and the system parts `install.sh` sets up on Arch: the lock
  screen's PAM service, polkit, the portals, gnome-keyring, NetworkManager, Bluetooth,
  power-profiles-daemon, PipeWire, the fonts, and links for the few `/usr/share` paths the config
  names (`usrPaths`). Then `eclipse-setup` (`install.sh --nixos`) installs the Hyprland config,
  links the programs into `~/.local/bin` and switches to Eclipse. `eclipse-update` on NixOS says how
  to update through the flake. Installation steps for both systems are in the README.
- A showcase video (`docs/showcase.mp4`, with a moving preview at the top of the README): foot,
  fish, fastfetch, btop and cava, the dashboard and panels, the agent at work, wallpaper colours.

- **Choose who answers** (`agent_provider`): `auto` (Claude, then Codex, Gemini and a local model
  at its limit), or always `claude`, `gemini` or `local`. "Who answers" in the Claude panel and in
  Settings → Apps. SUPER + A, the launcher's "Claude" and the bar's right-click open the next one while
  Claude is at its limit, and Claude again after it resets. Gemini's own quota is remembered the
  same way: while it is out, the local model answers. `eclipse-agent limit-check`, as a Claude Code
  `StopFailure` hook, notices the limit in a Claude Code window too.
- **Codex** (OpenAI's CLI) can answer too: `agent_provider = codex`, or in `auto` straight after Claude, once
  you have run `codex login`. What it runs stays in Codex's read-only sandbox, apart from the same
  everyday commands Claude may use.
- **Daily briefings and routines (`eclipse-agent briefing`, `eclipse-agent routine`)**:
  - `eclipse-agent briefing` gathers today's weather, calendar (`eclipse-msg calendar today`),
    battery, disk and failed services and asks the agent for a short briefing. Setting
    `agent_briefing` (`off`, `on` on first unlock of the day, or `HH:MM`) runs it automatically
    from `eclipsed` with zero idle cost.
  - `eclipse-agent routine list|add|remove|enable|disable|run|tick|--open` manages scheduled
    prompts in `~/.config/eclipse/agent-routines` (e.g. `morning | 08:30 | weekdays | on | briefing`),
    checked by `eclipsed` on its minute clock and on unlock. `eclipse-agent digest` now also falls
    back to Gemini when Claude's limit is reached.
  - `eclipse-msg calendar today` and `eclipse-msg calendar week` list today's and this week's
    events from Eclipse's parsed calendars.
- **Workspaces on demand and document reading (`eclipse-agent workspace`, `eclipse-agent doc`)**:
  - `eclipse-agent workspace list|empty|save|open|gather|remove` lists workspaces, finds the next
    empty workspace, saves a workspace's apps (and terminal folders) to
    `~/.config/eclipse/agent-workspaces/`, reopens them on demand, and gathers matching windows.
  - `eclipse-agent doc PATH` extracts readable text from PDF, DOCX, ODT, HTML and text files; quick
    asks can now also use `stat`, `file`, `wc` and `du`, and `eclipse-agent find NAME` (looks only:
    `find`, `fd` and `rg` themselves can delete files or run programs, so they still ask).
- The briefing and the notification digest run without any commands: they read text other people
  wrote (invitations, messages), which must not be able to make the agent do something.
- `eclipse-agent checkup`: the agent looks over the system (disk, memory, failed services, recent
  errors, how old the packages are, generations), says in a few sentences what is fine and what
  needs you, and tries the first step of any fix so you can allow it. More read-only commands for
  quick asks (systemctl --failed, journalctl, nix flake metadata, nixos-rebuild list-generations).
- **Bar transparency** (Settings → Bar, a slider: 0% solid to 100% none of its background):
  `bar_opacity`, the bar's own; left out, it follows `opacity` as before.
- **Backups when Claude's limit is reached.** The agent reads Claude Code's rate-limit report; when
  Claude isn't allowed now, it notes when that resets and asks **Gemini** (Antigravity CLI, `agy`,
  signed in with Google; the everyday commands as its `--settings` permission rules, in
  `--mode accept-edits`: agy's default "auto" approved unlisted commands by itself in a test, so
  that mode is never used, and file writes and the web are denied outright) until then, and a **local model**
  (Ollama, `agent_local_model`, default qwen3.5:9b) if Gemini can't answer; then Claude again.
  The local one runs through `bin/eclipse-agent-local`, a small tool loop that runs only the
  allowed commands, without a shell. The Claude panel says who answered and when Claude is back;
  the notification is marked "(Gemini)". Settings `agent_gemini_model`, `agent_local_model`.
- **The agent asks before it does more.** Anything a quick ask tries beyond its everyday commands
  (editing a file, installing an app, `sudo nixos-rebuild`, the web) is refused and recorded, and
  shown as "Claude wants to: Run … / Change …" in the Claude panel, or a "Claude needs your OK"
  notification, with **Allow**: `eclipse-agent approve` resumes the same conversation with exactly
  that allowed (an `Edit(//path)` or exact `Bash(command)` rule, and the folder if it is outside
  your home), for that run only. "Not now" (`eclipse-agent deny`) lets it go.
- **The agent remembers you**: `~/.config/eclipse/agent-memory.md`, read on every ask and yours to
  edit ("What Claude knows about you" in the Claude panel). Tell it something worth keeping and it
  adds a line (`eclipse-agent remember`).
- On NixOS the agent knows how to change the system: the flake, the packages module, a dry run
  first (it stops and asks before anything that would compile a lot), then
  `nixos-rebuild switch --max-jobs 2 --cores 4` at low priority, and a commit.
- `window_corners = square` (Settings → Look → "Rounded window corners" off): every window with
  square corners. Applied at once, and `conf/look.lua` reads it whenever Hyprland loads its config.
- **Claude as an app** (`eclipse-agent.desktop`, with a friendly blue robot for its icon):
  the launcher lists it and the dock can pin it
  (`dock_apps = ... eclipse-agent`); it opens the Claude panel. The bar's `claude` widget shows the
  same logo, always (a yellow line under it while the agent works).
- **The agent.** `? request` in the launcher (or ✦ on the bar) hands it to Claude Code, which does
  it with this desktop's own tools and answers in the new **Claude panel**
  (`eclipse-launch --agent`): the answer as it is written (the panel watches it with inotify;
  nothing runs while you don't ask), the tool it is using, a line for a follow-up (Enter carries
  on, Ctrl + Enter starts afresh), Stop, "Continue in Claude Code" and "Copy the answer".
  Ctrl + Enter on the launcher's `?` row still opens Claude Code in a terminal. `bin/eclipse-agent`
  runs each ask: Claude Code in `dontAsk` mode with a fixed list of tools (eclipse-msg, hyprctl,
  wpctl, brightnessctl, playerctl, nmcli, bluetoothctl, powerprofilesctl, read-only commands), no
  web access, notes written fresh for it on every ask from `eclipsed --help`, and the focused
  window's name in front of the request. Settings `agent_model` (sonnet) and `agent_effort` (low).
- **eclipse-msg `get KEY`, `set KEY VALUE`, `unset KEY`**: one eclipse.conf setting, read or
  changed (applied by the file watch). Settings that run a command (`terminal`, `claude`,
  `custom.*`...) are refused: those only by editing the file.
- **The agent's context**: SUPER + SHIFT + A asks about the selected text (or the clipboard),
  SUPER + CTRL + A about an area of the screen you draw (`eclipse-agent about selection|screen`).
- ✦ on the bar turns yellow while the agent works (its tooltip says on what); a click opens the
  Claude panel, a right-click Claude Code. Answers you didn't read in the panel come as a
  notification ("Continue in Claude Code"; a click on it opens the panel).
- `agent_digest = on` (off by default): after you unlock, if you were away 10 minutes or more and
  at least two notifications came in, Claude sums them up in one. eclipse-lock now tells eclipsed
  when it has locked (`eclipse-msg locked`).
- `shell/tests/agent-test.sh` (20 checks, with a stand-in agent); `typekeys` knows `slash`.
- `eclipse-switch` starts and stops setups that bring their own script: a setup whose folder
  (`~/.config/hypr.NAME`) has an executable `shell` is started with `shell start`, stopped with
  `shell stop` when you switch away, and checked on screen with the layer names `shell layers`
  prints (falling back to Eclipse if nothing appears).
- **`bar_logo`**: the logo widget shows the system it runs on (read from `/etc/os-release`), so the
  NixOS snowflake on NixOS and the Arch logo on Arch, each in its own colour; or set it to one of
  25 distro marks (Settings → Bar → Logo, Enter for the next). The widget was always the Arch logo.
  The mark is centred in its pill by what it draws: Nerd Font logos spill past their advance
  width, which left the NixOS snowflake about 3.5 px right of centre.
- **`eclipse-switch serpantinum`** again: `./install-serpantinum.sh` sets up Serpantinum 2.2.10 (and
  its core and gamma helpers, checked against its own PKGBUILD's checksums) in
  `~/.local/share/serpantinum`, on your own keybinds (`~/.config/hypr.serpantinum` loads
  `hypr.eclipse`). Not its package, so it shares Caelestia's quickshell-git instead of replacing
  it; not kitty, its audio engine or its file manager; no D-Bus activation files. Its theming of
  other programs is off (your terminal, GTK, Qt, cava, fastfetch are never recoloured) and its idle
  times are Eclipse's. Leaving it stops everything of it: its own `stop` leaves nine processes
  behind (file watchers, a focus tracker, a sound loop), which `eclipse-switch` ends. Measured in a
  test session: ~540 MB (Quickshell's own heap; Caelestia ~400 MB, Eclipse ~10 MB).
- `eclipse-switch` goes back to Eclipse by itself when Caelestia or Serpantinum puts nothing on
  screen within 10 s.
- **`eclipse-switch caelestia`**: Caelestia's shell (its own packages, `./install-caelestia.sh`)
  as another setup, on **your own Hyprland config and keybinds** (`~/.config/hypr.caelestia` is one
  file that loads `hypr.eclipse` and swaps `apps.shell`, `apps.lock` and `apps.msg`).
  `eclipse-caelestia` passes the binds' eclipse-msg requests on: launcher, power -> session menu,
  notifications -> sidebar, settings -> its settings window, panels -> dashboard, area and
  screen screenshots, media, brightness, dismissing notifications; the rest fall back as without
  eclipsed. The installer never runs Caelestia's dotfile installer, turns off every theme target
  in `~/.config/caelestia/cli.json` (no rewritten gtk.css, fuzzel.ini, htoprc..., no recoloured
  terminals), and stops before changing anything if a file it didn't make is in the way. Every
  other setup stops Caelestia when switched to.

- `eclipse-switch caelestia --now` goes back to Eclipse by itself if nothing of Caelestia is on
  screen after 10 s (it had left a blank screen when Caelestia failed to load), and says why from
  Caelestia's log. `install-caelestia.sh` also installs `sndio` (caelestia-shell's services plugin
  needs libsndio.so.7 but doesn't depend on it) and warns when Quickshell was built before the
  installed Qt (an AUR helper can reuse an old build: `paru -S --rebuild quickshell-git`).

- **`eclipse-update`**: the newest Eclipse from GitHub in one command, or from Settings → Help
  and more → Update Eclipse (in a terminal). It lists what's new, updates, builds, installs and
  restarts Eclipse and reloads Hyprland's config; `--check` only looks. If GitHub's history was
  rewritten it says to download a fresh copy, and how. The installer records where Eclipse was
  downloaded, installs it, and now asks for a password only when a package is actually missing.

### Changed

- **The night light says when it can't work.** It is hyprsunset; without it installed, the
  desktop menu's switch did nothing and the others weren't there. Every switch now goes through one
  helper: shown either way ("not installed"), and pressing one says to `sudo pacman -S hyprsunset`.
- **A new install looks like the screenshots.** The shipped `eclipse.conf` (what the installer
  copies) turns on the current look: the islands bar with pill workspaces, the material clock,
  the media card and filled pills; Nord with the wallpaper's accent and Adwaita Mono; the
  dashboard and lock dashboard; hot corners and the right edge; the digital desktop clock in a
  gradient, the weather and usage-graph widgets. Before, a fresh install got the plain look of
  0.2.0. A setting missing from the file still falls back to its plain built-in value.
- `./install.sh --reset-settings` starts an existing install's settings again from the shipped
  file (the old one kept as `eclipse.conf.bak-DATE`): updating never overwrites your settings, so
  this is how an earlier install gets the new look.
- The shipped `eclipse.conf` had a comment after two values, which the reader takes as part of the
  value: a fresh install got the plain desktop clock instead of the digital card, and no wallpaper
  transition. The comments are on their own lines now.
- The README's screenshots show the current look (dashboard, side bar, dials and cards,
  settings, notifications), taken on a test screen with made-up weather.

### Fixed

- "What Claude knows about you" opened nothing when Markdown files open in a terminal editor (nvim):
  it now opens the file in your `editor`, or nvim in your terminal.
- The Claude panel could miss the answer as it was written (it began watching on the thread that
  builds the first rows, after the main loop had started waiting), and once watching it rebuilt
  itself without end (its own "I'm showing this" marker woke the watch): now the main loop starts
  the watch and only the files it shows count. `agent-test.sh` skips while the screen is locked
  (the test compositor then gets no frames).
- App icons that changed with an update kept their old look in the dock, taskbar and launcher on
  NixOS: the icon cache knew a file had changed by its time, and every file in the Nix store
  dates from 1970. It also notes where the icon's path really leads now, which an update changes.
- "Continue in Claude Code" on an agent's answer said "No conversation found": `--continue` doesn't
  find conversations started with `claude -p`. It now resumes that exact one (`--resume`, the id
  saved from the answer), and asks and chats run in your home folder rather than the agent's own.

## [0.4.0] - 2026-11-28

Richer panels and more movement, still nothing running at rest: the sound and brightness panels
as dials, battery, system and weather panels as cards; a side bar (`bar_position = left` /
`right`); desktop widgets that resize, a usage graph and a battery widget; a gradient clock, a
music card tinted by its album art, a countdown on notifications; a login animation and an
unlock transition; hot edges and corners; more workspace styles and wallpaper transitions;
right-click menus for the dock, and adding apps to it from the launcher. The memory leak check
passes again (the desktop clock's big digits are drawn as outlines), and `bar-test.sh` runs on a
fixed screen. First published on GitHub.

### Added

- **Unlocking has a transition too**: when the password is right, the lock screen dissolves into
  the desktop's own wallpaper over 0.55 s, opening out a little, and then unlocks; the bar's
  widgets then rise in as at login (`eclipse-msg unlocked`; not with `login_animation = off`). The
  unlock keeps its time whether frames come or not. Tested in `lock-test.sh`, which caught two
  hangs on the way (the password checker heard twice; a roundtrip inside a read).
- **A login animation** (`login_animation = on`): the wallpaper rises out of black, settling from a
  little closer (1.08x) into place over 1.4 s, while the bar's widgets rise in one after another
  and the desktop's cards and clock fade in (a new Hyprland rule; the weather, battery and analog
  cards also get the blur the others had). Once per start, on the screens there at the time; not
  after a crash. The frames are the wallpaper's own, paced to the screen, then its copy is freed.
- Typing the dock's apps in Settings says, as you type, which names find no installed app ("Not
  installed (left out): …", in red), or that all were found. Tested in `settings-test.sh`.
- **Into the dock from the launcher**: right-click an app (or Ctrl + D on it) to add it to the end
  of the dock, again to take it off; its row says "In the dock". Tested in `launch-test.sh`.
- **Right-click on an app in the dock**: its menu over its icon: New window, Remove from dock
  (takes just that name out of `dock_apps`), Dock settings. Tested in `bar-test.sh`.
- **The sound, brightness, battery, system and weather panels reworked** (after Serpantinum's
  popups), still the same rows underneath, so the keyboard works as before (`launch/faces.cpp`):
  - Sound: the volume as a big **dial** (drag round it, scroll on it, arrow keys; its middle
    mutes), the level running teal to lavender with ticks round it; Mute, Mic and Mixer as tiles;
    the output and input devices as tiles, the one in use lit.
  - Brightness: the same dial in sunrise colours; night light and the keyboard light as tiles.
  - Battery: a card with a big battery filling up (a bolt while plugged in), the charge, the
    state, the time left, and its watts, health, capacity and cycles as chips; power modes as
    three tiles.
  - System: processor, memory, temperature and disk as live rings, threads, load and uptime as
    chips; the last minute's graphs under them.
  - Weather: one card: the sky's icon, the temperature, feels like, humidity and wind; the next
    twelve hours as a temperature curve with their icons; the next six days in columns with a
    rain bar each.
  Drawn only when the panel draws; nothing animates on its own. `panels-test.sh` checks they're
  drawn.
- **Eye candy, all of it free at rest** (drawn once, or animating only for the moment something
  changes):
  - `desk_clock_color = gradient`: the desktop clock's digits run from their colour into the
    wallpaper's accent (on the digital card, the minutes). Free now that big text is drawn as
    outlines (`TextOpts::fill`).
  - The music card takes on its album art's colour: a wash from the left, a glow behind the
    cover, an edge in that colour. Worked out once per song.
  - Notification popups show the time they have left: a thin line along the bottom, shrinking to
    the middle (frames only while a popup is up, at the screen's pace).
  - The battery card's fill glides to a new charge, and fills up from empty when it appears.
- **Two more desktop widget looks**: `desk_usage_style = graph` draws the processor and memory as
  soft filled curves over the last readings (60 kept, a byte each), the newest at the right; and a
  **battery widget** (`desk_battery`): a big battery filling up to the charge, green while
  charging and red when low, a bolt while plugged in, the charge large and the time left under
  it. Both resize, snap and come off with a right-click like the others; Settings → On the
  desktop has them.
- **A side bar** (after Serpantinum's SideBar): `bar_position = left` or `right`, or Settings →
  Bar → Bar position (now top, bottom, left, right). The same widgets one above another — the
  top, middle and bottom being `bar_left`, `bar_center` and `bar_right` — each its icon, with a
  short value under the battery, weather, volume, processor and memory; the clock the hours over
  the minutes (and the day, with `bar_clock = material`); workspaces a column of numbers, pills or
  Pac-Man heading down. Islands, the visualizer, tooltips, rearranging by dragging and the
  start-up slide-in all work down it. Panels open beside it, level with the widget; the dock,
  desktop clock, cards and edge panels keep clear of it. Tested in `bar-test.sh`.
- **The notification history as cards** (after Serpantinum's notification box): grouped by app
  under its name and count, each one a card like the popups: the app's icon (from the icon theme,
  by its name) in a raised box, the title, when, the message on up to two lines; a × on the
  card under the pointer (or Delete) takes just that one away (`notifications-forget`, new in
  eclipsed). Click still copies it, Ctrl+Enter still silences its app.
- **Desktop cards resize**: drag a card's bottom-right corner (60 % to 200 %; `desk_scale.NAME`,
  e.g. `desk_scale.weather = 1.4`). Each is drawn at its own size and scaled, so text stays
  sharp; clicks on its buttons are scaled back. While the corner is dragged its surface is as big
  as the card can get, so the pointer stays on it. Tested in `bar-test.sh`.
- **Three more wallpaper transitions** (`wallpaper_transition`; Settings → Look → Wallpaper
  change): `blinds` (fourteen slats opening downwards), `pixels` (32 px blocks in a scattered
  order) and `slide` (the new picture in from the right), drawn like circle and wipe: frames
  only for the 0.65 s it takes. Tested partway through in `wallpaper-test.sh`.
- **Two more workspace styles** (`bar_workspaces`; Settings → Bar → Workspaces, which now steps
  through them), after Serpantinum's `NumbersFace.qml` and `PacmanFace.qml`: `numbers` now has
  equal cells and a highlight sliding behind the current one (0.2 / 0.35 s); `pacman` shows a
  pellet for each empty workspace (every other one a power pellet), a ghost where there are
  windows, and Pac-Man on the current one, sliding to the next (0.32 s) chomping three times and
  facing the way he went. Frames only while something moves.
- **Hot edges and corners** (`edge_left`, `edge_right`, `corner_top_left`, `corner_top_right`,
  `corner_bottom_left`, `corner_bottom_right`; Settings → Hot corners): the pointer pushed into a
  corner opens a panel there (the launcher, control centre, notifications, dashboard, windows,
  wallpaper, power menu or Settings); against an edge, the panel slides in along it (like the
  side drawer) and goes when the pointer leaves it. 2 x 2 px spots in the corners, 1 px strips
  on the edges (stopping 80 px short of the corners: on the way into a corner the pointer brushes
  the edge, and an edge's panel opening first used to cover the corner); nothing at all over a
  fullscreen window, nor again within a second. A corner's panel goes when the pointer leaves it,
  or moves 150 px away from the corner without going onto it (`--hover`); an edge's when the
  pointer leaves it. Tested in `bar-test.sh` (the corner reached along the edge, as a mouse does).
- **The bar rises in when it starts** (Serpantinum's start): each widget comes up 15 px and fades
  in, 50 ms after the one before (0.65 s, out-quint). About a second of frames, once.

### Changed

- **The volume and brightness popup in Serpantinum's shape** (`popouts/Osd.qml`): 296 x 58,
  rounded corners rather than a pill, the icon and the number each in a 58 wide cell, an 18 high
  bar between them that glides to a new level (0.12 s) instead of jumping.

### Fixed

- An app in `dock_apps` can be named by the command it runs too (`code` finds Visual Studio Code,
  whose desktop file is `com.microsoft.VSCode`); before, such a name was quietly left out.
- Any click on a dock app with no window open started it, a right-click included.
- **The memory leak check passes again.** What grew was cairo's cache of glyph images for the
  desktop clock's big digits (20-30 KB each): every new minute, theme change or reload made
  another set, kept in a cache of up to 512 pages of glyphs, so ~2 KB a round in the soak test and
  megabytes over a day. Text 56 px or taller is now filled as outlines (`draw::text`), which looks
  the same at that size and caches nothing big: with the clock on, the heap stays flat (5028 ->
  5030 kB over 300 idle rounds, was 6059 -> 6356) and starts ~1 MB smaller. `soak-test.sh` takes
  `SOAK_CONF` (extra settings) to test such things.
- The side drawer (and a hot edge's panel) stayed open when the pointer touched the screen edge
  above or below the panel and then moved away without going over it: only the panel itself
  checked how far the pointer had gone. The screen behind it now checks too.
- `bar-test.sh` runs on a 1920 x 1080 headless screen (the test window's own output switched off)
  and moves the pointer as a mouse does: where things landed used to depend on the size of the
  test window, so on what else was open, and checks failed at random. This is how the bug above
  showed up.
- The widgets at the right of the bar were spaced by the gap after each rather than before it
  (with islands, a widget's own pieces could end up an island's gap apart).

## [0.3.0] - 2026-11-28

Serpantinum's look, in Eclipse's code: its bar faces (pill workspaces, the material clock, the
media card, tinted pills, the focus timer), its dashboard, settings window (sidebar, cards,
search), notification cards, network popup, desktop menu and widgets (weather, a digital clock,
snapping), and its lock screen dashboard; widgets dragged along the bar; a test that checks what
panels draw; smaller programs (eclipsed 11.4 -> 10.3 MB idle). Licence: AGPL-3.0-or-later.

### Added

- Settings (SUPER + K) now covers what could only be set in `eclipse.conf` before:
  - **Weather:** the town (typed in; the weather widget goes on the bar with it) and
    Fahrenheit.
  - **Calendars:** add an iCal address or .ics file (it offers a name), edit one with Enter,
    remove it with Delete; how long before an event the reminder comes.
  - **Notifications:** which corner the popups use, and a rule per app (as usual, silent,
    ignored), offered for every app that has sent you something, or any app typed in.
  - **Lock screen:** music and weather on it, and how long a key unlocks after an automatic lock.
  - **Screens:** a bar on each screen or not (shown with more than one screen).
  - **Your own widgets:** add one (a name and a command; it updates every minute and goes on
    the bar), edit its command, remove it with Delete. Each one also gets a switch under
    "Show on the bar".
  - **Show on the bar:** the widgets in the order they sit on the bar (left, middle, right,
    then the ones not on it); Shift + Up / Down moves the selected one, on into the next part
    of the bar past the end of one (the window title skips the middle, where it can't shrink).
    Weather, the recording indicator and Caps Lock are in the list too.
  - **A screen's own widgets:** with two or more screens, switch on "has widgets of its own"
    for one (it starts as a copy of the shared bar), then "Arranging" chooses which bar the
    list above shows and changes.
  - **Wallpaper folder** (what the picker shows; a folder that doesn't exist is marked).
  - **Apps:** the terminal (listing the ones installed), the text editor, the system monitor,
    and the folder Claude starts in. Emptying one goes back to the usual.
- Ctrl + V pastes into any input line (search, a Wi-Fi password, a setting). Long text shows
  its end, where you type, instead of its start.

- **Wallpaper fill modes** (`wallpaper_fill`, and in Settings under Look): cover (as before),
  fit (the whole picture, dark bands beside it), center (at its own size) and tile. Centre and
  tile are drawn one picture pixel per screen pixel, whatever the scale. Test:
  `wallpaper-test.sh` reads the colours back from screenshots.

- **Bar height** (`bar_height`, 24 to 56) and **auto-hide** (`bar_autohide`): the bar waits as
  an invisible one-pixel strip along its edge, comes out over the windows when the pointer
  touches it, and goes back 0.6 s after the pointer leaves (unless it comes straight back).
  Both are in Settings under Look. Tested in `bar-test.sh` (sizes, reserved space, pointer in
  and out).

- **Control centre** (`eclipse-launch --control`; the new `control` bar widget, off unless you
  switch it on under "Show on the bar"; "Control centre" in the launcher): a card with your
  name, the date and uptime (Enter: the power menu), nine tiles three to a line (Wi-Fi opens
  its panel and is never switched off from here; Bluetooth, Do Not Disturb, night light, stay
  awake and dark mode switch; power mode steps to the next; screenshot; Settings), volume and
  brightness, and what's playing. Up / Down move a line of tiles, Left / Right a tile,
  Ctrl + Enter opens a tile's own panel. Tiles are a new kind of row (`Kind::Tile`) that any
  panel can use. Tested in `settings-test.sh` (reaching tiles by keys, switching, opening
  Settings from it).

- **Eye candy, cheap kind:** a soft shadow round every panel (drawn by the panel itself, only
  while it is open: drawing a panel went from 3.6-4.7 ms to 4.4-5.9 ms, measured with
  `ECLIPSE_TIMING` in the test compositor). Hyprland now blurs behind tooltips and the desktop
  cards too, panels grow slightly into place as they open, notifications slide in from their
  edge and the volume/brightness popup pops in (`dots/hypr/conf/rules.lua`; Hyprland does the
  work, the shell's idle cost is unchanged).
- **Wallpaper crossfade:** a new wallpaper is drawn as a second surface over the old one
  ("eclipse-wallpaper-fade", which Hyprland fades in); the old one is let go a second later.
  The first wallpaper at login still just appears. Tested in `wallpaper-test.sh`.

- **GTK and Qt apps in the palette** (`theme_apps = on`, or Settings → Appearance): eclipsed
  writes `~/.config/eclipse/theme/gtk.css` (libadwaita's and GTK 3's named colours, and the
  CSS variables GTK 4.16+ and libadwaita read) and `eclipse.colors` (a KDE colour scheme), on
  every theme change. Switching it on points `~/.config/gtk-3.0/gtk.css` and
  `~/.config/gtk-4.0/gtk.css` at the first (GTK 3 keeps your other imports), sets GTK 3's theme
  to adw-gtk3 (if installed; it follows dark/light), and points qtengine, qt6ct and qt5ct at
  the second. Every file changed is first copied to `NAME.before-eclipse`; switching it off
  puts each back exactly (or removes a file that wasn't there). Checked with real apps in the
  test compositor: zenity (libadwaita), Thunar (GTK 3) and Dolphin (Qt) take the palette;
  pavucontrol (plain GTK 4) can't. Test: `theme-apps-test.sh` (a stand-in gsettings, so it
  never changes your desktop).

- **Island bar** (`bar_style = islands`; Settings → Look → Bar style steps through floating,
  full and islands): no strip, each widget in a rounded pill of its own with the wallpaper
  (blurred by Hyprland) between them; the workspace numbers, tray icons and open windows each
  share one pill.

- **Stacked clock** (`desk_clock_style = stacked`; Settings → "Hours over the minutes"): the
  hours over the minutes, set tight, on the desktop and on the lock screen.
- **Lock screen:** your picture (`~/.face`) in a ring above your name, or your initial in an
  accent-coloured circle; left out on a screen too short for it. The password box is a pill.

- **Control centre, dashboard style:** under the switches, "At a glance": the weather (opens
  the forecast), the processor with its temperature and the memory, each with a level bar
  (open the system panel; read every two seconds while the panel is open, nothing when it is
  closed); along the bottom, Lock, Suspend, Restart and Shut down as four small buttons (the
  power menu's own commands). Nothing that was there before was taken away. Tiles can now sit
  any number to a line (`Item::tile_cols`), show a level (`Item::meter`), and without a
  subtitle are drawn small: the icon over the name.

- **Desktop widgets:** an analog clock with a wavy edge and hands in the accent colours
  (`desk_analog`, redrawn once a minute), and processor, memory and disk as three rings
  (`desk_usage`, from the readings eclipsed already takes, redrawn only when a figure moves by
  a whole percent). Both in Settings under "On the desktop", each with a position.

- **Wallpaper transitions:** besides the fade, `circle` (the new picture opens out from the
  middle) and `wipe` (a slanted edge sweeping in from the left), drawn by eclipsed over the old
  picture a frame per screen refresh for 0.65 s, eased out; the copy of the picture they need is
  freed when they end. `wallpaper_transition`, and Settings → Look → Wallpaper change. Surfaces
  can ask for their next frame from inside a draw (`LayerSurface::another_frame`). Tested in
  `wallpaper-test.sh` (new picture in the middle and old in the corners partway, then all new).

- **Wallpaper picker as a carousel** (`wallpaper_picker = carousel`, the default; `grid` keeps
  the old one): slanted cards, the chosen one large in the middle with its name, the others
  narrowing and dimming away from it; above them colour chips (All, red, orange, yellow, green,
  blue, purple, pink, grey) that show only pictures of that colour, each picture's colour
  worked out once and kept in `~/.cache/eclipse/wallpaper-colours`. Left / Right or the wheel
  move along, Up / Down change the colour, Enter or a click on the middle card sets it. After
  Serpantinum's picker (ideas only: none of its code). Tested in `settings-test.sh`.

- Settings → Appearance → **Font**: JetBrainsMono Nerd Font, Adwaita Mono (Serpantinum's
  default) or Adwaita Sans; the icons always come from the Nerd Font behind it.

- **Music card** at the top of the media panel (after Serpantinum's player; ideas only): the
  album art as a disc that turns while the music plays, the title, "By" the artist and the
  player as a chip, a progress line that waves where it has played (click or drag it to seek),
  and round previous / play-pause / next buttons. Keys: Enter or Space plays or pauses, Left /
  Right move 5 % of the track, N / P the next or previous track. Moving only while the panel is
  open and the music plays, a frame per screen refresh, repainting just the card
  (`Kind::Player`; panels are now paced to the screen). The CPU it takes while moving is not
  measured yet.

- **Timer, stopwatch and pomodoro** (`desk_timer`; Settings → On the desktop): a card played
  with directly (tabs, start/pause, reset, scroll for the timer's minutes), kept by eclipsed so
  it runs whatever is open; a notification and the freedesktop alarm sound when a timer ends
  or a pomodoro turns from focus to break (25/5 minutes, a 15-minute break every fourth).
  `eclipse-msg timer [start [MIN]|pause|toggle|reset|stopwatch|pomodoro]`. It ticks once a
  second only while running. Tested in `bar-test.sh`.

- **Side drawer** (`side_drawer = left`, the default; `right`; `off`): push the pointer
  against that screen edge and a slim panel slides out (Hyprland's slide): volume, light, the
  timer's state with quick starts (5 min, a pomodoro, the stopwatch, pause or reset), and lock /
  suspend / restart / off. It goes as soon as the pointer leaves it. eclipsed keeps an invisible
  one-pixel strip along the edge (`eclipse-edge`, under the bar); after Serpantinum's edge
  drawer. Tested in `bar-test.sh` (the pointer at the edge, on it, and away).

- **Desktop cards move with the pointer:** press and drag any of them (now playing,
  calendar, analog clock, usage rings, timer) anywhere on its screen; it is kept there
  (`desk_..._position = X,Y`, logical pixels from the top left; the named positions still work).
  A press that doesn't move is still a click (the timer's buttons, play/pause on the media
  card). Tested with a virtual pointer (`tests/pointerdrag`, wlr-virtual-pointer; the protocol
  file is MIT, its notice inside it).

- **Licence: AGPL-3.0-or-later** (`LICENSE`), so that Serpantinum's code and assets (same
  licence) can be taken over, with its notice kept.

- **The dock is back, Serpantinum's way** (`dock = smart`, the default; `on`, `autohide`,
  `off`; `dock_apps`): its pinned apps along the bottom, 44 px icons, the one under the pointer
  a fifth larger, a dot under each running app and a bar under the focused one; up while the
  workspace is empty, otherwise tucked into the bottom edge until the pointer touches it; above
  a bar that shares its edge. Click: the app's window (again: its next), or start it;
  middle-click: another. Icons from your icon theme (no gdk-pixbuf, as the 0.1 dock had).
  Settings → Appearance. Tested in `bar-test.sh`.

- **Serpantinum's bar faces**, each a setting (Settings → Look, and the Clock section), its sizes
  and motion read from its bar (AGPL-3.0, Copyright (C) 2026 Illia Miroshnichenko; drawn anew
  in C++, no code copied):
  - `bar_workspaces = pills`: a dot per workspace (lighter with windows on it), the current one
    a wide pill in the accent that slides to the next, its leading edge quicker than the
    trailing one (out-quint, 0.3 / 0.4 s). One frame per screen refresh while it moves, none after.
  - `bar_clock = material`: a big hour in the accent, the minutes set lower beside it, then the
    day with the weekday over the month (the date only if `clock_format` shows one; 12-hour
    clocks get a small AM / PM). Redrawn once a minute, as before: no seconds.
  - `bar_media = card`: the album art (a note while there is none), the title over the artist,
    and previous / play-pause / next buttons. The buttons go before the card when the bar is short of room.
  - `bar_pills = on`: Wi-Fi (with the network's name), Bluetooth and volume as pills tinted with
    the accent (Material You's tonal style: readable on any wallpaper), grey while off or muted;
    the battery a pill filling up with its charge in the same tint, red only at 15 % or less;
    Bluetooth saying "Off". The bar's other icons take the accent too (the power button and
    alerts keep their own colours), so the bar is one colour, not blue next to orange.
  - The `focus` widget: the timer, stopwatch or pomodoro on the bar while it runs or is paused
    part-way (click: pause / go on, right-click: reset); redrawn once a second only then.
  Tested in `bar-look-test.sh` (new: screenshots and a virtual pointer, its own D-Bus session).
  Idle with all of them on: 11.3 MB PSS, 0.017 % of a core, 0.92 wake-ups/s; before: 11.4 MB,
  0.017 %, 0.98 (`bench/results/2026-11-28-eclipse-*barfaces-idle.json`; the first minute after a restart reads higher).

- **Settings is a window** (after Serpantinum's settings window, `guide/GuideSidebar.qml`): a
  sidebar of its pages (Look, Bar, Clock, Notifications, Desktop clock, When you're away, On the
  desktop, Sound, Weather, Calendars, Your own widgets, Bar widgets, Appearance, More, Apps, Help
  and more), the page's settings on the right as cards, each its title over what it does, its
  switch on the right. Centred, 1000 x 640 (smaller on a smaller screen; on a very small one the
  plain list as before). The rows and what they do are unchanged: Up / Down still walk every
  row, onto the next page at the end of one; a click on the sidebar goes to that page. Tested in
  `settings-test.sh` (a big headless screen for the sidebar). Opens in 15.5 ms (median of 5,
  `bench/results/2026-11-28-eclipse-settings-window.json`); while open, its surface is larger than the old list's.

- **Rearrange the bar with the pointer**: press on a widget and drag it along the bar (to any of
  the three sides); it dims where it is, a label follows the pointer and a line shows where it
  will go; letting go saves it (`bar_left` / `bar_center` / `bar_right`, or a screen's own list
  if it has one), next to the shown widget it was dropped by, so widgets hidden just then (privacy,
  focus...) keep their places. A click still opens the widget's panel, now on letting go.
  Tested in `bar-test.sh`.
- **The desktop's menu** (after Serpantinum's `popouts/DesktopMenu.qml`): right-click the
  wallpaper for a row of icons (a terminal, a screenshot of an area, night light, reload Eclipse)
  and Wallpaper, Desktop widgets, Theme and Settings (those two opening on their Settings page).
  Right-click a desktop card for the same with **Remove this widget** and Widget settings
  first. (The music card's next track moved from its right-click to its middle-click.) Tested
  in `bar-test.sh` (a virtual pointer's right-click; `pointerdrag` learnt `rclick`).
- **`eclipse-msg media play-pause|next|previous|stop`**: the player the bar shows. The media keys
  use it now (with `playerctl` after it, if eclipsed isn't running): they ran `playerctl` alone,
  which isn't always installed (it went with Serpantinum's packages here, so the keys did nothing).
- **The lock screen dashboard** (`lock_dashboard = on`; Settings → When you're away), translated
  from Serpantinum's `lock/Lock.qml`: typing on the lock screen opens it, a 440 wide middle (your
  picture, the time, the date, the password box) growing out, then two 390 wide wings, with
  Serpantinum's out-back timings (0.18 and 0.22 s). Left: the weather (icon, temperature, feels
  like, place, sky) over memory, disk, battery and how long the computer has been on; right:
  what's playing (art already on disk only: the lock screen fetches nothing; previous / play /
  next work) over the next two days' calendar events (Serpantinum has the notifications there:
  those are eclipsed's, and the lock screen asks nothing of other programs). Escape, or 30 s
  without a key, folds it away. Passwords work as before: `lock-test.sh` passes with it on.
- **Desktop cards snap into line** when dragged (Serpantinum's `WidgetRedactor.qml`): within 12 px,
  a card's left edge, middle or right edge goes to the screen's middle or to another card's edge
  or middle, and the same up and down; pulled further, it lets go. Tested in `bar-test.sh`.
- **The weather on the desktop** (`desk_weather = on`, `desk_weather_position`; Settings → On the
  desktop), after Serpantinum's compact weather face: a 250 x 120 card, the sky's icon in the
  accent, the temperature large, the sky in words under it. Drawn again only when the forecast
  changes; the forecast is fetched while it or the bar's widget shows it.
- **A digital clock face** (`desk_clock_style = digital`; Settings → Desktop clock → Clock face,
  which now steps through line, stacked and digital), after Serpantinum's `ClockFaceDigital.qml`:
  a card, the hour over the minutes (those heavy and in the accent), the date in a pill.
- **`panels-test.sh`** (new): the control centre, Settings, the dashboard, Wi-Fi, Bluetooth and
  the media panel opened on a full-size test screen, checked for what they draw: eclipse-launch
  writes each frame's drawn rows, tiles, cards and parts to the file named by `ECLIPSE_DRAWLOG`
  (unset: nothing). With today's tile bug put back it fails, naming the seven missing tiles.
- **Settings search**: start typing in Settings and a search box at the top of its sidebar
  fills in; the right side lists the matching settings from every page (page names match too),
  each naming its page. Escape ends the search, a click on a page goes there. Space still
  switches the selected row while not searching. Tested in `settings-test.sh`.
- **Notification popups in Serpantinum's style** (`notifications/Notification.qml`): 350 wide,
  12 apart, each a card with a soft shadow; the app's icon in a raised rounded box (a bell
  when it sends none); the title in bold, then "• app" beside it, the message under it (13 and
  12 px); buttons as pills under the text. An urgent one gets a red edge and a red tint (no
  pulsing: it would draw frames all the while it is up). Tested in `notify-test.sh`.

- **Wi-Fi and Bluetooth as Serpantinum's network popup** (`network/NetworkPopup.qml`,
  `NetworkCardLayer.qml`), on screens with room for it (760 x 540; otherwise the list as
  before): Wi-Fi / Bluetooth tabs at the top; the adapter a round core in the middle (its
  state, or the network it is on; a click switches it on or off); each network or device a
  150 x 52 pill card on two rings round it, the connected one filled with the accent; the
  panel's other rows (network settings, look for new devices, pair with a code) as pills along
  the foot. The cards fly out from the core when it opens (half a second), then stay put:
  Serpantinum's keep circling, which would mean frames all the while. Typing a password goes
  back to the list for that. Everything a row did, it still does. Opens in 23.3 ms (median of
  5, `bench/results/2026-11-28-eclipse-wifi-orbit.json`; most of it is asking NetworkManager).

- **The dashboard** (`dashboard = on`; Settings → Clock: the clock opens it, right-click still
  the calendar with its events), translated from Serpantinum's `calendar/CalendarPopup.qml`
  (AGPL-3.0-or-later, Copyright (C) 2026 Illia Miroshnichenko): its sizes (1360 x 510, smaller
  to fit a small screen), layout, colours and intro (each part fading and rising in turn).
  Left, the month (arrows, a dot on days with calendar events); in the middle the clock and
  date inside a dashed orbit carrying the day's weather every three hours, the hour nearest now
  in front and largest, the rest smaller and fainter round the back; right, the day's weather:
  temperature, place, sky, and tiles for wind, humidity, rain and feels-like. Left / Right
  step the month and the weather's day together, Home goes back to today. Left out: its
  ambient glows and giant weather glyph (1-1.5 % opacity) and its endless sway, which would
  draw frames all the while it is open. It is redrawn every 15 s while open (the clock) and
  exists only while open, like every panel. The weather now includes the hourly forecast,
  wind and humidity (one request every 30 minutes, as before; eclipsed doesn't keep the hours).
  Opens in 6.2 ms (median of 5, `bench/results/2026-11-28-eclipse-dashboard.json`; 83 ms before
  optimising: the hour cards are drawn once into small images and scaled, not laid out at eight
  sizes; five text sizes instead of eleven; parts not yet faded in aren't drawn, so the first
  frame is just the panel). eclipsed idle unchanged: 11.3 MB PSS.

- **`eclipse-switch serpantinum`**: Serpantinum (its own package) as a third setup, on **your
  own Hyprland config** (`~/.config/hypr.serpantinum` is `hypr.eclipse` with only the shell, the
  lock and `apps.msg` changed), so every keybind stays yours. `eclipse-serpantinum` passes the
  binds' eclipse-msg requests on (launcher, panels, volume, brightness, screenshots, bar
  auto-hide); what Serpantinum has no match for falls back as without eclipsed (the window
  switcher, the shortcut list, Claude). polkit-gnome stops while Serpantinum, which has its own
  password prompts, runs, and comes back with Eclipse.

### Changed

- **Smaller programs** (the memory pass, 2026-11-28): built with link-time optimisation and with
  unused code dropped (`-ffunction-sections -fdata-sections`, `--gc-sections`), eclipsed also for
  size (`-Os`). Program code: eclipsed 1.6 MB -> 0.54 MB, the launcher 1.59 -> 1.15 MB, the lock
  screen 0.33 MB. A program's file is mapped in 64 KB pieces, so this is memory too. Panels open
  as fast as before and the volume popup too (measured on battery in power-saver mode: launcher
  28.4 -> 28.3 ms, control centre 44.4 -> 42.8 ms, volume popup 13.8 / 12.3 ms; -Os on the
  launcher would have cost ~3.5 ms per opening, so it stays -O2).
- **libjpeg is opened for each picture and closed after it**, like librsvg: linked in, ~0.5 MB of
  it stayed in every process. Only its header is needed to build now.
- eclipsed idle: 11.4 -> 10.3 MB PSS (shared-library and program pages 5.5 -> 4.5 MB), 0.066 % of
  a core, 0.91 wake-ups/s (`bench/results/2026-11-28-build-idle.json`); the standby launcher 7.4 MB.
  All 13 test suites and the unit tests pass on this build.

- The Wi-Fi password line is now the same "type a value" line that Settings uses
  (`Panel::ask_for`); it behaves as before.

### Fixed

- `settings-test.sh` began each step with 40 Ups to reach the top past the row the test pointer
  hovers; Settings has grown past that (failures depended on the test window's size): 90 now.
  Its terminal steps count from the end with `TERMINAL_UP` (they had six Ups typed in).

- `bar-test.sh`: its timer-card click hit the dock (on by default, over the card's foot on a
  tall test window); the dock is off until the dock's own checks.

- The control centre showed only the first tile of each line (Wi-Fi, Stay awake, Screenshot):
  the Settings window's change to skip rows of no height also skipped the 2nd and 3rd tiles of
  a line, which take none of their own. Broken from the Settings window until this fix, the same day.
- The control centre's weather tile and the weather panel said "not fetched yet" / "No weather
  yet" since the weather cache gained the hourly forecast: they compared the cache's label in
  the old format. It is now spelt out in one place, `weather::cache_key()`.

- The music card's disc turned in jumps (once a second) with a player that doesn't say how
  long the song is (seen with Spotify): it only kept animating when it knew the length. It now
  turns smoothly whenever something plays (checked with a stand-in player sending no length:
  the disc moved between 9 of 9 screenshots 60 ms apart, against 1 of 9 before).

- `wallpaper-test.sh` failed its "fit" check since the dock came back (on by default, it covered
  the spot sampled at the bottom): the test turns the dock off.

- The desktop cards (now playing, calendar, analog clock, usage rings) follow a change of look:
  light/dark, theme, accent (a new wallpaper's too), opacity and font. They had kept the
  colours they were first drawn in. Tested in `wallpaper-test.sh`.

- Popups (volume, brightness, notifications) are drawn and handed to the compositor before
  anything else that changed at the same moment: with the island bar the volume popup had
  been waiting for the bar's repaint (15.7 ms; now 10.7 ms, `bench/results/2026-11-27-*`).
- Changing the wallpaper with the accent (or theme) taken from it: Hyprland's colours and the
  apps' palette are now passed on after the crossfade, not in the middle of it; and Hyprland's
  colours (borders, group tabs, background) are set live with `eval` instead of a whole
  config reload, which re-applied everything and showed as a stutter after the switch.

- A bar too wide for its screen no longer runs into itself: after the song title shrinks,
  whole widgets are left out, the least needed first (visualizer, clipboard, stay awake,
  memory, CPU, your own widgets, keyboard layout, brightness, weather, now playing,
  Bluetooth, notifications, tray, then network and volume; on the left, open windows, the
  wallpaper button, search, Claude, the control centre). Battery, power, the clock and the
  workspaces always stay. They come back as soon as there is room.

- The wallpaper picker lists only pictures the shell can read, judged by the file's first
  bytes. An AVIF saved with a `.jpg` name used to show as an empty tile and, when chosen,
  left a plain-colour desktop.
- A fresh parallel build with tests on (`-DECLIPSE_TESTS=ON`, `-j`) could fail:
  `minimize-client` could compile before the xdg-shell header it needs was generated.

## [0.2.0] - 2026-11-15

Measured on 2026-11-15: ThinkPad X13 Gen 3 (i5-1250P, 16 GB), Arch Linux, kernel 7.3.4,
Hyprland 0.57.2, one 1920x1200@60 display at scale 1 (later also a 2560x1440 monitor, where
stated). Several things still need trying by hand at the computer; `eclipse-checklist` walks
through them (see Known Issues in the README).

### Added

- `eclipse-checklist`: the checks only a person at the computer can do (Caps Lock, keyboard
  light, monitor brightness, lock screen buttons and grace period, suspend, Wi-Fi, a Bluetooth
  headset, tray apps, seeking, emoji, a custom widget's click), one at a time; answers saved
  to ~/.local/state/eclipse/checklist-DATE.txt.
- **Show and hide the bar** from a key: SUPER + SHIFT + B, or `eclipse-msg bar
  show|hide|toggle|status`. Hiding removes the bar's surfaces on every screen, so windows get
  the space back and the bar's buffers are freed; it stays hidden through a config reload
  until shown again (a restart shows it). Tested in a nested Hyprland
  (`shell/tests/bar-test.sh`, 14 checks) and on the real two-screen desktop.
- **Leak check.** `shell/tests/soak-test.sh` puts a separate eclipsed through hundreds of
  rounds of notifications, panels, popups, theme changes, reloads and bar hide/show, and
  checks memory and open files (`SOAK_ONLY=` one kind at a time). Open files never grew. PSS
  grew 2.1 MB over 500 mixed rounds, mostly in the first 300; one kind at a time, 200 rounds:
  panels 704 kB, notifications 338, reloads 326, themes 289, bar 8, popups 0. Heap in use
  grows in steps, not steadily (panels, 600 rounds: flat for 200, +1 MB by 500, flat after),
  and an AddressSanitizer run traced what is kept to pango/fontconfig's font caches, none to
  Eclipse's own code. On the real desktop, an hour (65 samples, 21:46-22:50): RSS 26,984 ->
  27,020 kB, 2 threads and 28 files throughout. `eclipse-msg memory` reports the heap.
  Results in `bench/results/2026-11-15-eclipse-soak.txt` and `-live.tsv`.
- **Your own bar widgets:** `custom.NAME.exec` (+ `interval`, `icon`, `click`, `right_click`),
  shown as `custom.NAME` in a bar list: the command's first line is the text, the second the
  tooltip, nothing hides it; `eclipse-msg custom NAME` runs it again. One timer for all.
- **Calendar events** from iCal addresses or .ics files (`calendar.NAME`): repeating events
  (RRULE daily/weekly/monthly/yearly, EXDATE, moved occurrences), time zones including
  Outlook's Windows names, all-day events. Dots on the month and the next events in the
  calendar panel, the next one in the clock's tooltip, a reminder `calendar_remind` (10)
  minutes before, kept in the notification history. `calendar-test` (12 checks) and
  `widgets-test.sh` (8 checks). No real feed tried yet.
- **Emoji in the launcher** (SUPER + ., `eclipse-launch --emoji`, or `:` in the app search):
  1,913 emoji searchable by name and keyword, most used first; Enter copies one. The list is
  Noctalia's (MIT; notice and licence in `shell/third_party/noctalia/`), compiled into the
  launcher (60 KB; `shell/tools/make-emoji.py` regenerates it), so no package or file is
  needed. Replaces the fuzzel script on SUPER + . (still there for other setups).
- **dmenu mode:** `eclipse-launch --dmenu [--prompt TEXT]` shows stdin's lines and prints the
  one chosen (or what was typed, if nothing matches); Escape exits with status 1.
- **System panel** (click CPU or memory on the bar; right-click still opens btop): processor,
  memory, temperature and network, each with the last minute drawn beside it, disks and
  uptime. Sampled once a second only while the panel is open.
- **Seek bar** in the Media panel: drag it or use Left / Right (MPRIS SetPosition); it moves
  while the panel is open (players don't announce their position, so it is asked once a
  second then). `tests/media-player.py` now has a 3:00 track that seeks.
- `shell/tests/launch-test.sh` (6 checks: dmenu pick, Escape and free text; emoji copied to
  the clipboard; the seek bar moving the stand-in player). Launcher open, measured after
  these: median 13.6 ms (6 runs, `--gap 2`; `bench/results/2026-11-15-eclipse-launcher-after-emoji.json`).
- **Lock screen:** shows the keyboard layout, what's playing and the weather (`lock_info`);
  Tab or the eye shows the password as typed (hidden again after each try; the drawing copy
  is wiped at once); shut down and restart buttons that need a second click within 4 s
  (test builds only print what they would run); and a grace period after automatic idle
  locks (`lock_grace`, 5 s; `eclipse-lock --grace N`): a key or click in that time unlocks
  without the password. Only idle locks get it, never SUPER + L, loginctl or
  lock-before-sleep, and it is timed on the boot clock so it can't outlast a suspend.
  `lock-test.sh` gained 6 checks (grace in time and too late, with the build that rejects
  every password; unlocking with the password shown). Clicking the eye and the session
  buttons is untested: there is no pointer in the nested test.
- **Notification rules:** `notify_position` (any corner, or top/bottom centre) and
  `notify_app.NAME` = `silent` (history only), `ignore` (dropped) or a time in ms; critical
  ones still show unless ignored. Ctrl+Enter on a notification in the panel silences its
  app; a "Silenced apps" list there turns them back on. `shell/tests/notify-test.sh`
  (10 checks, in its own D-Bus session).
- **Caps Lock indicator** (`lock_keys` widget, only while it is on; a popup when it
  changes) and **keyboard light** in the brightness panel (logind, so no root). Hyprland
  announces no Caps Lock change, so its Caps Lock key runs `eclipse-msg lock-keys` (binds.lua,
  non-consuming) and the shell asks Hyprland. 3 more checks in `bar-test.sh`; `typekeys`
  now sends modifier state and knows `capslock`, `tab` and `pause`. The keyboard light was
  set through logind at its current level only; Caps Lock on the real keyboard is untested.
- Committed for the first time since 0.1.0 (branch `wip/0.2.0`).
- **Recording indicator** (`privacy` widget, now in the default bar): red icons while an
  app uses the microphone, a camera or shares the screen, with the app's name in the
  tooltip; nothing at all otherwise. Microphones, cameras and screen casts are PipeWire
  nodes watched for running/stopped (recordings of the speakers, such as cava's, don't
  count); cameras an app opens itself are noticed by inotify on /dev/video*, and only then
  is /proc looked through for who holds one. `eclipse-msg privacy`.
  `shell/tests/privacy-test.sh` (7 checks: pw-record on the microphone, a speaker recording,
  a process holding /dev/video0).
- **Weather** (`weather` widget and a `--weather` panel): now and six days from Open-Meteo
  (no account), fetched by curl in the background every 30 minutes while the widget is on
  the bar. `weather_location` (a town, looked up once, or latitude,longitude) and
  `weather_units`; `eclipse-msg weather [refresh]`. `shell/tests/weather-test.sh` (7 checks,
  needs the internet).
- **External monitors' brightness** in the brightness panel, through ddcutil (DDC/CI). The
  level found last time shows at once and is refreshed in the background (each DDC
  question takes ~0.2 s); changes are queued so the last one wins. Checked on an iiyama
  PL2793QA over HDMI: found, read, and written at its current level (not changed on screen).
- **A bar per screen:** `bar_left.SCREEN`, `bar_center.SCREEN`, `bar_right.SCREEN` give one
  screen widgets of its own; `bar.SCREEN = off` leaves it without a bar. Two more checks in
  `bar-test.sh`.
- Idle after these: eclipsed 10.0 MB PSS, 0.08 % of one core, 1.0 wake-ups/s over 60 s on two
  screens with `privacy` on the bar (`bench/results/2026-11-15-eclipse-idle-privacy-weather.json`;
  no same-session "before" on two screens, so this is not a comparison).
- **Files, folders and web addresses in the launcher.** Type a path (`/etc/fs`, `~/Down`)
  for the matching files and folders, or an address (`archlinux.org/news`, `https://...`,
  `mailto:`); each row says which app will open it and shows its icon. The app is the one
  xdg-open would choose (`mimeapps.list`, then `mimeinfo.cache`; types from shared-mime-info),
  worked out in-process because `xdg-mime query default` takes ~80 ms a time. Enter on a
  folder goes into it; Ctrl+Enter opens it. `shell/tests/open-test.sh` (25 checks) compares
  the choices with `xdg-mime` on this machine; checked on screen in a nested Hyprland.
  `typekeys` (test helper) can now type `/`, `.` and `-`.
- **Battery health and device batteries** in the battery panel: how much of its original
  capacity the laptop's battery still holds, in Wh, and its charge cycles (UPower), and a
  "Devices" section with the battery of each mouse, keyboard, headset or other device UPower
  knows. The Bluetooth panel shows a connected device's battery (BlueZ `Battery1`). Opening
  the battery panel takes about 1-2 ms longer for the extra UPower calls: median 12.3 and
  13.8 ms before, 14.4 and 14.4 ms after, two interleaved rounds of six
  (`bench/results/2026-11-15-eclipse-panel-battery-health-*.json`). The health row was
  checked on this machine (80 %, 43.8 of 54.7 Wh, 507 cycles, the same as `upower -i`); the
  device rows and Bluetooth battery are untested, as nothing with a battery was connected.
- **Music visualizer** (cava): bars that move with the music on the bar (the `visualizer`
  widget, next to what's playing) and faintly across the desktop now-playing card. cava is
  started only while something plays and stopped as soon as nothing does. Each frame repaints
  just the widget's patch of the bar, and only frames the screen will show are drawn: a card
  under a window draws nothing. Measured while playing: eclipsed ~5-6% of one core, cava ~2%
  and 9 MB; nothing at all while nothing plays.
- **Alt+Tab window switcher**: your windows, most recently used first, with their icons. Hold
  Alt and press Tab to move, let go to switch; a quick Alt+Tab goes straight back to the last
  window. Shift goes backwards.
- **Screenshots, built in**: `eclipse-msg screenshot area|screen|window|annotate` (Print,
  Shift+Print, Alt+Print, SUPER+Shift+S). The picture is copied, saved, and shown in a popup
  with "Draw on it" and "Open folder"; clicking the popup opens it. Taken 5x faster than
  before (grim compression level 1: 0.4 s instead of 2.0 s on a 1440p screen).
- **Keyboard layout on the bar** (the `keyboard` widget): the layout in use, live; click for
  the next one when there are several.
- **Popups for switches**: turning Do Not Disturb, Wi-Fi, Bluetooth or stay-awake on or off
  shows it on screen, however it was switched (the bar, a panel, a key, another program).
- **More in Settings**: bar and panel opacity, text size, app icon theme, colouring other
  apps, how long notification popups stay, keeping notification history, how many
  workspaces are always shown, keeping the launcher ready, and the desktop cards below.
- **Desktop cards**: what's playing (album art, title, artist; click to play or pause,
  right-click for the next track; only while something plays; `desk_media`, on by default)
  and this month's calendar (`desk_calendar`, off by default), each in any of nine places.
- **Media panel with album art and every player.** Each player that is open (Spotify, a
  browser, mpv with its MPRIS plugin...) gets a row with its album art, title, artist and
  state; Enter or a click plays or pauses it, and the one playing gets Next / Previous.
  Art given as a web address (Spotify's) is downloaded once into `~/.cache/eclipse/art`.
- **Tooltips on every bar widget**: the full date on the clock, time left on the battery,
  the network and signal on Wi-Fi, the level and shortcuts on volume and brightness, memory
  in GB, the whole window title, what right-click does, and so on.
- **Pairing Bluetooth devices from the panel.** "Look for new devices" lists what is nearby
  while the panel is open (named devices only, strongest signal first; 21 of 23 found in a
  test were nameless phones and TVs). Clicking one pairs it, trusts it so it reconnects by
  itself, and connects; eclipsed does this, so it finishes after the panel closes, and says
  how it went. Devices that need a code typed or confirmed (some keyboards) are pointed at
  Bluetooth Manager or bluetoothctl.
- **Volume per app.** The Sound panel has an "Apps" section: a slider for each app that is
  playing (Spotify, Firefox, Discord...), straight from PipeWire, appearing and disappearing
  as apps start and stop. PipeWire remembers each app's level, as it does for pavucontrol.
- **Crash recovery.** Hyprland now starts `eclipse-shell`, which runs eclipsed and starts it
  again within about a second if it crashes; the new one says so in a notification. What
  eclipsed printed is kept in `~/.local/state/eclipse/eclipsed.log` (and `.log.old` for the
  run before). It stops when eclipsed quits on purpose or the session ends, and gives up
  (with a critical notification) after more than five crashes in a minute.
- **Wallpaper picker with thumbnails**: a grid of the pictures themselves, made in the
  background the first time and cached in `~/.cache/eclipse/thumbs` (164 KB for 14
  wallpapers), with the ones in use ticked. Arrow keys move around the grid.
- **A different wallpaper on each screen.** In the picker, Enter sets a picture on every
  screen and Ctrl+Enter on just the screen it was opened on; in eclipse.conf,
  `wallpaper.HDMI-A-1 = ...` (the screen's name from `hyprctl monitors`).
- **Launcher: calculator.** A sum (`12*7+3`, `sqrt(2)`, `2^10`, `3x4`, `sin(pi/2)`, `17 % 5`)
  shows its answer as the top result; Enter copies it. Written for Eclipse rather than
  linking libqalculate (Noctalia's choice), which would have added memory to the standby
  launcher for unit and currency conversions.
- **Launcher: open windows.** Typing finds open windows by title or app; Enter switches to
  one, bringing it back first if it was minimised.
- **Launcher: app actions and categories.** An app's extra actions are searchable ("private"
  finds Firefox's New Private Window), and so are categories ("games", "dev").
- **Notifications show pictures and action buttons.** The app's icon (by name, from the
  icon theme, or from its desktop entry) or the picture it sends (a file, or raw pixels as
  chat apps send a contact's photo) appears on the left, cropped to a rounded square.
  Actions an app offers ("Reply", "Decline", up to three) are buttons along the bottom.
  `eclipse-msg notifications invoke [ACTION]` runs the newest popup's default action, or the
  named one, from a keybind.
- **Notification history is kept across restarts**, in `~/.local/state/eclipse/notifications`
  (readable only by you). `notify_history = off` keeps it only until you log out.
- **Tooltips** on the bar: resting the pointer on a taskbar icon, a tray icon or the
  stay-awake button shows its name (the window's title, the app's name) after half a
  second; moving along the bar then updates it at once.
- **Bar position and style**: `bar_position = top | bottom` and
  `bar_style = floating | full` (edge to edge, square corners), with switches in Settings.
  Panels open from the bar's edge; the desktop clock and tooltips keep clear of it.
- **Taskbar** (the `taskbar` bar widget): icons of the open windows on each monitor, the
  focused one underlined. Click to switch to a window, middle-click to close it, and
  right-click to minimise it: the window is hidden on a workspace of its own and brought
  back to where you are by clicking it again (shown faded meanwhile). This is the only
  minimise on Hyprland, which ignores apps' own minimise buttons.
- **Stay-awake button** (the `awake` widget): a coffee cup that switches
  `eclipse-msg awake` on and off, filled while it is on.
- **System tray** (the `tray` bar widget). eclipsed is the StatusNotifierWatcher apps
  register with and the host that shows them: icons by theme name, from the app's own
  folder, or from raw pixels; click to activate, middle-click for the secondary action,
  scroll, and right-click for the app's menu (`com.canonical.dbusmenu`), which opens as a
  panel with submenus, toggles and disabled entries. It only runs while the widget is on
  the bar.
- **Themes.** `theme` = catppuccin, tokyo-night, gruvbox, nord, dracula or wallpaper (a
  whole palette built around the wallpaper's own colour); `theme_mode` = dark or light;
  `accent` = theme, wallpaper or `#rrggbb`; `opacity`; `font`, `font_size`. Applied at once
  in every program. Settings has Theme, Light mode and accent switches;
  `eclipse-msg theme NAME` and `eclipse-msg theme-mode toggle` for keybinds.
- **The theme reaches the rest of the desktop** (`theme_desktop`, on by default).
  eclipsed writes the palette to `~/.config/eclipse/theme/`: `colors.lua`, which the
  Hyprland config now reads for borders, groups and background (Hyprland is asked to
  reload only when it changed), and `foot.ini`, a terminal colour scheme for `foot.ini` to
  include. Light or dark mode also sets the system `color-scheme` preference that GTK,
  libadwaita and Qt apps follow.
- `eclipse-msg brightness up|down|set|get`.
- Battery panel shows the power draw in watts.
- **Lock screen** (`eclipse-lock`). The compositor holds the lock through
  `ext-session-lock-v1`, so nothing is reachable until it is released, and a lock screen
  that crashes or is killed leaves the session locked. Passwords are checked by PAM (the
  `login` stack, or `/etc/pam.d/eclipse-lock` when the installer has added it) on a worker
  thread. Shows the time, the date, a blurred copy of the wallpaper, a Caps Lock warning
  and PAM's own messages. `eclipse-lock --check` tests your password in a terminal without
  locking anything. A second lock screen refuses to start.
- **Locking when idle and before sleep, inside eclipsed.** The compositor reports idleness
  (`ext-idle-notify-v1`), so nothing is timed or polled and anything that keeps the screen
  awake (a video) is respected. Steps: lock (`idle_lock`, 5 min), screen off
  (`idle_screen_off`, 5.5 min), suspend (`idle_suspend`, off by default). Before any suspend
  eclipsed holds a logind delay inhibitor, locks, and lets go when the compositor confirms
  the lock. `loginctl lock-session` locks too. `eclipse-msg awake on` holds it all off.
  Settings has a "When you're away" section.
- Automatic locking arms itself only after the lock screen has accepted your real password
  once (`eclipse-lock`, or `eclipse-lock --check`). Until then eclipsed says so in a
  notification instead of locking.
- **Clock on the wallpaper.** Large time and optional date on the layer between the
  wallpaper and the windows. Position, font, size, formats and colour are settings
  (`desk_clock_*`), with switches in Settings. With `desk_clock_color = auto` the colour is
  read from the part of the wallpaper under the clock.
- **App icons in the launcher**, found the freedesktop way (your icon theme, the themes it
  inherits, hicolor, pixmaps), with a glyph for apps that have none. Each icon is drawn
  once and kept in `~/.cache/eclipse/icons`.
- **`eclipse-msg`** and a control socket (`$XDG_RUNTIME_DIR/eclipse.sock`): volume,
  microphone, popups, Do Not Disturb, notifications, launcher, lock, refresh, reload.
- **Standby launcher**: eclipsed keeps one launcher process pre-loaded so the launcher and
  panels open immediately (`launcher_standby = off` to give the memory back).
- Sound panel: choose the microphone as well as the output.
- `bench/bench.py`: idle memory/CPU/wake-ups, start-up time and command-to-surface latency,
  the same way for any shell.
- Tests for the lock screen, idle locking and tray menus (`shell/tests`,
  `cmake -DECLIPSE_TESTS=ON`), run in a throwaway nested Hyprland, plus the calculator: 71 checks. The idle test is
  sensitive to someone using the machine while it runs (it counts as activity).
- Settings: `theme`, `theme_mode`, `accent`, `opacity`, `font`, `font_size`, `idle_lock`, `idle_screen_off`, `idle_suspend`, `idle_suspend_command`,
  `lock_before_sleep`, `icon_theme`, `volume_step`, `launcher_standby`, `desk_clock`,
  `desk_clock_position`, `desk_clock_font`, `desk_clock_size`, `desk_clock_format`,
  `desk_clock_date`, `desk_clock_color`.

### Changed

- **The Wi-Fi, Bluetooth, battery and brightness panels no longer run helper programs.**
  NetworkManager, BlueZ, UPower, power-profiles-daemon and logind are asked directly over
  D-Bus (`nmcli`, `bluetoothctl`, `busctl` and `brightnessctl` are gone from them). A Wi-Fi
  password travels in the D-Bus message; it used to be put on `nmcli`'s command line.
  Joining a network and connecting a Bluetooth device are started by eclipsed, which
  reports the outcome in a notification.
- **Brightness is changed by eclipsed through logind.** Brightness keys run
  `eclipse-msg brightness up|down` (falling back to `brightnessctl`). Percentages are on
  the same perceptual curve everywhere: keys, bar, popup and slider.
- **Battery comes from UPower**, by signal. eclipsed used to read the kernel's battery
  files every 10 s on its only thread; the first read after their cache expires takes
  17.5 ms on this machine.
- Colours are no longer compiled in: every program reads them from the theme.
- A submenu or changed list keeps a sensible row highlighted.
- **Volume is handled inside eclipsed, through PipeWire directly.** Volume keys run
  `eclipse-msg volume up|down|mute` (falling back to `wpctl` if eclipsed isn't running);
  the Sound panel talks to PipeWire itself. No `wpctl`, `pactl` or `pkill` on any volume path.
- eclipsed no longer polls for volume, media, Bluetooth or the network name: PipeWire and
  D-Bus signals report changes. Clocks wake on the minute (or the second, if a format shows
  seconds) instead of every second. Only CPU and memory are sampled, every 2 s, and only
  while one of them is on the bar.
- Images are decoded with libjpeg-turbo, libwebp and cairo's PNG reader instead of
  gdk-pixbuf. Wallpapers can be PNG, JPEG or WebP.
- The wallpaper's and the desktop clock's pixel buffers are released as soon as the
  compositor has copied them.
- The launcher is two surfaces: a full-screen backdrop that is a single stretched pixel,
  and the panel itself. It used to draw a full-screen buffer for every frame.
- The Hyprland config locks with `eclipse-lock` and no longer starts hypridle; the
  installer no longer installs it. `eclipse-switch eclipse --now` stops a running hypridle.
- `eclipse-launch` talks to eclipsed over the socket (it used `pkill -SIGNAL`).
- Only one eclipsed runs per session; a second one says so and exits.

### Removed

- **The dock**: its code, its settings (`dock`, `dock_apps`), the Settings entries, the dock
  app picker and its window rule. Old `dock` lines in `eclipse.conf` are ignored. The
  unfinished "smart hide" work that was uncommitted is kept as git stash entry `stash@{0}`.
- gdk-pixbuf as a dependency. hyprlock, hypridle and libpulse are no longer installed by the
  installer.

### Fixed

- Switching to a window from the launcher's search didn't stick: Hyprland gives focus back
  to the previous window when an exclusive panel closes. Window switches now happen after
  the panel has gone.
- Claude from the launcher. Typing "claude" only offered "Ask Claude", which started Claude
  Code in the home folder with "claude" as its prompt; Claude Code then asked whether to
  trust the home folder with "No, exit" selected, so Enter closed it. Typing "cla" or more
  of its name now offers "Claude" first (no prompt), a bare `?` opens it instead of doing
  nothing, and it starts in `claude_folder` (default `~/Projects`, or home if there is none).
  SUPER + A and the bar button go the same way (`eclipse-msg claude`).
- Volume lag. A key press used to run `wpctl`, then `pkill` (which reads all of `/proc`:
  34 ms here), then a blocking `wpctl get-volume` (17 ms) on eclipsed's only thread. The
  panel slider did `wpctl` plus `pkill` for every step of a drag.
- Volume changed elsewhere (another mixer, a headset's buttons) took up to 10 s to show.
- `eclipse-switch eclipse --now` refused to run without hyprlock installed.

### Performance

| | 0.1.0 | Unreleased | Noctalia 5.4.1 |
| --- | --- | --- | --- |
| Idle memory, PSS (eclipsed) | 16.5 MB | 10.9 MB | 102.6 MB |
| Idle memory, PSS (with the standby launcher) | – | 18.1 MB | 102.6 MB |
| Idle memory, RSS (eclipsed) | 39.7 MB | 27.6 MB | 149.8 MB |
| Threads | 8 | 2 | 34 |
| Idle CPU, share of one core | 0.18 % | 0.05 % | 0.52 % |
| Wake-ups per second, idle | 8.8 | 0.8 | 11.3 |
| Volume key to popup, median | 72.5 ms | 11.1 ms | 57.5 ms |
| Brightness key to popup, median | not measured | 10.6 ms | not measured |
| Launcher key to launcher on screen, median | 63.1 ms | 16.7 ms | 55.9 ms |
| Sound panel, click to on screen, median | 67.2 ms | 18.3 ms | not measured |
| Wi-Fi panel, median | 52.1 ms | 29.5 ms | not measured |
| Bluetooth panel, median | 28.5 ms | 14.4 ms | not measured |
| Battery panel, median | 60.0 ms | 18.1 ms | not measured |
| Brightness panel, median | 20.5 ms | 10.9 ms | not measured |
| Start to first surface | not measured | 136 ms | 843 ms |

The four panel "before" figures were taken with the standby launcher already in place, so
they isolate the gain from dropping the helper programs. Without the standby launcher the
launcher opens in 58.8 ms. An `eclipse-msg` round trip takes 1.6 ms; `noctalia msg` took
38 ms. The idle figures include the tray, the session code and themes.

### Known Issues

- Not yet tried by hand, because they need a mouse, a held key or a sound: hovering for the
  tooltips, holding Alt while pressing Tab in the switcher, choosing an area for a screenshot,
  clicking the action buttons on a notification. The code behind each was tested.
- Screen recording needs a recorder that isn't installed: `sudo pacman -S wf-recorder`.
- The visualizer costs about 5-6 % of one core while music plays (nothing otherwise).
- The idle-lock test fails if someone uses the machine while it runs.
- Clicking an app's own minimise button in Electron apps (VS Code, Obsidian, Discord...)
  leaves the window looking frozen; use right-click on the taskbar to minimise instead. Hyprland 0.57 has no minimise and ignores the request completely (no
  event, no reply; checked with `shell/tests/minimize-client`), so the app waits for a
  restore that never comes. Eclipse can't see the request to act on it.
- Automatic locking stays off until the lock screen has accepted your password once
  (SUPER + L and unlock, or `eclipse-lock --check`). Unlocking with a real password is the
  one lock-screen path no automated test covers.
- Locking before suspend has been tested up to the point of holding logind's inhibitor;
  the suspend itself has not been exercised.
- Not exercised, because it would have cut the connection used for development: switching
  Wi-Fi off and on, and joining a network. A successful Bluetooth connection is untested
  too (the paired headset was off).
- The tray has only been tested with a stand-in app; clicking icons on the bar is not
  covered by the tests. No tooltips.
- The terminal only takes the theme once `~/.config/foot/foot.ini` includes the generated
  file (the installer doesn't add that line yet), and already-open terminals keep their
  colours. GTK and Qt apps only follow dark/light, not the palette. Nord's and Dracula's
  light variants are derived.
- The screen turns off after 5.5 idle minutes even when automatic locking isn't armed yet.
- `/etc/pam.d/eclipse-lock` is only created by the installer's package step (it needs
  sudo). Without it the `login` service is used, which behaves the same.
- JPEG wallpapers ignore EXIF rotation. GIF, AVIF, JXL and SVG wallpapers are not supported.
- `dots/hypr/hyprlock.conf` and `dots/hypr/hypridle.conf` are no longer used and are still in
  the repository.
- No taskbar, per-app volume, calendar events or weather yet; see `docs/PARITY.md`.

## [0.1.0] - 2026-11-15

The state of the repository at commit `4144566`, before this changelog existed.

### Added

- `eclipsed`: bar with configurable widgets (workspaces, window title, clock, media,
  notifications, clipboard, network, Bluetooth, volume, brightness, battery, CPU, memory,
  power), wallpaper, notification popups and history, volume and brightness popup.
- `eclipse-launch`: app launcher with usage ranking and "ask Claude", and panels for power,
  wallpaper, notifications, Wi-Fi, Bluetooth, sound, brightness and night light, battery
  and power profiles, media, calendar, clipboard, settings and keyboard shortcuts.
- A dock with pinned apps.
- `eclipse.conf` with live reload; Settings panel.
- Hyprland configuration in Lua, the installer and `eclipse-switch`.
