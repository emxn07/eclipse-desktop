#!/usr/bin/env bash
# Serpantinum (github.com/ilyamiro/serpantinum) as another setup for eclipse-switch, on your own
# Eclipse keybinds.
#
#   ./install-serpantinum.sh                then:  eclipse-switch serpantinum --now
#   ./install-serpantinum.sh --no-packages  (back: eclipse-switch eclipse --now)
#
# What it does, and what it never does:
#   - installs the packages Serpantinum needs from Arch's own repos, except kitty (your terminal
#     stays yours) and Quickshell when one is there already (Caelestia's quickshell-git works for
#     both; Serpantinum's own package would replace it)
#   - downloads Serpantinum 2.2.10 and two of its helpers (core, gamma), checks them against the
#     checksums in Serpantinum's own Arch package, and puts them in ~/.local/share/serpantinum: no
#     system files, no D-Bus activation files (nothing can start its helpers outside it), and not
#     its audio engine (your sound is never rerouted) or its file manager
#   - keeps its colour generator off your other programs' configs (it would rewrite fastfetch, kitty
#     and cava on every theme change) and writes ~/.config/serpantinum/settings.json with its
#     theming of other programs off and your own idle times, not its own (it would suspend after
#     10 minutes)
#   - adds ~/.config/hypr.serpantinum, a one-file setup that loads your ~/.config/hypr.eclipse
#   It never overwrites a file it didn't make. If something is in the way it stops and says so,
#   before changing anything.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cfg="${XDG_CONFIG_HOME:-$HOME/.config}"
bin="$HOME/.local/bin"
share="$HOME/.local/share/serpantinum"
cache="${XDG_CACHE_HOME:-$HOME/.cache}/serpantinum-dl"
stamp="$(date +%Y%m%d-%H%M%S)"
marker="eclipse-serpantinum-profile"
wrapmark="eclipse-serpantinum-wrapper"

# The release and helpers, pinned, with the checksums from Serpantinum's packaging/aur/serpantinum/PKGBUILD
ver=2.2.10; corever=0.8.1; gammaver=0.7.0
gh=https://github.com/ilyamiro
files=(
    "serpantinum-$ver.tar.gz|$gh/serpantinum/archive/refs/tags/v$ver.tar.gz|63dde78567668c0882b6da28f5f310179f2ccb21991dbd136551c6ae473f08d6"
    "core-$corever.tar.gz|$gh/serpantinum-core/releases/download/v$corever/serpantinum-core-$corever-x86_64-linux.tar.gz|d230fd29e58396e9406cf688fefc848e75e1c0f2120cf92769ee875a4546db65"
    "gamma-$gammaver.tar.gz|$gh/serpantinum-gamma/releases/download/v$gammaver/serpantinum-gamma-$gammaver-x86_64-linux.tar.gz|942ba54eab4ad7fdce634e61b6c212bbfc14c2771115f4f1b2d370f32646ae04"
)

say()  { printf '\033[1;35m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m!!\033[0m  %s\n' "$*" >&2; }
die()  { printf '\033[1;31mxx\033[0m  %s\n' "$*" >&2; exit 1; }

packages=1
case "${1:-}" in
    -h|--help) sed -n '2,24p' "$0"; exit 0 ;;
    --no-packages) packages=0 ;;
    "") ;;
    *) die "Unknown option: $1" ;;
esac
[ "$(id -u)" -ne 0 ] || die "Run this as your normal user, not with sudo. It asks for your password when it needs it."
command -v pacman >/dev/null || die "This is for Arch Linux (pacman not found)."

# ------------------------------------------------------------------ checks (nothing changes yet)
[ -d "$cfg/hypr.eclipse" ] || die "No ~/.config/hypr.eclipse. Install Eclipse first (./install.sh)."
for f in bin/eclipse-serpantinum bin/eclipse-switch dots/hypr.serpantinum/hyprland.lua; do
    [ -f "$here/$f" ] || die "$f is missing from $here. Run this from your eclipse-desktop folder."
done
profile="$cfg/hypr.serpantinum"
if [ -L "$profile" ] || { [ -e "$profile" ] && [ ! -d "$profile" ]; }; then
    die "~/.config/hypr.serpantinum exists and isn't a folder. Nothing was changed. Move it away and run this again."
