#!/usr/bin/env bash
# Caelestia's shell as another setup for eclipse-switch, on your own Eclipse keybinds.
#
#   ./install-caelestia.sh     then:  eclipse-switch caelestia --now   (back: eclipse-switch eclipse --now)
#
# What it does, and what it never does:
#   - installs the caelestia-shell and caelestia-cli packages (AUR) and nothing of the Caelestia
#     dotfiles: it never runs `caelestia install`, so your foot, fish, btop, GTK... configs stay
#   - turns off every theme target of Caelestia's CLI in ~/.config/caelestia/cli.json, so changing
#     the wallpaper or colour scheme never rewrites another program's files (gtk.css, thunar.css,
#     fuzzel.ini, htoprc...) or recolours your open terminals
#   - adds ~/.config/hypr.caelestia, a one-file setup that loads your ~/.config/hypr.eclipse
#   - installs eclipse-caelestia and the updated eclipse-switch to ~/.local/bin
#   It never overwrites a file it didn't make. If something is in the way it stops and says so,
#   before installing anything.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cfg="${XDG_CONFIG_HOME:-$HOME/.config}"
bin="$HOME/.local/bin"
stamp="$(date +%Y%m%d-%H%M%S)"
marker="eclipse-caelestia-profile"

say()  { printf '\033[1;35m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m!!\033[0m  %s\n' "$*" >&2; }
die()  { printf '\033[1;31mxx\033[0m  %s\n' "$*" >&2; exit 1; }

case "${1:-}" in -h|--help) sed -n '2,16p' "$0"; exit 0 ;; "") ;; *) die "Unknown option: $1" ;; esac
[ "$(id -u)" -ne 0 ] || die "Run this as your normal user, not with sudo. It asks for your password when it needs it."
command -v pacman >/dev/null || die "This is for Arch Linux (pacman not found)."

# ------------------------------------------------------------------ checks (nothing changes yet)
[ -d "$cfg/hypr.eclipse" ] || die "No ~/.config/hypr.eclipse. Install Eclipse first (./install.sh)."
for f in bin/eclipse-caelestia bin/eclipse-switch dots/hypr.caelestia/hyprland.lua; do
    [ -f "$here/$f" ] || die "$f is missing from $here. Run this from your eclipse-desktop folder."
done

profile="$cfg/hypr.caelestia"
if [ -L "$profile" ] || { [ -e "$profile" ] && [ ! -d "$profile" ]; }; then
    die "~/.config/hypr.caelestia exists and isn't a folder. Nothing was changed. Move it away (mv ~/.config/hypr.caelestia ~/.config/hypr.caelestia-old) and run this again."
elif [ -d "$profile" ] && ! head -1 "$profile/hyprland.lua" 2>/dev/null | grep -q "$marker"; then
    die "~/.config/hypr.caelestia already exists and this script didn't make it (an old Caelestia config?). Nothing was changed. Keep it under another name, e.g.
       mv ~/.config/hypr.caelestia ~/.config/hypr.caelestia-old
   then run this again. (Folders named hypr.<name> show up in eclipse-switch, so you can still switch to the old one.)"
fi

helper=""
for h in paru yay; do command -v "$h" >/dev/null && { helper="$h"; break; }; done

clijson="$cfg/caelestia/cli.json"
if [ -e "$clijson" ] && command -v jq >/dev/null && ! jq empty "$clijson" 2>/dev/null; then
    die "~/.config/caelestia/cli.json isn't valid JSON, so it can't be safely updated. Nothing was changed. Fix or move it, then run this again."
fi

# ------------------------------------------------------------------ packages
installed() { pacman -Qq "$1" >/dev/null 2>&1; }
missing=()
installed jq || missing+=(jq)
installed sndio || missing+=(sndio) # caelestia-shell's services plugin links libsndio.so.7, though the package doesn't say so
# (with its own AUR dependencies named too, so --rebuild below builds them fresh as well)
installed caelestia-shell || installed caelestia-shell-git || missing+=(caelestia-shell libcava qt6-m3shapes-git quickshell-git)
installed caelestia-cli   || installed caelestia-cli-git   || missing+=(caelestia-cli)
if [ "${#missing[@]}" -gt 0 ]; then
    [ -n "$helper" ] || die "Installing ${missing[*]} needs an AUR helper (paru or yay), and neither is installed. Nothing was changed. Install one, e.g.:
       sudo pacman -S --needed git base-devel && git clone https://aur.archlinux.org/yay-bin.git /tmp/yay-bin && (cd /tmp/yay-bin && makepkg -si)
   then run this again."
    before="$(pacman -Qq)"
    say "Installing ${missing[*]} with $helper"
    say "If it offers to remove or replace a package (Noctalia's noctalia-qs, say), answer N: Caelestia runs on it as it is."
    # No --noconfirm: anything that would remove a package asks first, and the default is No.
    # --rebuild: build them now. A copy left in the helper's cache from an earlier install can be
    # linked against libraries that have moved on since (sndio, Qt): then Caelestia won't start.
    "$helper" -S --needed --rebuild "${missing[@]}"
    gone="$(comm -23 <(printf '%s\n' "$before" | sort) <(pacman -Qq | sort) || true)"
    [ -z "$gone" ] || warn "These packages were removed while installing: $(echo $gone). Reinstall any you need (e.g. $helper -S $(echo $gone))."
