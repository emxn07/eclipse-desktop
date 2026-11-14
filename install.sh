#!/usr/bin/env bash
# Eclipse desktop installer for Arch Linux.
#
#   ./install.sh                 install everything and switch to Eclipse
#   ./install.sh --no-packages   skip pacman (if you already installed the packages)
#   ./install.sh --no-switch     install, but keep your current setup active for now
#
# Safe to run again: it updates Eclipse and never deletes your existing Hyprland setup.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cfg="${XDG_CONFIG_HOME:-$HOME/.config}"
bin="$HOME/.local/bin"
stamp="$(date +%Y%m%d-%H%M%S)"
do_packages=1
do_switch=1
for arg in "$@"; do
    case "$arg" in
        --no-packages) do_packages=0 ;;
        --no-switch)   do_switch=0 ;;
        -h|--help)     sed -n '2,8p' "$0"; exit 0 ;;
        *) echo "Unknown option: $arg" >&2; exit 1 ;;
    esac
done

say()  { printf '\033[1;35m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m!!\033[0m  %s\n' "$*" >&2; }
die()  { printf '\033[1;31mxx\033[0m  %s\n' "$*" >&2; exit 1; }

[ "$(id -u)" -ne 0 ] || die "Run this as your normal user, not with sudo. It asks for your password when it needs it."
command -v pacman >/dev/null || die "This installer is for Arch Linux (pacman not found)."

# ------------------------------------------------------------------ Hyprland version
if command -v Hyprland >/dev/null; then
    ver="$(Hyprland --version 2>/dev/null | grep -oE '[0-9]+\.[0-9]+\.[0-9]+' | head -1 || true)"
    minor="$(echo "${ver:-0.0.0}" | cut -d. -f2)"
    if [ "${minor:-0}" -lt 55 ]; then
        warn "Hyprland ${ver:-unknown} found. Eclipse's config is written in Lua and needs Hyprland 0.55 or newer."
        warn "Update first with: sudo pacman -Syu"
    else
        say "Hyprland $ver"
    fi
fi

# ------------------------------------------------------------------ packages
packages=(
    # building the shell
    base-devel cmake pkgconf wayland wayland-protocols cairo pango gdk-pixbuf2 libxkbcommon systemd-libs
    # the desktop (eclipsed draws the wallpaper itself, so no hyprpaper)
    hyprland hyprlock hypridle hyprpicker polkit-gnome xdg-desktop-portal-hyprland
    foot fuzzel ttf-jetbrains-mono-nerd
    # tools the binds and bar use
    grim slurp swappy wl-clipboard cliphist libnotify brightnessctl playerctl wireplumber pavucontrol btop networkmanager thunar
)
if [ "$do_packages" -eq 1 ]; then
    say "Checking packages"
    available=()
    for p in "${packages[@]}"; do
        if pacman -Si "$p" >/dev/null 2>&1 || pacman -Qi "$p" >/dev/null 2>&1; then available+=("$p")
        else warn "Package $p isn't in your repos, skipping it"; fi
    done
    say "Installing anything missing (sudo will ask for your password)"
    sudo pacman -S --needed --noconfirm "${available[@]}"
fi

# ------------------------------------------------------------------ build the shell
say "Building eclipsed and eclipse-launch"
cmake -S "$here/shell" -B "$here/shell/build" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$here/shell/build" -j"$(nproc)"
mkdir -p "$bin"
install -m755 "$here/shell/build/eclipsed" "$bin/eclipsed"
install -m755 "$here/shell/build/eclipse-launch" "$bin/eclipse-launch"
install -m755 "$here/bin/eclipse-switch" "$bin/eclipse-switch"
say "Installed to $bin"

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
cp -r "$here/dots/hypr" "$cfg/hypr.eclipse"
chmod +x "$cfg/hypr.eclipse/scripts/"*.sh
mkdir -p "$cfg/eclipse"
[ -f "$cfg/eclipse/eclipse.conf" ] || cp "$here/dots/eclipse/eclipse.conf" "$cfg/eclipse/eclipse.conf"
say "Eclipse config installed at ~/.config/hypr.eclipse"

# ------------------------------------------------------------------ Claude Code
if ! command -v claude >/dev/null && [ ! -x "$bin/claude" ]; then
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

cat <<EOF

Done.
  Active setup: $("$bin/eclipse-switch" | head -1 | sed 's/^Active: //')
  Switch any time, without logging out:
    eclipse-switch eclipse --now
    eclipse-switch $(ls -d "$cfg"/hypr.noctalia* "$cfg"/hypr.caelestia* "$cfg"/hypr.previous* 2>/dev/null | head -1 | sed 's#.*/hypr\.##') --now
  If ~/.local/bin isn't on your PATH, add it so eclipse-switch works in your terminal.
EOF