elif [ -d "$profile" ] && ! head -1 "$profile/hyprland.lua" 2>/dev/null | grep -q "$marker"; then
    die "~/.config/hypr.serpantinum already exists and this script didn't make it (Serpantinum's own config?). Nothing was changed. Keep it under another name, e.g.
       mv ~/.config/hypr.serpantinum ~/.config/hypr.serpantinum-old
   then run this again."
fi
for w in serpantinum serpantinumd; do
    if [ -e "$bin/$w" ] && ! grep -q "$wrapmark" "$bin/$w" 2>/dev/null; then
        die "$bin/$w exists and this script didn't make it. Nothing was changed. Move it away and run this again."
    fi
done
if pacman -Qq serpantinum >/dev/null 2>&1 || pacman -Qq serpantinum-git >/dev/null 2>&1; then
    die "Serpantinum's own package is installed. This setup runs its own copy from ~/.local/share instead; remove the package first (sudo pacman -R serpantinum) or keep using it as it is."
fi

# ------------------------------------------------------------------ packages
# Serpantinum's dependencies (its PKGBUILD), less kitty and quickshell (see above)
need=(zbar tesseract tesseract-data-eng wl-clipboard qt6-multimedia cliphist jq ddcutil bluez networkmanager
      matugen pipewire wireplumber pipewire-pulse pipewire-alsa libpulse python imagemagick file ffmpeg fastfetch
      grim playerctl satty xdg-desktop-portal-gtk power-profiles-daemon qt6-wayland qt6ct adwaita-icon-theme
      gpu-screen-recorder wf-recorder adw-gtk-theme ttf-iosevka-nerd curl pciutils)
command -v qs >/dev/null || command -v quickshell >/dev/null || need+=(quickshell)
missing=()
for p in "${need[@]}"; do pacman -Qq "$p" >/dev/null 2>&1 || missing+=("$p"); done
if [ "${#missing[@]}" -gt 0 ]; then
    if [ "$packages" -eq 1 ]; then
        say "Installing ${missing[*]} (sudo will ask for your password)"
        sudo pacman -S --needed "${missing[@]}"
    else
        warn "Not installed (--no-packages): ${missing[*]}. Serpantinum may look or work wrong without them:
       sudo pacman -S --needed ${missing[*]}"
    fi
else
    say "Every package Serpantinum needs is installed"
fi

# ------------------------------------------------------------------ Serpantinum itself, checked
mkdir -p "$cache"
for entry in "${files[@]}"; do
    IFS='|' read -r name url sum <<<"$entry"
    if [ ! -f "$cache/$name" ] || ! echo "$sum  $cache/$name" | sha256sum -c --quiet - 2>/dev/null; then
        say "Downloading $name"
        curl -fsSL --retry 2 -o "$cache/$name.part" "$url" || die "Couldn't download $url"
        mv "$cache/$name.part" "$cache/$name"
    fi
    echo "$sum  $cache/$name" | sha256sum -c --quiet - || die "$name doesn't match its checksum. Nothing was installed."
done
say "Downloads match Serpantinum's published checksums"

stage="$(mktemp -d "$cache/stage.XXXXXX")"
trap 'rm -rf "$stage"' EXIT
tar -xzf "$cache/serpantinum-$ver.tar.gz" -C "$stage"
mkdir -p "$stage/new/app" "$stage/new/usr/bin"
cp -a "$stage/serpantinum-$ver/"{bin,src,config,compositors,version.txt} "$stage/new/app/"
printf 'eclipse-desktop: install-serpantinum.sh\n' > "$stage/new/app/package-managed" # (no self-updates: this script does that)
for h in "core-$corever" "gamma-$gammaver"; do
    mkdir -p "$stage/$h"; tar -xzf "$cache/$h.tar.gz" -C "$stage/$h"
    install -m755 "$stage/$h"/usr/bin/* "$stage/new/usr/bin/"   # (only the programs: not their D-Bus activation files)
done
# Its colour generator (matugen) writes ~/.config/fastfetch, kitty and cava on every theme change,
# whatever its settings say: keep only its own colours file (an empty [templates] keeps matugen happy)
for t in "$stage/new/app/src/assets/matugen/config.toml" "$stage/new/app/src/assets/matugen/config-static.toml"; do
    [ -f "$t" ] || die "Serpantinum $ver has no ${t##*/} where expected. Nothing was installed."
    python3 -I - "$t" <<'PY'
