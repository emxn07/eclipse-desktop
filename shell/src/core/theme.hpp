#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Colours and fonts.
//
// Everything is drawn from sixteen named colours. The names are Catppuccin's and are used
// as roles: `base` is the background of bars and panels, `text` what is written on it,
// `lavender` the accent that marks what is selected or active, and so on. A theme is a
// different set of sixteen values for the same roles, so no drawing code knows which theme
// is in use. apply() sets them from eclipse.conf (theme, theme_mode, accent, opacity, font).
namespace theme {

struct Color {
    double r, g, b, a;
};

constexpr Color hex(uint32_t rgb, double a = 1.0) {
    return {((rgb >> 16) & 0xff) / 255.0, ((rgb >> 8) & 0xff) / 255.0, (rgb & 0xff) / 255.0, a};
}
constexpr Color fade(Color c, double a) {
    c.a = a;
    return c;
}

// Catppuccin Mocha until apply() says otherwise.
inline Color base     = hex(0x1e1e2e); // backgrounds
inline Color mantle   = hex(0x181825);
inline Color crust    = hex(0x11111b); // the far end from `text`; written on top of an accent
inline Color surface0 = hex(0x313244); // a row under the pointer, borders
inline Color surface1 = hex(0x45475a); // slider tracks, stronger borders
inline Color overlay0 = hex(0x6c7086); // dim text, things switched off
inline Color subtext  = hex(0xa6adc8); // secondary text
inline Color text     = hex(0xcdd6f4);
inline Color lavender = hex(0xb4befe); // the accent
inline Color mauve    = hex(0xcba6f7);
inline Color blue     = hex(0x89b4fa);
inline Color teal     = hex(0x94e2d5);
inline Color green    = hex(0xa6e3a1); // good: connected, charged, done
inline Color yellow   = hex(0xf9e2af); // take note
inline Color peach    = hex(0xfab387);
inline Color red      = hex(0xf38ba8); // bad, urgent, destructive

inline double opacity = 0.94; // of bar, panel and popup backgrounds (eclipse.conf: opacity)
inline Color  panel() { return fade(base, opacity); }
inline double bar_opacity = 0.94; // of the bar's background (eclipse.conf: bar_opacity, else opacity)
inline Color  bar_bg() { return fade(base, bar_opacity); }

// "Family Size" strings for pango. The icon glyphs come from a Nerd Font whatever is set.
inline const char* font      = "JetBrainsMono Nerd Font 10";
inline const char* font_bold = "JetBrainsMono Nerd Font Bold 10";
inline const char* font_big  = "JetBrainsMono Nerd Font 13";

// Set all of the above from the loaded config. Config::load() calls this.
void apply();

// The values `theme = ...` accepts: the built-in themes, then "wallpaper".
std::vector<std::string> names();

// Carry the current colours to the rest of the desktop (eclipse.conf: theme_desktop). Only
// eclipsed calls this, after apply(). It writes, under ~/.config/eclipse/theme/:
//   colors.lua      read by the Hyprland config (borders, groups, background)
//   foot.ini        terminal colours, for foot.ini to include
//   gtk.css         GTK 3 / 4 and libadwaita colours (named colours and CSS variables)
//   eclipse.colors  a KDE colour scheme, for qtengine / qt6ct / qt5ct
// and sets the dark/light preference that GTK, libadwaita and Qt apps follow. Files are
// only rewritten when their contents change. Returns true if Hyprland's file changed (so
// the caller should ask Hyprland to reload).
bool export_desktop();
std::string export_dir();
// The colours conf/look.lua takes from colors.lua (borders, group tabs, the background), as one
// `hl.config({...})` for Hyprland's `eval`: they change live, without a config reload (which
// re-applies everything and made a wallpaper change stutter).
std::string hyprland_colors();
// eclipse.conf: theme_apps. On: GTK 3 and 4 (gtk.css), GTK 3's theme (adw-gtk3, if installed),
// qtengine and qt6ct/qt5ct are pointed at the palette files export_desktop() writes (gtk.css,
// eclipse.colors). Each file is first copied to NAME.before-eclipse (once). Off: those copies
// are put back. Safe to call again: what is already done is skipped. Returns what changed.
std::string link_apps(bool on);

// The wallpaper's own colour, saved by eclipsed whenever the wallpaper changes so that the
// launcher and lock screen (separate programs) can use it without looking at the picture.
void save_wallpaper_accent(const Color& c);
bool wallpaper_accent(Color& out);

} // namespace theme
