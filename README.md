# Eclipse desktop

A light Hyprland setup for Arch with its own shell written in C++. Catppuccin Mocha throughout.

- **eclipsed**: the bar (workspaces, window title, clock, CPU, RAM, network, volume, power) and the notification popups. Draws straight onto Wayland with cairo. About 18 MB of RAM.
- **eclipse-launch**: app launcher, "ask Claude" box and power menu. Runs only while it's open.
- **Claude built in**: SUPER + A, the sparkle on the bar, or `?` in the launcher.
- **Switchable**: your Noctalia setup is kept and you can go back with one command.

Needs Hyprland 0.55 or newer (the config is Lua; 0.57 dropped the old `.conf` format).

## Install

```sh
cd eclipse-desktop
./install.sh
```

It asks for your sudo password once to install packages, builds the shell, moves your current `~/.config/hypr` to `~/.config/hypr.noctalia` (untouched), installs Eclipse to `~/.config/hypr.eclipse`, and offers to install Claude Code. Then log out and back in.

Options: `--no-packages` skips pacman, `--no-switch` installs without making Eclipse active.

## Switching

```sh
eclipse-switch            # shows which setup is active
eclipse-switch noctalia   # back to Noctalia
eclipse-switch eclipse    # back to Eclipse
```

Log out and in after switching. `~/.config/hypr` is just a link to the active folder; nothing is ever deleted.

## Keybinds

SUPER is the Windows key.

| Keys | Does |
| --- | --- |
| SUPER + Return | foot |
| SUPER + Space | launcher (type `?` to ask Claude) |
| SUPER + A | Claude in a floating window |
| SUPER + B / E | browser / file manager |
| SUPER + Escape | power menu |
| SUPER + L | lock |
| SUPER + Q | close window |
| SUPER + F / M | fullscreen / maximise |
| SUPER + V / C / P | float / centre / pin |
| SUPER + J | flip split direction |
| SUPER + arrows | move focus |
| SUPER + SHIFT + arrows | move window |
| SUPER + CTRL + arrows | resize window |
| SUPER + 1–0 | go to workspace |
| SUPER + SHIFT + 1–0 | send window to workspace |
| SUPER + Tab | previous workspace |
| SUPER + S / SHIFT + S | scratchpad / send window there |
| Print / SHIFT + Print | screenshot area / whole screen |
| SUPER + SHIFT + C | colour picker |
| SUPER + SHIFT + V | clipboard history |
| SUPER + SHIFT + R | reload config |
| SUPER + SHIFT + E | exit Hyprland |
| SUPER + drag | move (left button) / resize (right button) |

Add your own at the bottom of `~/.config/hypr.eclipse/conf/binds.lua`.

## The bar

- Click a workspace to go there; scroll over them to step through.
- Scroll on volume to change it, click to mute, right-click for pavucontrol.
- Click CPU or RAM for btop, network for nmtui, the power icon for the power menu.
- The sparkle on the left opens Claude.

Settings live in `~/.config/eclipse/eclipse.conf` (terminal, commands, clock format, workspace count). Reload with `pkill -USR2 -x eclipsed`.

## Claude

Claude Code runs in a foot window and can download files, install packages, organise folders and edit configs. It asks before running each command or changing a file. Sign in the first time you open it.

From the launcher: `? download the latest Arch ISO to ~/Downloads`, then Enter.

## Files

```
~/.config/hypr.eclipse/
  hyprland.lua          loads the files in conf/
  conf/programs.lua     which apps the binds open
  conf/look.lua         gaps, borders, blur, animations
  conf/input.lua        UK keyboard, mouse, touchpad
  conf/binds.lua        keybinds
  conf/rules.lua        window rules (Claude window floats, etc.)
  conf/autostart.lua    what starts with the session
  conf/colors.lua       the palette
  hyprlock.conf  hypridle.conf  hyprpaper.conf
  scripts/              screenshot and clipboard helpers
  wallpapers/eclipse.png
~/.config/eclipse/eclipse.conf
~/.local/bin/eclipsed  eclipse-launch  eclipse-switch
```

## If something's wrong

- `hyprctl configerrors` lists mistakes in the Lua config.
- Run `eclipsed` from a terminal to see its messages.
- If another notification daemon (mako, dunst, Noctalia) is running, eclipsed skips notifications and says so.
- If anything goes badly wrong, `eclipse-switch noctalia` from a TTY (CTRL + ALT + F2) and log in again.

## Uninstall

```sh
eclipse-switch noctalia
rm -rf ~/.config/hypr.eclipse ~/.config/eclipse ~/.local/bin/eclipsed ~/.local/bin/eclipse-launch ~/.local/bin/eclipse-switch
```
