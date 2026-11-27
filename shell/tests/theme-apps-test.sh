#!/usr/bin/env bash
# theme_apps: GTK 3, GTK 4, GTK 3's theme and qtengine pointed at Eclipse's palette, and put
# back exactly as they were. Runs against a throwaway config folder; gsettings is a stand-in
# that only writes down what it was asked (the real one would change your desktop).
#   theme-apps-test.sh <build>
set -u
build="$(cd "${1:?usage: theme-apps-test.sh <build>}" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
fails=0
ok()   { printf '  \033[32mok\033[0m    %s\n' "$*"; }
bad()  { printf '  \033[31mFAIL\033[0m  %s\n' "$*"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

cfg="$work/config"
mkdir -p "$cfg/eclipse" "$cfg/gtk-3.0" "$cfg/gtk-4.0" "$cfg/qtengine" "$work/bin"
cat > "$work/bin/gsettings" <<'SH'
#!/bin/sh
echo "$*" >> "$GSETTINGS_LOG"
[ "$1" = get ] && echo "'catppuccin-mocha'"
exit 0
SH
chmod +x "$work/bin/gsettings"
export GSETTINGS_LOG="$work/gsettings.log" XDG_CONFIG_HOME="$cfg" PATH="$work/bin:$PATH"
printf 'theme = nord\ntheme_mode = dark\ntheme_apps = on\n' > "$cfg/eclipse/eclipse.conf"
# what a Caelestia-era setup leaves: colours of its own, imports, a copied theme, qtengine
printf '@define-color accent_color #9bd0cc;\n@define-color window_bg_color #0a0f0f;\n\n@import "thunar.css";\n@import '"'"'colors.css'"'"';\n' > "$cfg/gtk-3.0/gtk.css"
printf '.background { background-color: #1e1e2e; }\n' > "$cfg/gtk-4.0/gtk.css"
printf '[Settings]\ngtk-theme-name=catppuccin-mocha\ngtk-font-name=Noto Sans 10\n' > "$cfg/gtk-3.0/settings.ini"
printf '{\n    "theme": {\n        "colorScheme": "~/.config/qtengine/caelestia.colors",\n        "style": "Darkly"\n    }\n}\n' > "$cfg/qtengine/config.json"
for f in gtk-3.0/gtk.css gtk-4.0/gtk.css gtk-3.0/settings.ini qtengine/config.json; do cp "$cfg/$f" "$work/orig-$(echo $f | tr / _)"; done
same() { cmp -s "$cfg/$1" "$work/orig-$(echo $1 | tr / _)"; }

echo "theme_apps"
out="$("$build/tests/theme-apps" on)"
check "the palette files are written" '[ -s "$cfg/eclipse/theme/gtk.css" ] && [ -s "$cfg/eclipse/theme/eclipse.colors" ]'
check "  with the theme's colours (nord's base, #2e3440)" 'grep -q "window_bg_color #2e3440" "$cfg/eclipse/theme/gtk.css" && grep -q "BackgroundNormal=46,52,64" "$cfg/eclipse/theme/eclipse.colors"'
check "GTK 3's gtk.css imports it first, keeps your imports, drops the old colours" \
      'head -5 "$cfg/gtk-3.0/gtk.css" | grep -q "eclipse/theme/gtk.css" && grep -q "@import \"thunar.css\"" "$cfg/gtk-3.0/gtk.css" && ! grep -q 9bd0cc "$cfg/gtk-3.0/gtk.css"'
check "GTK 4's gtk.css imports it, the copied theme set aside" 'grep -q "eclipse/theme/gtk.css" "$cfg/gtk-4.0/gtk.css" && ! grep -q 1e1e2e "$cfg/gtk-4.0/gtk.css"'
check "qtengine reads eclipse.colors, its other settings kept" \
      'grep -q "\"colorScheme\": \"$cfg/eclipse/theme/eclipse.colors\"" "$cfg/qtengine/config.json" && grep -q Darkly "$cfg/qtengine/config.json"'
if [ -d /usr/share/themes/adw-gtk3 ] || [ -d "$HOME/.local/share/themes/adw-gtk3" ]; then
    check "GTK 3's theme becomes adw-gtk3-dark (gsettings and settings.ini)" \
          'grep -q "set org.gnome.desktop.interface gtk-theme adw-gtk3-dark" "$GSETTINGS_LOG" && grep -q "^gtk-theme-name=adw-gtk3-dark" "$cfg/gtk-3.0/settings.ini" && grep -q "^gtk-font-name=Noto Sans 10" "$cfg/gtk-3.0/settings.ini"'
fi
check "every file changed has its backup" 'for f in gtk-3.0/gtk.css gtk-4.0/gtk.css qtengine/config.json; do [ -f "$cfg/$f.before-eclipse" ] || exit 1; done'
again="$("$build/tests/theme-apps" on)"
check "on again changes nothing ($again)" '[ -z "$again" ]'

out="$("$build/tests/theme-apps" off)"
check "off puts every file back exactly" 'same gtk-3.0/gtk.css && same gtk-4.0/gtk.css && same gtk-3.0/settings.ini && same qtengine/config.json'
check "  the backups are gone" '! ls "$cfg"/*/*.before-eclipse > /dev/null 2>&1'
check "  and GTK 3's theme goes back to what it was" 'tail -1 "$GSETTINGS_LOG" | grep -q "gtk-theme catppuccin-mocha"'

rm "$cfg/gtk-4.0/gtk.css"
"$build/tests/theme-apps" on > /dev/null
check "with no gtk.css at all, one is made" 'grep -q "eclipse/theme/gtk.css" "$cfg/gtk-4.0/gtk.css"'
"$build/tests/theme-apps" off > /dev/null
check "  and off removes it again" '[ ! -e "$cfg/gtk-4.0/gtk.css" ]'

[ "$fails" -eq 0 ] && echo "all passed" || echo "$fails failed"
exit "$fails"
