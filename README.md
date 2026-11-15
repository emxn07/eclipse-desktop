# Eclipse

A light, good-looking desktop for Arch Linux on Hyprland. Catppuccin colours, a bar where
everything is clickable, and panels for Wi-Fi, Bluetooth, sound and the rest, like a
full desktop. It idles at a few MB of memory because the shell is a small C++ program
and the panels only exist while they're open.

![](dots/hypr/wallpapers/eclipse.png)

## Install

You need Arch Linux and a way to log in to Hyprland (most login screens list it once
Hyprland is installed).

```sh
git clone <this repo> ~/eclipse-desktop    # or unzip it there
cd ~/eclipse-desktop
./install.sh
```

It asks for your password once to install packages, builds the shell, and switches you
over. If you already had a Hyprland setup it's kept, and you can go back any time (see
below). Log in to Hyprland and you're in.

## Getting around

| Do this | To |
| --- | --- |
| Tap **SUPER** (the Windows key) | open apps; type to search, Enter to launch |
| Click anything on the bar | its panel: Wi-Fi, Bluetooth, sound, battery, calendar… |
| **SUPER + /** | see every keyboard shortcut |
| **SUPER + K** | Settings |
| **SUPER + T** or **SUPER + Enter** | terminal |
| **SUPER + Q** | close the window |
| **SUPER + 1 … 0** | switch workspace |
| **SUPER + L** | lock |
| **SUPER + Escape** | power menu |
| **Print Screen** | screenshot an area |
| **SUPER + V** | clipboard history |

In the launcher, start with `?` to ask Claude to do something for you
(e.g. `? download the latest Arch ISO`). The installer offers to set up Claude Code.

## The bar

Left to right: Claude, apps, search, wallpaper, workspaces, window title · clock ·
now playing, notifications, clipboard, Wi-Fi, Bluetooth, volume, brightness, battery,
CPU, memory, power.

Left-click any of them for its panel. A few shortcuts: scroll on volume or brightness
to change it, right-click volume to mute, right-click the bell for Do Not Disturb,
right-click Bluetooth to turn it on/off, right-click the Arch logo for Settings.

Panels work with the mouse or the keyboard: arrows to move, Enter to choose, Left/Right
on a slider, Esc to close. Click outside to close.

## Changing things

Most things are in **Settings** (SUPER + K): which widgets show on the bar, 24-hour
clock, wallpaper, Do Not Disturb. For anything else:

| What | Where |
| --- | --- |
| Bar, clock format, wallpaper folder, which apps things open | `~/.config/eclipse/eclipse.conf` (applies when you save) |
| Your keyboard layout, browser, editor, cursor theme | `~/.config/eclipse/user.lua` |
| Your monitors, extra Hyprland settings | `~/.config/eclipse/hyprland.lua` |
| Keybinds | `~/.config/hypr/variables.lua` and `conf/binds.lua` |
| Look: gaps, borders, blur, animations | `~/.config/hypr/conf/look.lua` |

Files in `~/.config/eclipse/` are yours: updates never overwrite them. After editing a
Hyprland file press SUPER + SHIFT + R; `hyprctl configerrors` shows any mistakes.

## Going back to your old setup

```sh
eclipse-switch                  # which setup is active
eclipse-switch noctalia --now   # your old one (its name is shown above); windows stay open
eclipse-switch eclipse --now    # and back
```

Nothing is ever deleted: `~/.config/hypr` is just a link to whichever is active. If
anything goes badly wrong, press CTRL + ALT + F2, log in, run `eclipse-switch <old name>`
and log in again.

## Updating

Get the new version into the same folder and run `./install.sh` again. Your files in
`~/.config/eclipse/` are kept.

## Uninstall

```sh
eclipse-switch <old name> --now
rm -rf ~/.config/hypr.eclipse ~/.config/eclipse ~/.local/bin/eclipsed ~/.local/bin/eclipse-launch ~/.local/bin/eclipse-switch
```

## Troubleshooting

- **Something on the bar doesn't respond:** run `eclipsed` in a terminal to see its messages.
- **No notifications:** another notification program is running (mako, dunst…); eclipsed says so.
- **Wi-Fi panel is empty:** it needs NetworkManager (`sudo systemctl enable --now NetworkManager`).
- **Wrong keyboard layout:** set `keyboardLayout` in `~/.config/eclipse/user.lua`, then SUPER + SHIFT + R.
- **A key does nothing:** SUPER + / shows what every key does; `hyprctl configerrors` shows config mistakes.

## How it's built

- `shell/`: `eclipsed` (bar, wallpaper, notifications, volume popup) and `eclipse-launch`
  (launcher and all panels), C++20 with cairo straight on Wayland. No Qt, GTK or Electron.
- `dots/hypr/`: the Hyprland config (Lua).
- `bin/eclipse-switch`: swaps between setups.