else
    say "caelestia-shell and caelestia-cli are installed"
fi
command -v caelestia >/dev/null || die "The caelestia command isn't there after installing caelestia-cli. Check the install output above."
# Quickshell must be built against the Qt installed now; an AUR helper may reuse an older build
qs_pkg="$(pacman -Qq quickshell-git quickshell 2>/dev/null | head -1)"
if [ -n "$qs_pkg" ]; then
    built="$(pacman -Qi "$qs_pkg" | sed -n 's/^Build Date *: //p')"
    qt="$(pacman -Qi qt6-base 2>/dev/null | sed -n 's/^Install Date *: //p')"
    if [ -n "$built" ] && [ -n "$qt" ] && [ "$(date -d "$built" +%s)" -lt "$(date -d "$qt" +%s)" ]; then
        warn "$qs_pkg was built before your Qt was last updated, so Caelestia may crash or not start. Rebuild it:
       $helper -S --rebuild $qs_pkg"
    fi
fi

# ------------------------------------------------------------------ Caelestia's theming: off
targets='{"enableTerm":false,"enableHypr":false,"enableDiscord":false,"enableSpicetify":false,
          "enablePandora":false,"enableFuzzel":false,"enableBtop":false,"enableNvtop":false,
          "enableHtop":false,"enableGtk":false,"enableQt":false,"enableWarp":false,
          "enableChromium":false,"enableZed":false,"enableCava":false}'
if [ -e "$clijson" ] && ! jq empty "$clijson" 2>/dev/null; then
    die "~/.config/caelestia/cli.json isn't valid JSON, so it can't be safely updated. Fix or move it, then run this again."
fi
mkdir -p "$cfg/caelestia"
if [ ! -e "$clijson" ]; then
    jq -n --argjson off "$targets" '{theme: $off}' > "$clijson"
    say "Caelestia's theming of other programs is off (~/.config/caelestia/cli.json)"
elif jq -e --argjson off "$targets" '(.theme // {}) as $t | all($off | keys[]; $t[.] == false)' "$clijson" >/dev/null; then
    say "Caelestia's theming of other programs is already off"
else
    cp -p "$clijson" "$clijson.before-eclipse-$stamp"
    tmp="$(mktemp "$clijson.XXXXXX")"
    jq --argjson off "$targets" '.theme = ((.theme // {}) + $off)' "$clijson" > "$tmp" && mv "$tmp" "$clijson"
    say "Turned off Caelestia's theming of other programs in your cli.json (the old one: cli.json.before-eclipse-$stamp)"
fi
if jq -e '.theme.postHook // empty' "$clijson" >/dev/null; then
    warn "Your cli.json has a theme.postHook, which still runs on every colour change: $(jq -r .theme.postHook "$clijson")"
fi
[ -d "$cfg/caelestia/templates" ] && [ -n "$(ls -A "$cfg/caelestia/templates" 2>/dev/null)" ] &&
    say "Note: your ~/.config/caelestia/templates are still filled in, into ~/.local/state/caelestia/theme only"

# ------------------------------------------------------------------ the setup and the programs
mkdir -p "$profile"
if cmp -s "$here/dots/hypr.caelestia/hyprland.lua" "$profile/hyprland.lua"; then
    say "~/.config/hypr.caelestia is up to date"
else
    install -m644 "$here/dots/hypr.caelestia/hyprland.lua" "$profile/hyprland.lua"
    say "Installed ~/.config/hypr.caelestia (your Eclipse keybinds, Caelestia's shell)"
fi
mkdir -p "$bin"
install -m755 "$here/bin/eclipse-caelestia" "$bin/eclipse-caelestia"
install -m755 "$here/bin/eclipse-switch" "$bin/eclipse-switch"
say "Installed eclipse-caelestia and eclipse-switch to ~/.local/bin"

cat <<EOF

Done. Switch to Caelestia now, windows staying open:
    eclipse-switch caelestia --now
and back to Eclipse:
    eclipse-switch eclipse --now

  Your keys do the same jobs: SUPER opens Caelestia's launcher, SUPER + N its sidebar,
  SUPER + K its settings, CTRL + ALT + Delete its session menu, SUPER + L its lock screen,
  Print its area screenshot. SUPER + / and the rest stay Eclipse's.
  Caelestia looks for wallpapers in ~/Pictures/Wallpapers (pick one in its launcher).
EOF
case ":$PATH:" in *":$bin:"*) ;; *) echo "  Add ~/.local/bin to your PATH so 'eclipse-switch' works in a terminal." ;; esac
true
