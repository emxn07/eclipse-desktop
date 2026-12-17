#!/usr/bin/env bash
# Eclipse desktop installer for Arch Linux (and the config half of it on NixOS).
#
#   ./install.sh                 install everything and switch to Eclipse
#   ./install.sh --no-packages   skip pacman (if you already installed the packages)
#   ./install.sh --no-switch     install, but keep your current setup active for now
#   ./install.sh --reset-settings  start your Eclipse settings again from the defaults (the look
#                                in the README); the old file is kept as eclipse.conf.bak-DATE
#   ./install.sh --nixos         NixOS: the programs come from the flake (programs.eclipse-desktop);
#                                only set up your config. `eclipse-setup` runs this.
#
# Safe to run again: it updates Eclipse and never deletes your existing Hyprland setup.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cfg="${XDG_CONFIG_HOME:-$HOME/.config}"
bin="$HOME/.local/bin"
stamp="$(date +%Y%m%d-%H%M%S)"
do_packages=1
do_switch=1
do_reset=0
nixos=0
[ -e /etc/NIXOS ] && nixos=1
for arg in "$@"; do
    case "$arg" in
        --no-packages) do_packages=0 ;;
        --no-switch)   do_switch=0 ;;
        --reset-settings) do_reset=1 ;;
        --nixos)       nixos=1 ;;
        -h|--help)     sed -n '2,12p' "$0"; exit 0 ;;
        *) echo "Unknown option: $arg" >&2; exit 1 ;;
    esac
done

say()  { printf '\033[1;35m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m!!\033[0m  %s\n' "$*" >&2; }
die()  { printf '\033[1;31mxx\033[0m  %s\n' "$*" >&2; exit 1; }

[ "$(id -u)" -ne 0 ] || die "Run this as your normal user, not with sudo. It asks for your password when it needs it."
if [ "$nixos" -eq 1 ]; then
    # NixOS: packages, PAM, portals and the build all come from the system configuration
    do_packages=0
    command -v eclipsed >/dev/null || die "Add Eclipse to your NixOS configuration first, then run 'eclipse-setup':
     inputs.eclipse-desktop.url = \"github:emxn07/eclipse-desktop\";
     modules = [ eclipse-desktop.nixosModules.default { programs.eclipse-desktop.enable = true; } ];
   (the whole example is in the README, under Installation -> NixOS)"
else
    command -v pacman >/dev/null || die "This installer is for Arch Linux (pacman not found). On NixOS, see the README."
fi

# ------------------------------------------------------------------ Hyprland version
if command -v Hyprland >/dev/null; then
    ver="$(Hyprland --version 2>/dev/null | grep -oE '[0-9]+\.[0-9]+\.[0-9]+' | head -1 || true)"
    minor="$(echo "${ver:-0.0.0}" | cut -d. -f2)"
    if [ "${minor:-0}" -lt 55 ]; then
        warn "Hyprland ${ver:-unknown} found. Eclipse's config is written in Lua and needs Hyprland 0.55 or newer."
        if [ "$nixos" -eq 1 ]; then warn "Update your flake's nixpkgs first (nix flake update, then nixos-rebuild switch)"
        else warn "Update first with: sudo pacman -Syu"; fi
    else
        say "Hyprland $ver"
    fi
fi

