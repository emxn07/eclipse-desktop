# Eclipse

> "Eclipse" is a working name. The permanent name hasn't been chosen.

A desktop shell for Hyprland on **Arch Linux and NixOS**, written in C++20 directly on Wayland: a bar (across
the top or down a side), a launcher, a dashboard, panels with dials and live cards,
notifications, desktop widgets you can drag and resize, a dock, animated wallpaper changes and
a lock screen. No Qt, GTK or Electron, and nothing running at rest (measurements under
[Performance](#performance)).

[![Eclipse in action: fastfetch, btop and cava in foot, the dashboard, asking Claude from the launcher, and the colours following the wallpaper](docs/showcase.webp)](docs/showcase.mp4)

**[Watch the two-minute showcase (with sound)](docs/showcase.mp4)**: terminals tiling in, the bar's panels,
asking Claude from the launcher while it works the desktop, and the colours following the wallpaper.
Recorded on NixOS, on the author's own setup.

![The desktop: the bar, the weather, battery, music, clock and usage widgets, and the dock](docs/screenshots/desktop.jpg)

## Vision

A complete replacement for [Noctalia v5](https://github.com/noctalia-dev/noctalia) that
does what Noctalia does while using less memory, less CPU and less time. Noctalia sets the
feature list; Eclipse shares none of its code. Performance claims in this file are
measurements, taken with a script in this repository that anyone can run.

Where it stands today (ThinkPad X13 Gen 3, one 1920x1200 display, details [below](#performance)):

| | Eclipse | Noctalia 5.4.1 |
| --- | --- | --- |
| Idle memory (PSS) | 18.1 MB | 102.6 MB |
| Volume key to popup | 11.1 ms | 57.5 ms |
| Launcher key to launcher on screen | 16.7 ms | 55.9 ms |
| Start to first surface | 136 ms | 843 ms |

Noctalia does far more than Eclipse does yet: of 148 capabilities listed in
[docs/PARITY.md](docs/PARITY.md), Eclipse has 90, has part of 38, and lacks 15. The numbers
above compare the two shells as they are, not like for like.

## Features

**Completed**

- **Bar** on every monitor: workspaces, taskbar (with minimise), window title, music
  visualizer, keyboard layout, clock, now playing, system tray,
  notifications, clipboard, Wi-Fi, Bluetooth, volume, brightness, battery, CPU, memory,
  stay-awake button, power, with tooltips. At the top or bottom, floating or full width;
  SUPER + SHIFT + B (`eclipse-msg bar toggle`) hides it and gives its space to windows.
  Each screen can have widgets of its own, or no bar.
- **Settings window** (SUPER + K, after Serpantinum's): a sidebar of pages, each setting a card.
- **Drag bar widgets** to rearrange them, across all three sides; **right-click the desktop** (or a
  desktop widget, to remove it) for Serpantinum's desktop menu.
- **Serpantinum's bar faces** (each a setting, Settings → Bar): workspaces as pills (the
  current one a wide pill that slides along, stretching on the way), the material clock (a
  big hour, the minutes lower beside it, the day and month), the media card (album art,
  title over artist, previous / play / next), Wi-Fi, volume and battery as filled pills, and
  `focus`: the timer or pomodoro on the bar while it runs.
- **Dashboard** (Serpantinum's, `dashboard = on`): the clock opens the month, the clock with
  the day's weather orbiting it, and the day's weather with wind, humidity, rain and feels-like.
- **Recording indicator** (`privacy` widget): red icons while an app uses the microphone, a
  camera or shares the screen, saying which app; nothing at all otherwise.
- **Weather** (`weather` widget) from Open-Meteo, with a six-day forecast panel.
- **Your own bar widgets**: `custom.NAME.exec` (a command whose output the bar shows), with
  an interval, click actions, and `eclipse-msg custom NAME` to update one from a script.
- **Calendar events** from iCal addresses or files (a timetable, Google or Outlook): marked on
  the month, the coming days listed, the next one in the clock's tooltip, reminders.
- **Caps Lock** on the bar (`lock_keys`, only while it is on) and a popup when it changes.
  Choose and order widgets in the config; every widget is clickable.
- **System tray**: icons of background apps (StatusNotifierItem). Click for the app,
  right-click for its menu, which opens as a panel in the shell's own style.
- **Launcher**: apps, their extra actions (New Private Window...), open windows, app
  categories, a calculator, emoji (SUPER + . or `:fire`), and files, folders and web addresses (type `/`, `~` or an
  address; each opens in the app set for its type, and the row says which), all from one search box; ranking by use, icons from your icon
  theme, keyboard navigation, `?` to ask Claude.
- **The agent**: `? make the bar islands`, `? turn the volume down`, `? why is my fan loud` in
  the launcher, or ✦ on the bar. Claude Code does it with this desktop's own tools (`eclipse-msg`
  for Eclipse itself and its settings, hyprctl, wpctl, nmcli, bluetoothctl...) and the answer
  appears in the **Claude panel** as it is written, where you can ask a follow-up; it also comes
  as a notification with "Continue in Claude Code". SUPER + SHIFT + A asks about the text you
  selected, SUPER + CTRL + A about an area of the screen you draw; the focused window's name is
  always included. Quick asks can only run those tools (Claude Code's `dontAsk` mode with a fixed
  list) and never reach the web; anything more it wants to do (edit a file, install an app, a
  rebuild) is shown to you with an Allow button first. It remembers what you tell it
  (`~/.config/eclipse/agent-memory.md`, yours to edit). When Claude's usage limit is reached,
  Codex (OpenAI, `codex login`) answers until it resets, then Gemini (Antigravity CLI, `agy`), then a local model (Ollama, `agent_local_model`),
  with the same everyday commands; the panel says who answered. "Who answers" in the panel and
  in Settings (`agent_provider`) picks one for good, and SUPER + A opens the same one. To notice the
  limit in a Claude Code window too, add a `StopFailure` hook (matcher `rate_limit`) that runs
  `eclipse-agent limit-check` to `~/.claude/settings.json`. ✦ turns yellow while it works. `agent_digest = on` (off by
  default) sums up the notifications that came in while the screen was locked, `agent_briefing`
  delivers a daily briefing (weather, today's calendar, system check) on unlock or at a set time,
  and `eclipse-agent routine` schedules recurring prompts (`~/.config/eclipse/agent-routines`).
  `eclipse-agent workspace` saves, opens and gathers task workspaces, and `eclipse-agent doc`
  reads PDF, DOCX, ODT and text files. "Claude" is also an
  app (`eclipse-agent`), so it can sit in the dock. Asks run in your home folder, and "Continue"
  resumes that very conversation. Needs Claude Code and jq; costs nothing until you ask
  (`bin/eclipse-agent`).
- **Control centre** (the `control` widget, or "Control centre" in the launcher): your name,
  the date and uptime; tiles for Wi-Fi, Bluetooth, Do Not Disturb, night light, stay awake,
  power mode, dark mode, a screenshot and Settings (Enter or a click switches or acts,
  Ctrl + Enter opens that subject's panel); the weather, processor and memory at a glance;
  volume and brightness; what's playing; lock, suspend, restart and shut down.
- **Panels**: Wi-Fi, Bluetooth, sound (volume, microphone, each app's volume, output and
  input devices),
  brightness (laptop, external monitors through DDC/CI, keyboard light) and night light, system
  (processor, memory, temperature and network with live graphs), battery (with its health and charge cycles, and the batteries
  of mice, keyboards and headsets) and power profiles, media (every player, with album
  art and a seek bar), calendar, clipboard
  history, notifications, power menu, wallpaper picker, settings, keyboard shortcuts.
  Wi-Fi, Bluetooth, sound, brightness, battery and power profiles talk to their services
  directly (NetworkManager, BlueZ, PipeWire, logind, UPower, power-profiles-daemon).
- **Themes**: Catppuccin, Tokyo Night, Gruvbox, Nord, Dracula, or a palette built from the
  wallpaper; dark and light; accent from the theme, the wallpaper or any colour; opacity;
  font. Changing one applies at once in the shell, Hyprland's borders and new terminals,
  and light/dark is passed on to GTK, libadwaita and Qt apps; with `theme_apps = on` they take
  the whole palette (libadwaita, GTK 3 and Qt apps; settings backed up, undone exactly).
- **Notifications**: popups with the app's icon or picture and action buttons, history that
  survives a restart, Do Not Disturb; choose the corner, and silence or ignore single apps.
- **Volume and brightness** keys and popups, handled inside the shell, and popups when Wi-Fi,
  Bluetooth, Do Not Disturb or stay-awake is switched.
- **Wallpaper** (PNG, JPEG, WebP), drawn by the shell, one per screen if you like, filling the
  screen, fitted, centred or tiled; a picker
  with thumbnails.
- **Crash recovery**: if the shell ever crashes it is back a second later, and says so.
- **Clock on the wallpaper**, coloured to suit the wallpaper under it, on one line or the hours
  over the minutes; a now-playing card, a month calendar, an analog clock with a wavy edge and
  processor/memory/disk rings can sit on the desktop too.
- **Lock screen** held by the compositor (`ext-session-lock-v1`), authenticated by PAM: shows
  the keyboard layout, what's playing and the weather; Tab shows the password; shut down and
  restart buttons (two clicks); after an automatic lock, a key in the first 5 s unlocks.
- **Locking when idle and before sleep**, screen off and optional suspend, with a
  "stay awake" switch (`eclipse-msg awake on`).
- **Alt+Tab window switcher** with app icons, most recent first.
- **Screenshots**: area, screen, window or annotated; copied, saved, and shown with buttons.
- **`eclipse-msg`**: control from keybinds and scripts; `eclipse-launch --dmenu` gives scripts
  a menu in the shell's own style (`printf 'a\nb' | eclipse-launch --dmenu`).
- Settings file with live reload; `eclipse-switch` to move between this and another
  Hyprland setup.

**In progress**

- Enterprise Wi-Fi logins (eduroam...) and Bluetooth devices that need a pairing code are
  still handed to nmtui and blueman / bluetoothctl.

**Planned** (the full list is [docs/PARITY.md](docs/PARITY.md))

- Calendar events, weather.
- Bar position and appearance options, more desktop widgets, hooks.

**Experimental**

- The standby launcher (`launcher_standby`): one pre-loaded launcher process waits so the
  launcher opens in 17 ms instead of 59. On by default; costs 7 MB.

**Not planned:** compositors other than Hyprland, plugins.

## Screenshots

The current look, as installed (0.4.0, taken on a test screen with made-up weather and a
stand-in music player):

| | |
| --- | --- |
| ![Dashboard](docs/screenshots/dashboard.jpg) The dashboard: calendar, the day's weather round the clock | ![Side bar](docs/screenshots/side-bar.jpg) The side bar (`bar_position = left`), the weather panel beside it |
| ![Sound](docs/screenshots/sound-panel.jpg) Sound: drag round the dial, its middle mutes | ![Battery](docs/screenshots/battery-panel.jpg) Battery: charge, time left, health, power modes |
| ![System](docs/screenshots/system-panel.jpg) System: live rings and the last minute | ![Weather](docs/screenshots/weather-panel.jpg) Weather: now, the next hours, the week |
| ![Settings](docs/screenshots/settings.jpg) Settings, with search | ![Notifications](docs/screenshots/notifications.jpg) Notifications, each with the time it has left |

From earlier versions (2026-11-15), still current in what they show:

![The same bar in nine themes](docs/screenshots/themes.jpg)
Catppuccin dark and light, Tokyo Night, Gruvbox dark and light, Nord, Dracula, and the
palette built from this wallpaper, dark and light.

| | |
| --- | --- |
| ![Launcher](docs/screenshots/launcher.jpg) Launcher with app icons | ![Wallpaper picker](docs/screenshots/wallpaper-picker.jpg) Wallpaper picker |
| ![Media panel](docs/screenshots/media-panel.jpg) Media panel: two players with album art (stand-in test players) | ![Popups](docs/screenshots/popups.jpg) Popups when switches change |
| ![Screenshot popup](docs/screenshots/screenshot-popup.jpg) After a screenshot | ![Calendar with events](docs/screenshots/calendar-events.jpg) Calendar with events from an iCal feed (a test feed) |

## Technology

| | |
| --- | --- |
| Language | C++20 (`eclipse-msg` is C11, so it needs only libc) |
| Build | CMake |
| Display | Wayland: `wlr-layer-shell`, `ext-session-lock-v1`, `wp_viewporter`, `wp_single_pixel_buffer`, `cursor-shape` |
| Drawing | cairo into shared-memory buffers; pango for text |
| Images | libjpeg-turbo, libwebp, cairo's PNG reader; librsvg loaded on demand for SVG icons |
| Audio | libpipewire |
| D-Bus | sd-bus (libsystemd): notifications, MPRIS, BlueZ, NetworkManager, UPower, power-profiles-daemon, logind, the tray |
| Authentication | PAM |
| Compositor | Hyprland's sockets, for workspaces and windows |
| JSON | nlohmann/json (system package, or the copy in `shell/third_party`) |

Drawing is on the CPU. A bar that changes a few times a minute doesn't need a GPU context,
and not having one is a large part of the memory difference.

## Architecture

Four programs:

- **`eclipsed`** is the only one always running: bar, wallpaper, desktop clock,
  notifications, popups, and locking when idle or before sleep. One thread in a `poll()` loop over the Wayland socket, PipeWire,
  D-Bus, Hyprland's event socket, its control socket, an inotify watch on the config file
  and a few timers. It does not poll for anything a service can announce.
- **`eclipse-launch`** is the launcher and every panel. It exists only while one is open,
  apart from one pre-loaded copy when `launcher_standby` is on.
- **`eclipse-lock`** is the lock screen. It exists only while the session is locked.
- **`eclipse-msg`** sends one command to eclipsed's socket and prints the answer.

They share `shell/src/core`, a static library: the Wayland client and surfaces, drawing,
themes, config, PipeWire, D-Bus (status, Wi-Fi, backlight), image decoding, icon lookup,
the socket.

The lock screen is a separate program on purpose. It handles your password, so it should
contain as little as possible, and the bar crashing must not be able to affect it.

## Installation

Runs on **Arch Linux** and **NixOS**, with Hyprland 0.55 or newer (the config is Lua; it is
developed on 0.57). The newest release is on the
[Releases page](https://github.com/emxn07/eclipse-desktop/releases/latest).

### Arch Linux

```sh
git clone https://github.com/emxn07/eclipse-desktop ~/eclipse-desktop
cd ~/eclipse-desktop
./install.sh
```

The installer installs packages with pacman (asking for your password once), builds the
shell, installs the four programs and `eclipse-switch` to `~/.local/bin`, installs the
Hyprland config to `~/.config/hypr.eclipse`, and switches to it. An existing Hyprland setup
is kept and can be switched back to. `./install.sh --no-packages` skips pacman;
`--no-switch` leaves your current setup active.

To update: `eclipse-update` (or Settings → Help and more → Update Eclipse): it says what's new,
then downloads, builds, installs and restarts Eclipse, asking for your password only if a new
package is needed (`eclipse-update --check` just says whether there's an update). Your settings
(`~/.config/eclipse/eclipse.conf`) are never overwritten, so a new default look doesn't reach
an existing install by itself: `./install.sh --reset-settings` starts them again from the
defaults (the look in the screenshots), keeping the old file as `eclipse.conf.bak-DATE`.

### NixOS

Eclipse is a flake with a NixOS module. Add it to your system flake:

```nix
{
  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";
    eclipse-desktop = {
      url = "github:emxn07/eclipse-desktop";
      inputs.nixpkgs.follows = "nixpkgs";
    };
  };

  outputs = { nixpkgs, eclipse-desktop, ... }: {
    nixosConfigurations.HOSTNAME = nixpkgs.lib.nixosSystem {
      system = "x86_64-linux";
      modules = [
        ./configuration.nix
        eclipse-desktop.nixosModules.default
        { programs.eclipse-desktop.enable = true; }
      ];
    };
  };
}
```

Rebuild (`sudo nixos-rebuild switch --flake .#HOSTNAME`), then, as your own user, once:

```sh
eclipse-setup
```

`programs.eclipse-desktop.enable` turns on Hyprland and installs the Eclipse programs and what
the bar, panels and keys call. It also sets up the system parts that `install.sh` does on
Arch: the lock screen's PAM service, polkit, the portals, gnome-keyring, NetworkManager,
Bluetooth, power-profiles-daemon, PipeWire and the fonts. `eclipse-setup` copies the Hyprland
config to `~/.config/hypr.eclipse`, links the programs into `~/.local/bin` (they follow every
rebuild), and switches to Eclipse, keeping any setup you had.

| Option | Default | |
| --- | --- | --- |
| `programs.eclipse-desktop.package` | this flake's build | the Eclipse package |
| `programs.eclipse-desktop.extraPackages` | foot, fuzzel, grim, slurp, cliphist, btop, blueman... | programs the panels and keys call; `[ ]` to pick your own |
| `programs.eclipse-desktop.usrPaths` | `true` | links the few `/usr/share` paths the config names (sounds, emoji, adw-gtk3, cursors, polkit agent) to Nix packages |

To update: `nix flake update eclipse-desktop`, then rebuild. Run `eclipse-setup` again after a
release whose changelog mentions a new Hyprland config. Your settings in `~/.config/eclipse` are
kept. Without flakes, try it first with `nix build github:emxn07/eclipse-desktop`. To work on
Eclipse itself, `nix develop` in a clone gives cmake, the compiler and every library.

### Arch Linux dependencies

To build:

```sh
sudo pacman -S --needed base-devel cmake pkgconf wayland wayland-protocols cairo pango \
    libxkbcommon systemd-libs libpipewire libjpeg-turbo libwebp pam
```

At run time, for the shell itself: `hyprland`, `librsvg` (SVG app icons),
`hicolor-icon-theme`, `ttf-jetbrains-mono-nerd` (the bar's font and glyphs), `adwaita-fonts`
(the default desktop clock font), `pipewire-audio`, `wireplumber`.

For the panels and keybinds: `upower`, `brightnessctl` (only as the fallback when eclipsed
isn't running), `networkmanager`, `bluez`,
`bluez-utils`, `blueman`, `power-profiles-daemon`, `hyprsunset`, `cliphist`, `wl-clipboard`,
`libnotify`, `playerctl`, `pavucontrol`, `grim`, `slurp`, `swappy`, `wf-recorder`,
`hyprpicker`, `foot`, `btop`, `polkit-gnome`, `xdg-desktop-portal-hyprland`,
`sound-theme-freedesktop`.

`install.sh` holds the full list and is the source of truth.

## Building

```sh
cmake -S shell -B shell/build -DCMAKE_BUILD_TYPE=Release
cmake --build shell/build -j"$(nproc)"
```

This produces `eclipsed`, `eclipse-launch`, `eclipse-lock` and `eclipse-msg` in
`shell/build`.

Tests:

```sh
cmake -S shell -B shell/build -DECLIPSE_TESTS=ON
cmake --build shell/build -j"$(nproc)"
shell/tests/lock-test.sh shell/build/tests
shell/tests/idle-test.sh shell/build
shell/tests/tray-test.sh shell/build     # needs python-dbus and python-gobject
shell/tests/theme-test.sh shell/build
shell/tests/bar-test.sh shell/build
shell/tests/bar-look-test.sh shell/build     # pills, media card buttons, focus; own D-Bus session
shell/tests/panels-test.sh shell/build       # what the main panels draw (ECLIPSE_DRAWLOG); own D-Bus session
shell/tests/open-test.sh shell/build
shell/tests/privacy-test.sh shell/build
shell/tests/notify-test.sh shell/build
shell/tests/launch-test.sh shell/build
shell/tests/agent-test.sh shell/build        # eclipse-msg get/set, the Claude panel, ? (a stand-in agent); own D-Bus session
shell/tests/widgets-test.sh shell/build      # about 90 s (waits for a reminder)
shell/tests/settings-test.sh shell/build     # Settings: typed values, pasting, Delete, choices, the sidebar
shell/tests/wallpaper-test.sh shell/build    # fill modes, by the colours of a screenshot
shell/tests/soak-test.sh shell/build 300     # leak check; SOAK_ONLY=panel etc. for one kind of event
shell/build/tests/calendar-test
shell/tests/weather-test.sh shell/build   # needs the internet
```

All four start a second Hyprland in a window and work inside that, never your own session.

## Launching

Hyprland starts `eclipsed` from `dots/hypr/conf/autostart.lua`. By hand:

```sh
eclipsed &                 # a second one refuses to start
eclipse-msg help           # what it can be told
eclipse-msg quit
```

Before trusting the lock screen with your session, check that it accepts your password.
This locks nothing:

```sh
eclipse-lock --check
```

If a lock screen ever dies while the session is locked, the session stays locked. Switch to
a text console (Ctrl + Alt + F3), log in, and start another one:

```sh
WAYLAND_DISPLAY=wayland-1 eclipse-lock
```

## Hyprland integration

The config in `dots/hypr` is installed as `~/.config/hypr.eclipse`, with `~/.config/hypr` a
link to it. The parts that concern the shell:

| File | What it does |
| --- | --- |
| `conf/programs.lua` | where `eclipsed`, `eclipse-launch`, `eclipse-msg` and `eclipse-lock` are |
| `conf/autostart.lua` | starts `eclipsed` |
| `conf/binds.lua` | SUPER opens the launcher, SUPER + L locks, SUPER + SHIFT + B hides the bar, Alt+Tab switches windows; volume, brightness and screenshot keys run `eclipse-msg ...` |
| `conf/rules.lua` | blur and animation for the shell's layer surfaces |

Keys:

| Key | Does |
| --- | --- |
| tap SUPER, or SUPER + Space | launcher |
| SUPER + L | lock |
| SUPER + K | settings |
| SUPER + N | notifications |
| SUPER + V | clipboard history |
| SUPER + / | every shortcut |
| SUPER + Escape | power menu |
| Alt + Tab | switch windows |
| Print, Shift + Print, Alt + Print | screenshot an area, the screen, the window |

`eclipse-switch` changes which setup `~/.config/hypr` points at:

```sh
eclipse-switch                   # which is active
eclipse-switch noctalia --now    # back to another setup, windows stay open
eclipse-switch eclipse --now
```

### Caelestia as another setup

`./install-caelestia.sh` adds [Caelestia's shell](https://github.com/caelestia-dots/shell) (the
`caelestia-shell` and `caelestia-cli` AUR packages) as `eclipse-switch caelestia --now`, on your
own keybinds: `~/.config/hypr.caelestia` loads `~/.config/hypr.eclipse` and swaps only the shell,
the lock screen and `eclipse-caelestia`, which passes each bind to the matching Caelestia panel
(launcher, sidebar, settings, session menu, dashboard, area screenshot, media, brightness).
It installs none of the Caelestia dotfiles and turns off every theme target of its CLI, so your
terminal and other programs' configs are never rewritten; it never overwrites a file it didn't make.

## Configuration

`~/.config/eclipse/eclipse.conf`, `key = value` lines. Saving the file applies it.
`dots/eclipse/eclipse.conf` documents every setting, and is what the installer copies: it turns
on the look in the screenshots (the islands bar, pill workspaces, the material clock, the
dashboard, hot corners, the desktop widgets, Nord with the wallpaper's accent). Delete a line
to get the plain built-in value back, the "Default" below; the main ones:

| Setting | Default | |
| --- | --- | --- |
| `bar_left`, `bar_center`, `bar_right` | see file | widgets, in order |
| `bar_position`, `bar_style` | `top`, `floating` | `bottom`, or `left` / `right` (a side bar); `full` (edge to edge), `islands` (a pill per widget, no strip) |
| `bar_height` | `34` | 24 to 56 |
| `bar_opacity` | (as `opacity`) | the bar alone: 0 see-through to 1 solid (Settings → Bar → Bar transparency) |
| `window_corners` | `rounded` | `square`: every window with square corners (Settings → Look) |
| `agent_model`, `agent_effort` | `sonnet`, `low` | the agent's Claude model and how hard it thinks (`medium`, `high`) |
| `agent_provider` | `auto` | who answers and opens with SUPER + A: `auto` (Claude; at its limit Codex, Gemini, then a local model), `claude`, `codex`, `gemini`, `local` |
| `agent_digest` | `off` | `on`: after unlocking, Claude sums up the notifications that came in |
| `agent_briefing` | `off` | `on` (first unlock of the day) or `HH:MM`: daily briefing (weather, calendar, system check) |
| `dashboard` | `off` | `on`: the clock opens the dashboard (right-click: the calendar) |
| `edge_left`, `edge_right`, `corner_*` | `off` | hot edges and corners: a panel (`launcher`, `control`, `notifications`, `dashboard`, `windows`, `wallpaper`, `power`, `settings`) |
| `bar_workspaces`, `bar_clock`, `bar_media`, `bar_pills` | `numbers`, `text`, `text`, `off` | Serpantinum's faces: `pills`, `material`, `card`, `on` |
| `bar_logo` | `auto` | the logo widget: this system's distro (from `/etc/os-release`), or a name: `arch`, `nixos`, `fedora`, `debian`, `ubuntu`... (the list is in `dots/eclipse/eclipse.conf`) |
| `bar_autohide` | `off` | `on`: hidden until the pointer touches the edge |
| `dock`, `dock_apps` | `smart`, `foot firefox ...` | the dock (Serpantinum's): `smart` (up on an empty workspace, else at the touch of the bottom edge), `on`, `autohide`, `off`; the pinned apps in order (right-click one in the dock to take it off, an app in the launcher to add it) |
| `side_drawer` | `left` | the pointer against that screen edge slides out volume, light, the timer and the session buttons; `right`, `off` |
| `theme` | `catppuccin` | `tokyo-night`, `gruvbox`, `nord`, `dracula`, `wallpaper` |
| `theme_mode` | `dark` | or `light` |
| `accent` | `theme` | `wallpaper`, or `#rrggbb` |
| `opacity` | `0.94` | bar, panels and popups; 0.3 to 1 |
| `font`, `font_size` | `JetBrainsMono Nerd Font`, `10` | |
| `theme_desktop` | `on` | also colour Hyprland, the terminal and apps' dark/light |
| `theme_apps` | `off` | `on`: GTK and Qt apps in the whole palette (their settings backed up first) |
| `clock_format` | `%a %d %b  %H:%M` | strftime |
| `wallpaper` | `~/.config/hypr/wallpapers/eclipse.png` | `none` to leave it to another tool |
| `wallpaper.SCREEN` | none | one screen's own picture, e.g. `wallpaper.HDMI-A-1` |
| `wallpaper_dir` | `~/Pictures/Wallpapers` | what the picker lists |
| `wallpaper_fill` | `cover` | `fit`, `center` (its own size) or `tile` |
| `wallpaper_picker` | `carousel` | slanted cards with colour chips; `grid` for the old grid of thumbnails |
| `wallpaper_transition` | `fade` | `circle` (opens out from the middle), `wipe` (a slanted sweep), `none` |
| `desk_clock` | `on` | the clock on the wallpaper |
| `desk_clock_position` | `center` | `top`, `bottom-left`, ... |
| `desk_clock_font` | `Adwaita Sans, Inter, Sans Bold` | |
| `desk_clock_size` | `132` | digit height in pixels |
| `desk_clock_format`, `desk_clock_date` | `%H:%M`, `%A, %d %B` | `off` for no date |
| `desk_clock_color` | `auto` | `gradient` (into the wallpaper's accent), or `#rrggbb` |
| `desk_clock_style` | `line` | `stacked`: the hours over the minutes, on the desktop and the lock screen; `digital`: a card |
| `desk_weather` | `off` | `on`: the weather on a card (`desk_weather_position`) |
| `desk_scale.NAME` | `1` | a card's size, 0.6 to 2; drag its bottom-right corner |
| `lock_dashboard` | `off` | `on`: typing on the lock screen opens Serpantinum's dashboard round the password box |
| `desk_media`, `desk_media_position` | `on`, `bottom-left` | now-playing card, shown while something plays |
| `visualizer` | `on` | music bars (cava) on the `visualizer` widget and the card |
| `desk_calendar`, `desk_calendar_position` | `off`, `top-right` | this month |
| `desk_analog`, `desk_analog_position` | `off`, `right` | an analog clock with a wavy edge |
| `desk_usage`, `desk_usage_position` | `off`, `bottom-right` | processor, memory and disk as rings |
| `desk_usage_style` | `rings` | `graph`: processor and memory as curves over time |
| `login_animation` | `on` | at login the wallpaper rises out of black as the bar's widgets rise in; unlocking dissolves the lock screen into the desktop |
| `desk_battery`, `desk_battery_position` | `off`, `right` | the battery: a big battery filling up, the charge, the time left |
| `desk_..._position` | | a named place (`top-right`...) or `X,Y`: where you dragged the card to |
| `desk_timer`, `desk_timer_position` | `off`, `left` | timer, stopwatch and pomodoro, clicked and scrolled on directly |
| `idle_lock`, `idle_screen_off` | `5`, `5.5` | minutes idle; `0` for never |
| `idle_suspend` | `0` | never, unless you set minutes |
| `lock_before_sleep` | `on` | |
| `icon_theme` | your GTK or KDE setting | |
| `launcher_standby` | `on` | |
| `volume_step` | `5` | per scroll notch on the bar |
| `volume_sound` | freedesktop "volume change" | `off` for silence |
| `notify_timeout_ms` | `5000` | |
| `notify_history` | `on` | keep the history across restarts |
| `notify_position` | `top-right` | or top-left, top-center, bottom-right, bottom-left, bottom-center |
| `notify_app.NAME` | none | `silent` (history only), `ignore`, or how long its popups stay (ms) |
| `lock_info` | `on` | what's playing and the weather on the lock screen |
| `lock_grace` | `5` | seconds after an automatic lock in which a key unlocks; `0`: never |
| `calendar.NAME` | none | an iCal address (https or webcal) or an .ics file; as many as you like |
| `calendar_remind` | `10` | minutes before an event to say so; `0`: never |
| `custom.NAME.exec` | none | a bar widget of your own (`custom.NAME` in a bar list): the command's first line is shown, the second is the tooltip; also `.interval` (s), `.icon`, `.click`, `.right_click` |
| `weather_location` | none | for the `weather` widget: a town (`Leeds`) or `latitude,longitude` |
| `weather_units` | `celsius` | or `fahrenheit` |
| `bar_left.SCREEN` (and `bar_center.`, `bar_right.`) | the shared ones | that side of the bar on one screen, e.g. `bar_right.HDMI-A-1 = clock` |
| `bar.SCREEN` | `on` | `off`: no bar on that screen |

Settings (SUPER + K) changes nearly all of them for you, including the weather town, calendar
addresses, notification rules and your own widgets (Ctrl + V pastes an address). Still only in
this file: the rarer ones (exact colours, the commands for Wi-Fi, Bluetooth and sound
settings, idle times other than the usual steps). Under "Show on the bar", Shift + Up / Down
moves a widget along the bar. Keyboard layout, browser and editor
are in `~/.config/eclipse/user.lua`; monitors in `~/.config/eclipse/hyprland.lua`. Updates
never overwrite files in `~/.config/eclipse`.

## Project structure

```
install.sh                  installer for Arch; `--nixos` (as eclipse-setup) sets up only your config
flake.nix, flake.lock       NixOS: the package, nixosModules.default, an overlay, a dev shell
nix/package.nix             how Nix builds Eclipse
nix/module.nix              programs.eclipse-desktop: Hyprland, PAM, portals, services, fonts
bin/eclipse-switch          switch between Hyprland setups
bin/eclipse-shell           runs eclipsed and restarts it after a crash
bin/eclipse-checklist       the checks a person at the computer has to do, one at a time
bin/eclipse-update          the newest version from GitHub: what's new, then update, build, install, restart
bench/soak/                 the live memory sampler
bench/bench.py              measurements
bench/results/              raw output of every measurement quoted here
docs/PARITY.md              feature checklist against Noctalia v5
docs/screenshots/
dots/eclipse/eclipse.conf   default settings, documented
dots/hypr/                  Hyprland config (Lua), hypridle.conf, scripts, wallpaper
shell/CMakeLists.txt
shell/protocols/            wlr-layer-shell XML (the others come from wayland-protocols)
shell/third_party/          nlohmann/json; noctalia/ (licence and notice for the emoji list)
shell/tools/make-emoji.py   turns Noctalia's emoji.json into shell/src/launch/emoji_data.inc
shell/src/core/             shared library
    client, surface         Wayland connection, input, surfaces and buffers
    draw, icons             cairo and pango helpers, glyphs
    theme                   the sixteen colours, built-in themes, the wallpaper palette, fonts
    config                  eclipse.conf
    audio                   PipeWire: volume, mute, devices
    dbus                    sd-bus helpers
    status                  D-Bus: media, Bluetooth, battery, power profiles, network name
    wifi                    NetworkManager: networks, connecting
    backlight               screen brightness (sysfs to read, logind to change)
    image                   decoding, wallpaper colours
    icontheme               app icon lookup and cache
    apps                    .desktop files, launch history, search scoring
    calc                    the launcher's calculator
    weather                 Open-Meteo forecast cache, weather codes
    calendar                iCalendar reading: repeats, exceptions, time zones
    ipc                     the control socket
    util
shell/src/eclipsed/         the daemon
    main                    event loop, eclipse-msg commands
    bar, osd, notify, tooltip
    wallpaper, deskclock    the wallpaper and the clock on it
    deskwidgets             now-playing card and calendar on the desktop
    visualizer              cava, while music plays
    hypr                    Hyprland sockets
    session                 idle steps, lock before sleep
    tray                    system tray (StatusNotifierWatcher and host)
    taskbar                 the taskbar widget's windows
    privacy                 cameras opened directly (inotify on /dev/video*)
    forecast                fetching the weather
    agenda                  fetching calendars, reminders, the next event
    custom                  your own bar widgets (custom.NAME)
    sysinfo                 CPU, memory, network interface
shell/src/launch/           launcher and panels
    main                    window, drawing, input
    modes                   what each panel lists (apps, files, emoji, dmenu, system, weather...)
    emoji_data.inc          the emoji list (generated)
shell/src/lock/             lock screen
    main                    session lock, drawing, input
    auth                    PAM
shell/src/msg/main.c        eclipse-msg
shell/tests/                tests in a nested Hyprland (lock, idle, tray, theme, bar, privacy,
                            weather, notify, launch, widgets, settings, wallpaper, soak), calc-test, calendar-test,
                            open-test, and helpers (typekeys, stand-in tray app and media player)
```

## Performance

Measured on 2026-11-15 with `bench/bench.py`. ThinkPad X13 Gen 3, i5-1250P, 16 GB, Arch
Linux, kernel 7.3.4, Hyprland 0.57.2, one 1920x1200@60 display at scale 1. Each shell ran
alone, in its everyday configuration on this machine, with its own wallpaper.

| | Eclipse 0.1.0 | Eclipse now | Noctalia 5.4.1 |
| --- | --- | --- | --- |
| Idle memory, PSS: `eclipsed` | 16.5 MB | 10.9 MB | 102.6 MB |
| Idle memory, PSS: plus the standby launcher | – | 18.1 MB | 102.6 MB |
| Idle memory, RSS: `eclipsed` | 39.7 MB | 27.6 MB | 149.8 MB |
| Idle memory, USS (private): `eclipsed` | 6.8 MB | 7.5 MB | 85.9 MB |
| Threads | 8 | 2 | 34 |
| Idle CPU over 60 s, share of one core | 0.18 % | 0.05 % | 0.52 % |
| Wake-ups per second, idle | 8.8 | 0.8 | 11.3 |
| Volume key to popup, median | 72.5 ms | 11.1 ms | 57.5 ms |
| Brightness key to popup, median | not measured | 10.6 ms | not measured |
| Launcher key to launcher on screen, median | 63.1 ms | 16.7 ms | 55.9 ms |
| Sound panel, median | 67.2 ms | 18.3 ms | not measured |
| Wi-Fi panel, median | 52.1 ms | 29.5 ms | not measured |
| Bluetooth panel, median | 28.5 ms | 14.4 ms | not measured |
| Battery panel, median | 60.0 ms | 18.1 ms | not measured |
| Brightness panel, median | 20.5 ms | 10.9 ms | not measured |
| Start to first surface | not measured | 136 ms | 843 ms |

The "0.1.0" panel figures were taken after the standby launcher existed, so they show only
what replacing `nmcli`, `bluetoothctl`, `busctl` and `brightnessctl` gained.

Measured again at the end of 2026-11-15 with everything above (tray, taskbar, desktop cards,
visualizer...) and a **second screen attached** (eDP-1 1920x1200@60 scale 1, HDMI-A-1 2560x1440@75 scale 1), while the
desktop was **in use**: a terminal changing its window title several times a second, which the bar
redraws each time. So it is not an idle figure and not comparable with the table: `eclipsed`
10.0 MB PSS (26.2 MB RSS), 2 threads, 0.731 % of one core,
18.89 wake-ups a second (`bench/results/2026-11-15-eclipse-0.2.0-in-use-two-screens.json`).
While music plays with the visualizer on, `eclipsed` uses about 5-6 % of one core and cava about 2 %
and 9 MB. A quiet two-screen idle run is still to be done.

Measured again on 2026-11-27 with everything added since 0.2.0 (control centre, island bar,
auto-hide, shadows, crossfade, `theme_apps`...), one screen, the bar in islands style, the
power mode on "power saver" (on 2026-11-15 it wasn't noted): `eclipsed` 11.3 MB PSS idle
(10.9 before), 0.08 % of one core (0.05), 0.96 wake-ups a second (0.78); the standby launcher
8.2 MB (7.2); volume key to popup 10.7 ms (11.1), launcher 16.8 ms (16.7), sound panel 18.5 ms
(18.3), the control centre 30.8 ms (new). Files: `bench/results/2026-11-27-*`. The first
volume run came out at 15.7 ms: the island bar's repaint went out before the popup; popups
are now drawn and sent first. The leak check is the open question: see Known issues.

How to read it:

- **PSS** divides shared pages between the processes sharing them and is the fair figure
  for "what does this cost". **RSS** counts every shared library in full. **USS** is what
  would be freed if the process exited. All three are summed over the process and its
  children, from `/proc/<pid>/smaps_rollup`.
- Latency is the time from starting the command a keybind runs to the popup or panel
  appearing in Hyprland's layer list, polled every half millisecond. It includes starting
  that command: 1.6 ms for `eclipse-msg`, 38 ms for `noctalia msg`.
- Without the standby launcher, Eclipse's launcher takes 58.8 ms.
- The kernel's battery files stall the reader for 17.5 ms whenever their one-second cache
  has expired (measured here). 0.1.0 read them from the bar's thread; now UPower is asked.
- Noctalia's figure includes features Eclipse lacks (weather, plugins, a GPU renderer). It is not a like-for-like comparison and will narrow as Eclipse grows.
- Not measured yet: memory growth over a long session, rendering time per frame, memory
  with every panel open.

Reproduce:

```sh
bench/bench.py idle eclipsed --seconds 60
bench/bench.py latency --layer '^eclipse-osd$' --alt 'eclipse-msg volume up 2' -- eclipse-msg volume down 2
bench/bench.py latency --layer '^eclipse-launcher$' --gap 2 \
    --after 'kill $(cut -d" " -f1 $XDG_RUNTIME_DIR/eclipse-launch.pid)' -- eclipse-msg launch
bench/bench.py startup eclipsed -- eclipsed      # with eclipsed stopped
```

## Roadmap

0.5.0 (2026-12-17) brought NixOS support (a flake with a NixOS module) and the agent (Claude in
the launcher, with Codex, Gemini and a local model as backups). 0.3.0 brought Serpantinum's look
and 0.4.0 (both 2026-11-28) its panels, side bar, widget faces and transitions: what of it is done and what is left is in `docs/SERPANTINUM.md` (a gallery for
desktop widgets, more widget faces, lyrics). The rest, in rough order of value:

1. ~~**Settings for everything.**~~ Done after 0.2.0: weather, calendars, notification
   rules and position, lock screen, a bar and widgets per screen, your own widgets, the order
   of widgets, the wallpaper folder, which apps things open.
2. **Eye candy.** Done after 0.2.0: blur behind every see-through surface, panels growing
   into place, notifications sliding in, popups popping in (all Hyprland layer rules), panel
   shadows, a wallpaper crossfade. Left: the bar sliding out when auto-hidden, wallpaper
   transitions other than a fade (done: circle, wipe, blinds, pixels, slide).
3. **Launcher and desktop.** Pinned favourites. (Hot corners and edges, and grouped
   notifications, are done.) (The
   control centre's home page is done.)
4. **Bar, the rest.** ~~Bar height, auto-hide, islands, dropping widgets that don't fit~~
   (done after 0.2.0); ~~left/right bars~~ (done: `bar_position = left` / `right`).
5. **Network, the rest.** Enterprise Wi-Fi and Bluetooth pairing codes without blueman
   and nmtui.
6. ~~**Wallpaper.** Fill modes other than "cover".~~ Done after 0.2.0 (fit, centre, tile).
7. **Measurement.** Frame times; a longer live run (one hour so far: flat); automated runs.

## Known issues

- ~~The leak check failed from 2026-11-27~~ **fixed 2026-11-28**: the desktop clock's big digits
  left a new set of cached glyph images (20-30 KB each) with every new minute, theme change and
  reload. Big text is now drawn as outlines; 600 mixed rounds: +817 kB, heap +98 kB (was +2.75 MB,
  heap +2.5 MB).

- Many things can only be tried by a person at the computer; run `eclipse-checklist` to go
  through them (about 10 minutes) and keep the answers.

- The Wi-Fi password line moved onto the shared input line after 0.2.0; typing a real
  password and connecting hasn't been tried since (it would change the network in use).
- Not yet tried by hand, because they need a mouse, a held key or a sound: hovering for the
  tooltips, holding Alt while pressing Tab in the switcher, choosing an area for a screenshot,
  clicking the action buttons on a notification. The code behind each was tested.
- Screen recording needs a recorder that isn't installed: `sudo pacman -S wf-recorder`.
- The visualizer costs about 5-6 % of one core while music plays (nothing otherwise).
- The idle-lock test fails if someone uses the machine while it runs.
- Automatic locking (idle, before sleep) stays off until the lock screen has accepted
  your password once: press SUPER + L and unlock, or run `eclipse-lock --check`.
- Locking before suspend is tested up to holding logind's inhibitor; a real suspend has
  not been exercised yet.
- Not exercised yet, because doing so would have cut the connection being used to develop
  it: switching Wi-Fi off and on, and joining a network. Listing networks is checked
  against `nmcli`; the "not in range" failure is checked.
- Device batteries (the battery panel's "Devices" section, and the battery shown for a
  connected Bluetooth device) have not been seen yet: nothing with a battery was connected.
- A Bluetooth connection that succeeds is untested (the only paired headset was off); the
  failure path is tested.
- The tray is tested with a stand-in app (registration, icons by name and by pixels,
  menus, submenus, choosing an entry). Clicking an icon on the bar is not covered by the
  tests, and it has not been tried with Discord or Steam yet. No tooltips.
- To theme the terminal, add `include=~/.config/eclipse/theme/foot.ini` as the first line
  of `~/.config/foot/foot.ini`; terminals already open keep their colours. With
  `theme_apps = on`, libadwaita apps, GTK 3 apps (with the adw-gtk3 theme) and Qt apps take
  the palette when they next start; plain GTK 4 apps without libadwaita (pavucontrol, for
  one) can't be recoloured from outside, GTK 4 keeps its theme's colours to itself. A stylesheet
  of your own that hard-codes colours (Caelestia's thunar.css, say) still wins over the
  palette. The light variants of Nord and Dracula are derived.
- Brightness percentages are on a perceptual curve, so the bar's number differs from
  `brightnessctl`'s linear one.
- `/etc/pam.d/eclipse-lock` is created only by the installer's package step. Without it
  the lock screen uses the `login` service.
- JPEG wallpapers ignore EXIF rotation. GIF, AVIF, JXL and SVG wallpapers are not supported.
- Sizes are whole-number scales; fractional scaling is drawn at the next whole scale.
- `dots/hypr/hyprlock.conf` and `dots/hypr/hypridle.conf` are unused.

## Contributing

The project isn't public yet. For now:

- Build with no warnings (`-Wall -Wextra` is on).
- Run `shell/tests/lock-test.sh` after touching anything in `shell/src/lock` or
  `shell/src/core/surface.cpp`.
- Quote a performance number only if `bench/bench.py` produced it, and add the output to
  `bench/results`.
- Add every user-visible change to `CHANGELOG.md` under Unreleased.

## Licence

Eclipse is free software under the GNU Affero General Public License, version 3 or (at your
option) any later version: see [LICENSE](LICENSE). Its look follows
[Serpantinum](https://github.com/ilyamiro/serpantinum) (Copyright (C) 2026 Illia Miroshnichenko,
AGPL-3.0-or-later); anything taken from it says so in the file it went into, and lives under
`shell/third_party/serpantinum/` where it is a file of its own.

Third-party files keep their own licences: `shell/third_party/nlohmann`
(MIT), `shell/protocols/wlr-layer-shell-unstable-v1.xml`,
`shell/tests/virtual-keyboard-unstable-v1.xml` and `shell/tests/wlr-virtual-pointer-unstable-v1.xml`
(MIT-style, stated in each file). The emoji
list (`shell/src/launch/emoji_data.inc`) comes from [Noctalia](https://github.com/noctalia-dev/noctalia),
MIT, Copyright (c) 2026 noctalia-dev: see `shell/third_party/noctalia/`.
