# Eclipse desktop

A light Hyprland setup for Arch with its own shell written in C++. Catppuccin Mocha throughout.
Your keybinds and window behaviour come from your caelestia/Noctalia setup; the look and the shell are Eclipse.

- **eclipsed**: the bar, the wallpaper and notification popups, in one process that draws
  straight onto Wayland with cairo. About 5 MB of its own memory plus one screen-sized buffer for the wallpaper.
- **eclipse-launch**: app launcher, "ask Claude" box, power menu, wallpaper picker and notification
  history. Runs only while it's open.
- **Switchable**: your Noctalia setup is kept at `~/.config/hypr.noctalia` and you can swap between
  the two at any time without logging out.

Needs Hyprland 0.57 or newer (the config is Lua).

## Install

```sh
cd ~/Projects/eclipse-desktop
./install.sh
```

It asks for your sudo password once to install packages, builds the shell, moves your current
`~/.config/hypr` to `~/.config/hypr.noctalia` (untouched), installs Eclipse to `~/.config/hypr.eclipse`
and switches to it. Options: `--no-packages`, `--no-switch`.

## Switching

```sh
eclipse-switch                  # which setup is active
eclipse-switch eclipse --now    # switch right now; windows stay open
eclipse-switch noctalia --now   # and back
```

Without `--now` the switch happens at your next login. `~/.config/hypr` is just a link to the
active folder; nothing is ever deleted. If anything goes badly wrong, `eclipse-switch noctalia`
from a TTY (CTRL + ALT + F2) and log in again.

## Where to change things

| What | Where | Open it with |
| --- | --- | --- |
| Bar widgets and their order, clock, wallpaper, what clicks open | `~/.config/eclipse/eclipse.conf` | SUPER + K, right-click the Arch logo, or "Eclipse settings" in the launcher |
| Keybinds | `~/.config/hypr/variables.lua` (keys) and `conf/binds.lua` (actions) | "Hyprland settings" in the launcher |
| Look: gaps, borders, blur, animations | `~/.config/hypr/conf/look.lua` | |
| Window rules / startup apps | `~/.config/hypr/conf/rules.lua`, `conf/autostart.lua` | |

`eclipse.conf` applies as soon as you save it. Hyprland files: SUPER + SHIFT + R, then `hyprctl configerrors`.

## The bar

Left: Claude, Arch logo, search, wallpaper picker, workspaces, window title. Centre: clock.
Right: media, notifications, clipboard, Wi-Fi, Bluetooth, volume, brightness, battery, CPU, RAM, power.

- **Media**: click play/pause, right-click next, middle-click previous, scroll to skip.
- **Bell**: click for history (Enter copies one), right-click Do Not Disturb, middle-click clears.
- **Bluetooth**: click for `bluetoothctl`, right-click turns it on/off.
- **Volume / brightness**: scroll to change; click volume to mute, right-click for the mixer.
- **Workspaces**: click to go there, scroll to step through.
- **CPU / RAM**: click for btop. **Wi-Fi**: click for nmtui.

Hide or reorder any of them with `bar_left`, `bar_center` and `bar_right` in `eclipse.conf`.

## Keybinds

Your old binds all work as before (SUPER on its own for the launcher, SUPER + T terminal, SUPER + W
browser, SUPER + Q close, SUPER + 1–0 workspaces, ALT + TAB, special workspaces, F1–F6 volume and
brightness, Print screenshots, and so on). The full list is in `variables.lua`. What changed underneath:

| Keys | Now does |
| --- | --- |
| SUPER (tap) | Eclipse launcher (type `?` to ask Claude) |
| SUPER + L | lock (hyprlock) |
| CTRL + ALT + Delete | power menu |
| CTRL + ALT + C | dismiss notifications |
| SUPER + K | opens your config in the editor (was Noctalia settings) |
| SUPER + N | free (was Noctalia's control centre) |
| Print, SUPER + SHIFT + ALT + S | screenshot an area |
| SUPER + SHIFT + S | screenshot an area and draw on it (swappy) |
| SUPER + C | VS Code (was codium, which isn't installed) |

Eclipse extras, on keys you weren't using:

| Keys | Does |
| --- | --- |
| SUPER + Return | terminal |
| SUPER + Space | launcher |
| SUPER + A | Claude in a floating window |
| SUPER + B | browser |
| SUPER + Escape | power menu |
| SUPER + Tab | previous workspace |
| SUPER + J | flip split direction |
| SHIFT + Print | screenshot the whole screen |
| SUPER + SHIFT + R | reload Hyprland config |

## Memory

What's been done to keep idle RAM down:

- The wallpaper is drawn by eclipsed (decoded at screen size, then freed) instead of hyprpaper,
  which is now a GL toolkit app.
- One clipboard watcher instead of two; `trash-empty -f` so it exits instead of waiting for a "y" forever.
- No endlessly spinning border animation (it forced a redraw every frame); blur at 2 passes.
- polkit-gnome (already installed) rather than hyprpolkitagent (Qt).

To check: the RAM figure on the bar is the same "used" number `free` and btop show.

## If something's wrong

- `hyprctl configerrors` lists mistakes in the Lua config.
- Run `eclipsed` from a terminal to see its messages.
- If another notification daemon is running, eclipsed skips notifications and says so.

## Uninstall

```sh
eclipse-switch noctalia --now
rm -rf ~/.config/hypr.eclipse ~/.config/eclipse/eclipse.conf ~/.local/bin/eclipsed ~/.local/bin/eclipse-launch ~/.local/bin/eclipse-switch
```