# ------------------------------------------------------------------ packages
packages=(
    # building the shell
    base-devel cmake pkgconf wayland wayland-protocols cairo pango libxkbcommon systemd-libs
    libpipewire libjpeg-turbo libwebp pam
    # the desktop. eclipsed draws the wallpaper itself (no hyprpaper), eclipse-lock is the lock
    # screen (no hyprlock) and eclipsed locks when idle and before sleep (no hypridle)
    hyprland hyprpicker polkit-gnome xdg-desktop-portal-hyprland
    # app icons: librsvg draws the SVG ones (once each, then they are cached)
    librsvg hicolor-icon-theme
    foot fuzzel ttf-jetbrains-mono-nerd adwaita-fonts
    # what the bar, panels and keys use
    grim slurp swappy wl-clipboard cliphist libnotify brightnessctl playerctl wireplumber pavucontrol
    btop networkmanager bluez bluez-utils blueman power-profiles-daemon hyprsunset wf-recorder
    unicode-emoji noto-fonts-emoji gnome-keyring thunar nano sound-theme-freedesktop pipewire-audio
    # the agent (? in the launcher) reads Claude Code's answers as they stream in
    jq
)
if [ "$do_packages" -eq 1 ]; then
    say "Checking packages"
    missing=()
    for p in "${packages[@]}"; do
        pacman -Qi "$p" >/dev/null 2>&1 && continue # installed already
        if pacman -Si "$p" >/dev/null 2>&1; then missing+=("$p")
        else warn "Package $p isn't in your repos, skipping it"; fi
    done
    if [ "${#missing[@]}" -gt 0 ]; then # (an update with nothing new to install doesn't ask for a password)
        say "Installing ${missing[*]} (sudo will ask for your password)"
        sudo pacman -S --needed --noconfirm "${missing[@]}"
    else
        say "Every package is installed"
    fi

    # Services the panels talk to. NetworkManager is left alone: if you use something
    # else for networking, turning it on could fight with that.
    services=(bluetooth)
    if pacman -Qi tlp >/dev/null 2>&1; then
        warn "TLP is installed, so power-profiles-daemon is left off (they conflict); the battery panel won't offer power modes"
    else
        services+=(power-profiles-daemon)
    fi
    for svc in "${services[@]}"; do
        systemctl is-enabled "$svc" >/dev/null 2>&1 || { sudo systemctl enable --now "$svc" && say "Turned on $svc"; }
    done
    systemctl is-active NetworkManager >/dev/null 2>&1 ||
        warn "NetworkManager isn't running, so the Wi-Fi panel can't list networks (sudo systemctl enable --now NetworkManager)"

    # The lock screen checks your password through PAM. Give it a service file of its own
    # that simply says "do what login does" (what swaylock and hyprlock install too). Without
    # it eclipse-lock uses the login service directly, which works the same.
    if [ ! -e /etc/pam.d/eclipse-lock ]; then
        printf '%s\n' '#%PAM-1.0' '# Eclipse lock screen: authenticate exactly as a console login does' 'auth include login' |
            sudo tee /etc/pam.d/eclipse-lock >/dev/null && say "Installed /etc/pam.d/eclipse-lock"
    fi
fi

# ------------------------------------------------------------------ build the shell
if [ "$nixos" -eq 1 ]; then
    # The Hyprland config starts Eclipse from ~/.local/bin, as on Arch: link the system's copies
    # there. They follow every nixos-rebuild, since they point at /run/current-system.
    mkdir -p "$bin"
    for prog in eclipsed eclipse-launch eclipse-lock eclipse-msg eclipse-switch eclipse-shell \
                eclipse-checklist eclipse-update eclipse-agent eclipse-agent-local \
                eclipse-serpantinum eclipse-caelestia; do
        target="/run/current-system/sw/bin/$prog"
        [ -e "$target" ] || target="$(command -v "$prog" || true)"
        [ -n "$target" ] && ln -sfn "$target" "$bin/$prog"
    done
    say "Linked the Eclipse programs from your system into ~/.local/bin"
else
say "Building the shell"
cmake -S "$here/shell" -B "$here/shell/build" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$here/shell/build" -j"$(nproc)"
mkdir -p "$bin"
for prog in eclipsed eclipse-launch eclipse-lock eclipse-msg; do
    install -m755 "$here/shell/build/$prog" "$bin/$prog"
done
install -m755 "$here/bin/eclipse-switch" "$bin/eclipse-switch"
install -m755 "$here/bin/eclipse-shell" "$bin/eclipse-shell"
install -m755 "$here/bin/eclipse-checklist" "$bin/eclipse-checklist"
install -m755 "$here/bin/eclipse-update" "$bin/eclipse-update"
install -m755 "$here/bin/eclipse-agent" "$bin/eclipse-agent"
install -m755 "$here/bin/eclipse-agent-local" "$bin/eclipse-agent-local"
# the Claude panel as an app, so the launcher lists it and the dock can pin it (eclipse-agent)
install -Dm644 -t "${XDG_DATA_HOME:-$HOME/.local/share}/applications" "$here/dots/applications/eclipse-agent.desktop"
install -Dm644 -t "${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor/scalable/apps" "$here/dots/icons/eclipse-agent.svg"
# where this copy is, for eclipse-update
mkdir -p "${XDG_STATE_HOME:-$HOME/.local/state}/eclipse"
printf '%s\n' "$here" > "${XDG_STATE_HOME:-$HOME/.local/state}/eclipse/source"
install -m755 "$here/bin/eclipse-serpantinum" "$bin/eclipse-serpantinum"
install -m755 "$here/bin/eclipse-caelestia" "$bin/eclipse-caelestia"
say "Installed to $bin"
fi

# ------------------------------------------------------------------ keep the current setup
# ~/.config/hypr becomes a symlink; whatever was there moves to ~/.config/hypr.<name>.
if [ -e "$cfg/hypr" ] && { [ ! -L "$cfg/hypr" ] || [[ "$(readlink "$cfg/hypr")" != hypr.* ]]; }; then
    name=previous
    if grep -rqis noctalia "$cfg/hypr/" 2>/dev/null; then name=noctalia
    elif grep -rqis caelestia "$cfg/hypr/" 2>/dev/null; then name=caelestia; fi
    dest="$cfg/hypr.$name"
    [ -e "$dest" ] && dest="$cfg/hypr.$name-$stamp"
    mv "$cfg/hypr" "$dest"
    ln -sfn "$(basename "$dest")" "$cfg/hypr"
    say "Your current setup is kept at ${dest/#$HOME/\~} and is still active"