import re, sys
p = sys.argv[1]
parts = re.split(r'(?m)^(?=\[)', open(p).read())
keep = "".join(s for s in parts if not re.match(r'\[templates\.(?!quickshell\])', s))
if not re.search(r'(?m)^\[templates', keep): keep += "\n[templates]\n"
open(p, "w").write(keep)
PY
    ! grep -qE '\.config/(fastfetch|kitty|cava)' "$t" || die "Couldn't keep Serpantinum off your other programs' configs. Nothing was installed."
done
chmod 755 "$stage/new/app/bin/"*
find "$stage/new/app/src" -type f \( -name '*.sh' -o -name '*.py' \) -exec chmod 755 {} +
rm -rf "$share.old"; [ -d "$share" ] && mv "$share" "$share.old"
mkdir -p "$(dirname "$share")"; mv "$stage/new" "$share"; rm -rf "$share.old"
say "Serpantinum $ver is in ~/.local/share/serpantinum"

# The two commands, with its helpers on PATH (for it alone)
mkdir -p "$bin"
for w in serpantinum serpantinumd; do
    cat > "$bin/$w" <<EOF
#!/bin/sh
# $wrapmark: Serpantinum's own $w, with its helpers (core, gamma) on PATH for it alone
export PATH="\$HOME/.local/share/serpantinum/usr/bin:\$PATH"
exec "\$HOME/.local/share/serpantinum/app/bin/$w" "\$@"
EOF
    chmod 755 "$bin/$w"
done

# ------------------------------------------------------------------ its settings: no theming of other programs, your idle times
conf="$cfg/eclipse/eclipse.conf"
mkdir -p "$cfg/serpantinum"
[ -f "$cfg/serpantinum/settings.json" ] &&
    cp -p "$cfg/serpantinum/settings.json" "$cfg/serpantinum/settings.json.before-eclipse-$stamp"
# Serpantinum's defaults, with any settings of yours on top, then the two changes below
python3 -I - "$share/app/config/serpantinum/settings.json" "$cfg/serpantinum/settings.json" "$conf" <<'PY'
import json, os, re, sys
defaults, dst, conf = sys.argv[1:4]
s = json.load(open(defaults))
def merge(base, mine):
    for k, v in mine.items():
        if isinstance(v, dict) and isinstance(base.get(k), dict): merge(base[k], v)
        else: base[k] = v
if os.path.exists(dst):
    try: merge(s, json.load(open(dst)))
    except ValueError: pass
# Eclipse's idle times (minutes; 0 = never), else Eclipse's own defaults
vals = {"idle_lock": 5, "idle_screen_off": 5.5, "idle_suspend": 0}
if os.path.exists(conf):
    for line in open(conf):
        m = re.match(r"\s*(idle_lock|idle_screen_off|idle_suspend)\s*=\s*([0-9.]+)\s*$", line)
        if m: vals[m.group(1)] = float(m.group(2))
theme = s.setdefault("theme", {})
theme["apps"] = []          # never recolour other programs (terminal, GTK, Qt, cava, fastfetch...)
acts = s.setdefault("idle", {}).setdefault("actions", {})
def act(key, minutes):
    a = acts.get(key)
    if not isinstance(a, dict): return
    a["enabled"] = minutes > 0
    if minutes > 0: a["timeout"] = int(minutes * 60)
act("lock", vals["idle_lock"])
act("dpms", vals["idle_screen_off"])
act("suspend", vals["idle_suspend"])
act("dim", max(0, vals["idle_lock"] - 1) if vals["idle_lock"] > 1 else 0)
json.dump(s, open(dst, "w"), indent=2)
PY
say "Serpantinum's settings: other programs' theming off, idle as in Eclipse (lock / screen off / suspend)"

# ------------------------------------------------------------------ the setup and the programs
mkdir -p "$profile"
install -m644 "$here/dots/hypr.serpantinum/hyprland.lua" "$profile/hyprland.lua"
install -m755 "$here/bin/eclipse-serpantinum" "$bin/eclipse-serpantinum"
install -m755 "$here/bin/eclipse-switch" "$bin/eclipse-switch"
say "Installed ~/.config/hypr.serpantinum, eclipse-serpantinum and eclipse-switch"

cat <<EOF

Done. Switch to Serpantinum now, windows staying open:
    eclipse-switch serpantinum --now
and back to Eclipse:
    eclipse-switch eclipse --now

  Your keys do the same jobs (SUPER: its launcher, SUPER + L: its lock screen...).
  Switching away stops all of it: its shell and helpers don't keep running.
EOF
true