fi

# ------------------------------------------------------------------ Eclipse config
if [ -d "$cfg/hypr.eclipse" ]; then
    mv "$cfg/hypr.eclipse" "$cfg/hypr.eclipse.bak-$stamp"
    say "Previous Eclipse config saved as hypr.eclipse.bak-$stamp"
fi
mkdir -p "$cfg"
cp -r "$here/dots/hypr" "$cfg/hypr.eclipse"
chmod -R u+w "$cfg/hypr.eclipse"   # (files copied from the Nix store are read-only)
chmod +x "$cfg/hypr.eclipse/scripts/"*.sh
mkdir -p "$cfg/eclipse"
if [ "$do_reset" -eq 1 ] && [ -f "$cfg/eclipse/eclipse.conf" ]; then
    mv "$cfg/eclipse/eclipse.conf" "$cfg/eclipse/eclipse.conf.bak-$stamp"
    say "Your old settings are kept as ~/.config/eclipse/eclipse.conf.bak-$stamp"
fi
[ -f "$cfg/eclipse/eclipse.conf" ] || { cp "$here/dots/eclipse/eclipse.conf" "$cfg/eclipse/eclipse.conf"; chmod u+w "$cfg/eclipse/eclipse.conf"; }

# Personal files: written once, never overwritten by an update
if [ ! -f "$cfg/eclipse/user.lua" ]; then
    layout="$(localectl status 2>/dev/null | sed -n 's/.*X11 Layout: *//p' | cut -d, -f1)"
    variant="$(localectl status 2>/dev/null | sed -n 's/.*X11 Variant: *//p' | cut -d, -f1)"
    cat > "$cfg/eclipse/user.lua" <<LUA
-- Your personal settings. Anything here overrides ~/.config/hypr/variables.lua,
-- and Eclipse updates never touch this file. Reload with SUPER + SHIFT + R.
return {
    keyboardLayout  = "${layout:-us}",   -- run: localectl list-x11-keymap-layouts
    keyboardVariant = "${variant}",
    -- browser      = "firefox",
    -- editor       = "code",
    -- cursorTheme  = "Bibata-Modern-Classic",
}
LUA
    say "Keyboard layout: ${layout:-us} (change it in ~/.config/eclipse/user.lua)"
fi
if [ ! -f "$cfg/eclipse/hyprland.lua" ]; then
    cat > "$cfg/eclipse/hyprland.lua" <<'LUA'
-- Extra Hyprland settings just for this computer. Eclipse updates never touch this file.
-- Every screen already gets its best mode automatically. To set one up yourself, run
-- `hyprctl monitors` for its name and add a line like:
-- hl.monitor({ output = "HDMI-A-1", mode = "2560x1440@144", position = "1920x0", scale = 1 })
LUA
fi
say "Eclipse config installed at ~/.config/hypr.eclipse"

# ------------------------------------------------------------------ Claude Code
if [ -t 0 ] && ! command -v claude >/dev/null && [ ! -x "$bin/claude" ]; then
    read -r -p "Install Claude Code (needed for SUPER + A and '?' in the launcher)? [Y/n] " yn
    if [[ ! "$yn" =~ ^[Nn] ]]; then
        curl -fsSL https://claude.ai/install.sh | bash
    fi
fi

# ------------------------------------------------------------------ switch
if [ "$do_switch" -eq 1 ]; then
    if [ -n "${HYPRLAND_INSTANCE_SIGNATURE:-}" ]; then "$bin/eclipse-switch" eclipse --now
    else "$bin/eclipse-switch" eclipse; fi
else
    say "Not switching. Run 'eclipse-switch eclipse' when you're ready."
fi

old="$(ls -d "$cfg"/hypr.noctalia "$cfg"/hypr.caelestia "$cfg"/hypr.previous 2>/dev/null | head -1 | sed 's#.*/hypr\.##' || true)"
cat <<EOF

Done. Active setup: $("$bin/eclipse-switch" | head -1 | sed 's/^Active: //')

  First steps: tap the SUPER (Windows) key for apps, click anything on the bar,
  SUPER + / for every shortcut, SUPER + K for Settings.
EOF
[ -n "$old" ] && echo "  Your old setup is kept. Go back any time:  eclipse-switch $old --now"
case ":$PATH:" in *":$bin:"*) ;; *) echo "  Add ~/.local/bin to your PATH so 'eclipse-switch' works in a terminal." ;; esac
true
