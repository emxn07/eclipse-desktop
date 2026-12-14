#include "theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <unistd.h>

#include "config.hpp"
#include "util.hpp"

namespace theme {

namespace {

enum { BASE, MANTLE, CRUST, SURFACE0, SURFACE1, OVERLAY0, SUBTEXT, TEXT, LAVENDER, MAUVE, BLUE, TEAL, GREEN, YELLOW, PEACH, RED, N };

struct Builtin {
    const char* name;
    uint32_t    dark[N];
    uint32_t    light[N]; // all zero: this theme has no light variant of its own; one is derived from its accent
};

// In the order of the enum above. Where a theme has fewer shades than we have roles, the
// nearest of its own colours stands in (noted per theme).
const Builtin BUILTIN[] = {
    {"catppuccin", // Mocha and Latte
     {0x1e1e2e, 0x181825, 0x11111b, 0x313244, 0x45475a, 0x6c7086, 0xa6adc8, 0xcdd6f4, 0xb4befe, 0xcba6f7, 0x89b4fa, 0x94e2d5, 0xa6e3a1, 0xf9e2af, 0xfab387, 0xf38ba8},
     {0xeff1f5, 0xe6e9ef, 0xdce0e8, 0xccd0da, 0xbcc0cc, 0x9ca0b0, 0x6c6f85, 0x4c4f69, 0x7287fd, 0x8839ef, 0x1e66f5, 0x179299, 0x40a02b, 0xdf8e1d, 0xfe640b, 0xd20f39}},
    {"tokyo-night", // Night and Day; the two shades beyond the background are ours
     {0x1a1b26, 0x16161e, 0x13131a, 0x292e42, 0x414868, 0x565f89, 0xa9b1d6, 0xc0caf5, 0x7aa2f7, 0xbb9af7, 0x7dcfff, 0x73daca, 0x9ece6a, 0xe0af68, 0xff9e64, 0xf7768e},
     {0xe1e2e7, 0xd5d6db, 0xf0f0f4, 0xc4c8da, 0xa8aecb, 0x848cb5, 0x6172b0, 0x3760bf, 0x2e7de9, 0x9854f1, 0x007197, 0x118c74, 0x587539, 0x8c6c3e, 0xb15c00, 0xf52a65}},
    {"gruvbox", // dark and light, medium contrast; the accent is its yellow
     {0x282828, 0x1d2021, 0x141617, 0x3c3836, 0x504945, 0x928374, 0xa89984, 0xebdbb2, 0xfabd2f, 0xd3869b, 0x83a598, 0x8ec07c, 0xb8bb26, 0xd79921, 0xfe8019, 0xfb4934},
     {0xfbf1c7, 0xf2e5bc, 0xf9f5d7, 0xebdbb2, 0xd5c4a1, 0x928374, 0x7c6f64, 0x3c3836, 0xb57614, 0x8f3f71, 0x076678, 0x427b58, 0x79740e, 0xd79921, 0xaf3a03, 0x9d0006}},
    {"nord", // Polar Night with Frost and Aurora; the light variant puts Snow Storm behind darker accents (ours)
     {0x2e3440, 0x272c36, 0x20242c, 0x3b4252, 0x434c5e, 0x616e88, 0xd8dee9, 0xeceff4, 0x88c0d0, 0xb48ead, 0x81a1c1, 0x8fbcbb, 0xa3be8c, 0xebcb8b, 0xd08770, 0xbf616a},
     {0xeceff4, 0xe5e9f0, 0xf6f8fb, 0xd8dee9, 0xc5cedd, 0x8792a6, 0x4c566a, 0x2e3440, 0x5e81ac, 0x94628c, 0x4f7396, 0x4b8f8c, 0x66894f, 0xa9832b, 0xb5654b, 0xbf616a}},
    {"dracula", // its cyan serves as both blue and teal; no official light variant
     {0x282a36, 0x21222c, 0x191a21, 0x383a4a, 0x44475a, 0x6272a4, 0xbfc0d0, 0xf8f8f2, 0xbd93f9, 0xff79c6, 0x8be9fd, 0x8be9fd, 0x50fa7b, 0xf1fa8c, 0xffb86c, 0xff5555},
     {}},
};

// ---------------------------------------------------------------- colour arithmetic
void to_hsl(const Color& c, double& h, double& s, double& l) {
    const double mx = std::max({c.r, c.g, c.b}), mn = std::min({c.r, c.g, c.b}), d = mx - mn;
    l = (mx + mn) / 2;
    s = d == 0 ? 0 : d / (1 - std::fabs(2 * l - 1));
    h = d == 0 ? 0 : mx == c.r ? std::fmod((c.g - c.b) / d + 6, 6) : mx == c.g ? (c.b - c.r) / d + 2 : (c.r - c.g) / d + 4;
    h *= 60;
}
Color hsl(double h, double s, double l) {
    h              = std::fmod(std::fmod(h, 360) + 360, 360);
    const double c = (1 - std::fabs(2 * l - 1)) * s, x = c * (1 - std::fabs(std::fmod(h / 60, 2) - 1)), m = l - c / 2;
    double       r = 0, g = 0, b = 0;
    switch ((int)(h / 60)) {
        case 0: r = c, g = x; break;
        case 1: r = x, g = c; break;
        case 2: g = c, b = x; break;
        case 3: g = x, b = c; break;
        case 4: r = x, b = c; break;
        default: r = c, b = x; break;
    }
    return {r + m, g + m, b + m, 1.0};
}

// An accent that reads well as text and as a filled pill on this kind of background.
Color tune_accent(const Color& c, bool dark) {
    double h, s, l;
    to_hsl(c, h, s, l);
    s = std::clamp(s, 0.45, 0.85);
    l = dark ? std::clamp(l, 0.72, 0.82) : std::clamp(l, 0.36, 0.48);
    return hsl(h, s, l);
}

// A whole palette around one colour: backgrounds and text carry a little of its hue, the
// accent is the colour itself, and the status colours keep the hues people expect of them.
void generate(const Color& seed, bool dark, Color out[N]) {
    double h, s, l;
    to_hsl(seed, h, s, l);
    const double tint = std::min(s, 0.6) * 0.32; // a grey seed gives grey neutrals
    auto shade = [&](double lightness, double k = 1.0) { return hsl(h, tint * k, lightness); };
    if (dark) {
        out[BASE] = shade(0.115), out[MANTLE] = shade(0.09), out[CRUST] = shade(0.065);
        out[SURFACE0] = shade(0.19), out[SURFACE1] = shade(0.27), out[OVERLAY0] = shade(0.47, 0.7);
        out[SUBTEXT] = shade(0.72, 0.8), out[TEXT] = shade(0.90, 1.2);
    } else {
        out[BASE] = shade(0.955), out[MANTLE] = shade(0.925), out[CRUST] = shade(0.975);
        out[SURFACE0] = shade(0.87), out[SURFACE1] = shade(0.80), out[OVERLAY0] = shade(0.58, 0.7);
        out[SUBTEXT] = shade(0.40, 0.8), out[TEXT] = shade(0.20, 1.2);
    }
    out[LAVENDER]   = tune_accent(seed, dark);
    const double al = dark ? 0.75 : 0.42, as = dark ? 0.62 : 0.68;
    out[MAUVE]      = hsl(h + 38, as, al);
    out[BLUE] = hsl(214, as + 0.1, al), out[TEAL] = hsl(172, as - 0.12, dark ? 0.70 : 0.36);
    out[GREEN] = hsl(118, as - 0.14, dark ? 0.72 : 0.36), out[YELLOW] = hsl(42, as + 0.15, dark ? 0.76 : 0.42);
    out[PEACH] = hsl(22, as + 0.2, dark ? 0.74 : 0.45), out[RED] = hsl(348, as + 0.15, dark ? 0.74 : 0.46);
}

bool parse_hex(const std::string& s, Color& out) {
    if (s.size() != 7 || s[0] != '#') return false;
    char* end = nullptr;
    long  v   = strtol(s.c_str() + 1, &end, 16);
    if (*end) return false;
    out = hex((uint32_t)v);
    return true;
}

std::string accent_file() { return util::env_or("XDG_CACHE_HOME", util::home() + "/.cache") + "/eclipse/wallpaper-accent"; }

// pango font strings must outlive every use of the pointers handed out
std::string g_font, g_bold, g_big;

} // namespace

std::vector<std::string> names() {
    std::vector<std::string> out;
    for (auto& b : BUILTIN) out.push_back(b.name);
    out.push_back("wallpaper");
    return out;
}

void save_wallpaper_accent(const Color& c) {
    const std::string path = accent_file();
    std::error_code   ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    char line[16];
    snprintf(line, sizeof line, "#%02x%02x%02x\n", (int)std::lround(c.r * 255), (int)std::lround(c.g * 255), (int)std::lround(c.b * 255));
    if (auto old = util::read_file(path); old && *old == line) return; // unchanged: don't touch the file
    std::ofstream(path + ".tmp") << line;
    rename((path + ".tmp").c_str(), path.c_str());
}

bool wallpaper_accent(Color& out) {
    auto text = util::read_file(accent_file());
    return text && parse_hex(util::trim(*text), out);
}

std::string export_dir() { return util::env_or("XDG_CONFIG_HOME", util::home() + "/.config") + "/eclipse/theme"; }

namespace {

std::string hex6(const Color& c) {
    char buf[8];
    snprintf(buf, sizeof buf, "%02x%02x%02x", (int)std::lround(std::clamp(c.r, 0.0, 1.0) * 255),
             (int)std::lround(std::clamp(c.g, 0.0, 1.0) * 255), (int)std::lround(std::clamp(c.b, 0.0, 1.0) * 255));
    return buf;
}

Color mix(const Color& a, const Color& b, double t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0};
}

// Write only when the contents differ: every program that watches these files stays asleep otherwise.
bool write_if_changed(const std::string& path, const std::string& text) {
    if (auto old = util::read_file(path); old && *old == text) return false;
    std::ofstream(path + ".tmp") << text;
    return rename((path + ".tmp").c_str(), path.c_str()) == 0;
}

std::string g_last_mode; // the colour-scheme preference we last set, so it is only changed on a real change

// ---- theme_apps: pointing GTK and Qt at the palette files
std::string cfg_home() { return util::env_or("XDG_CONFIG_HOME", util::home() + "/.config"); }
const char* MARK   = "/* eclipse: theme_apps */";
const char* ABSENT = "eclipse: there was no file here\n"; // a backup of nothing: restoring deletes the file

bool adw_gtk3_installed() {
    for (auto dir : {std::string("/usr/share/themes/adw-gtk3"), util::home() + "/.local/share/themes/adw-gtk3",
                     util::home() + "/.themes/adw-gtk3"})
        if (std::filesystem::is_directory(dir)) return true;
    return false;
}

// NAME.before-eclipse, once: the file as it was before Eclipse first changed it
void back_up(const std::string& path) {
    const std::string bak = path + ".before-eclipse";
    if (std::filesystem::exists(bak)) return;
    if (auto old = util::read_file(path)) std::ofstream(bak) << *old;
    else std::ofstream(bak) << ABSENT;
}
// Put the backup back (deleting the file if there was none), and forget it
bool restore(const std::string& path) {
    const std::string bak = path + ".before-eclipse";
    auto              old = util::read_file(bak);
    if (!old) return false;
    if (*old == ABSENT) unlink(path.c_str());
    else std::ofstream(path) << *old;
    unlink(bak.c_str());
    return true;
}
// Replace `key=...` in an ini-style file (adding it under [section] if missing)
std::string ini_set(const std::string& text, const std::string& section, const std::string& key, const std::string& value) {
    std::istringstream in(text);
    std::string        out, line, cur;
    bool               done = false, saw_section = false;
    while (std::getline(in, line)) {
        const std::string t = util::trim(line);
        if (!t.empty() && t[0] == '[') {
            if (cur == section && !done) out += key + "=" + value + "\n", done = true;
            cur = t.substr(1, t.find(']') - 1);
            if (cur == section) saw_section = true;
        } else if (cur == section && !done && t.rfind(key + "=", 0) == 0) {
            out += key + "=" + value + "\n";
            done = true;
            continue;
        }
        out += line + "\n";
    }
    if (!done) out += (saw_section ? "" : "[" + section + "]\n") + key + "=" + value + "\n";
    return out;
}

void set_gtk3_theme(const std::string& name) {
    util::spawn("gsettings set org.gnome.desktop.interface gtk-theme " + name);
    const std::string ini = cfg_home() + "/gtk-3.0/settings.ini";
    if (auto text = util::read_file(ini)) {
        const std::string now = ini_set(*text, "Settings", "gtk-theme-name", name);
        if (now != *text) write_if_changed(ini, now);
    }
}

} // namespace

bool export_desktop() {
    const Config& c = config();
    if (c.theme_desktop == "off") return false;
    const std::string dir = export_dir();
    std::error_code   ec;
    std::filesystem::create_directories(dir, ec);
    const std::string head = "-- Written by eclipsed from eclipse.conf (theme = " + c.theme + ", " + c.theme_mode +
                             "). Changes here are overwritten; set theme_desktop = off to stop.\n";

    // ---- Hyprland: the same role names conf/colors.lua has always had
    std::string lua = head + "return {\n";
    const std::pair<const char*, Color> roles[] = {
        {"base", base},         {"mantle", mantle},     {"crust", crust}, {"surface0", surface0}, {"surface1", surface1},
        {"overlay0", overlay0}, {"text", text},         {"subtext", subtext}, {"lavender", lavender}, {"mauve", mauve},
        {"blue", blue},         {"teal", teal},         {"green", green}, {"yellow", yellow},       {"peach", peach},
        {"red", red},
    };
    for (auto& [name, col] : roles) lua += "    " + std::string(name) + std::string(9 - strlen(name), ' ') + "= \"" + hex6(col) + "\",\n";
    lua += "}\n";
    const bool hypr_changed = write_if_changed(dir + "/colors.lua", lua);

    // ---- foot: both its colour sections, so foot's own dark/light switching works too
    const bool dark = c.theme_mode != "light";
    std::string ini = "# Written by eclipsed (theme = " + c.theme + "). In ~/.config/foot/foot.ini, as the first line:\n"
                      "#     include=" + dir + "/foot.ini\n# Settings after that line still win.\n\n";
    ini += std::string("[main]\ninitial-color-theme=") + (dark ? "dark" : "light") + "\n\n";
    for (const char* section : {"colors-dark", "colors-light"}) {
        // the section that matches the current mode gets the palette; the other one too, so
        // switching foot's own theme never lands on foot's built-in colours
        const Color fg = text, bg = base;
        const Color normal[8] = {dark ? surface1 : subtext, red, green, yellow, blue, mauve, teal, dark ? subtext : surface1};
        ini += "[" + std::string(section) + "]\nforeground=" + hex6(fg) + "\nbackground=" + hex6(bg) + "\n";
        ini += "selection-foreground=" + hex6(text) + "\nselection-background=" + hex6(surface1) + "\n";
        ini += "cursor=" + hex6(base) + " " + hex6(lavender) + "\n";
        for (int i = 0; i < 8; i++) ini += "regular" + std::to_string(i) + "=" + hex6(normal[i]) + "\n";
        for (int i = 0; i < 8; i++) ini += "bright" + std::to_string(i) + "=" + hex6(mix(normal[i], dark ? Color{1, 1, 1, 1} : Color{0, 0, 0, 1}, 0.15)) + "\n";
        ini += "\n";
    }
    write_if_changed(dir + "/foot.ini", ini);

    // ---- GTK 3 and 4: the named colours libadwaita (and adw-gtk3) draw with, plus the classic
    // GTK 3 ones. Used once theme_apps = on points ~/.config/gtk-{3,4}.0/gtk.css here.
    auto css_color = [](const char* name, const Color& col) { return "@define-color " + std::string(name) + " #" + hex6(col) + ";\n"; };
    std::string css   = "/* Written by eclipsed (theme = " + c.theme + ", " + c.theme_mode + "). Changes here are overwritten. */\n";
    const std::pair<const char*, Color> gtk[] = {
        {"accent_color", lavender},       {"accent_bg_color", lavender},     {"accent_fg_color", crust},
        {"destructive_color", red},       {"destructive_bg_color", red},     {"destructive_fg_color", crust},
        {"success_color", green},         {"success_bg_color", green},       {"success_fg_color", crust},
        {"warning_color", yellow},        {"warning_bg_color", yellow},      {"warning_fg_color", crust},
        {"error_color", red},             {"error_bg_color", red},           {"error_fg_color", crust},
        {"window_bg_color", base},        {"window_fg_color", text},
        {"view_bg_color", dark ? mantle : base}, {"view_fg_color", text},
        {"headerbar_bg_color", mantle},   {"headerbar_fg_color", text},      {"headerbar_border_color", text},
        {"headerbar_backdrop_color", base},
        {"sidebar_bg_color", mantle},     {"sidebar_fg_color", text},        {"sidebar_backdrop_color", base},
        {"secondary_sidebar_bg_color", base}, {"secondary_sidebar_fg_color", text},
        {"card_bg_color", mix(base, surface0, 0.6)}, {"card_fg_color", text},
        {"dialog_bg_color", base},        {"dialog_fg_color", text},
        {"popover_bg_color", mantle},     {"popover_fg_color", text},
        {"thumbnail_bg_color", surface0}, {"thumbnail_fg_color", text},
        // classic GTK 3 names
        {"theme_bg_color", base},         {"theme_fg_color", text},          {"theme_base_color", dark ? mantle : base},
        {"theme_text_color", text},       {"theme_selected_bg_color", lavender}, {"theme_selected_fg_color", crust},
        {"insensitive_bg_color", mantle}, {"insensitive_fg_color", overlay0}, {"insensitive_base_color", mantle},
        {"theme_unfocused_bg_color", base}, {"theme_unfocused_fg_color", subtext}, {"theme_unfocused_base_color", mantle},
        {"theme_unfocused_text_color", subtext}, {"theme_unfocused_selected_bg_color", surface1},
        {"theme_unfocused_selected_fg_color", text}, {"borders", surface0}, {"unfocused_borders", surface0},
    };
    for (auto& [name, col] : gtk) css += css_color(name, col);
    // GTK 4.16 and later, and libadwaita, read the same colours as CSS variables
    css += ":root {\n";
    for (auto& [name, col] : gtk) {
        std::string var = name;
        if (var.rfind("theme_", 0) == 0 || var.rfind("insensitive_", 0) == 0 || var == "borders" || var == "unfocused_borders") continue;
        std::replace(var.begin(), var.end(), '_', '-');
        css += "    --" + var + ": #" + hex6(col) + ";\n";
    }
    css += std::string("    --shade-color: ") + (dark ? "rgb(0 0 0 / 36%)" : "rgb(0 0 0 / 7%)") + ";\n";
    css += std::string("    --scrollbar-outline-color: ") + (dark ? "rgb(0 0 0 / 50%)" : "#" + hex6(base)) + ";\n}\n";
    css += "@define-color shade_color " + std::string(dark ? "rgba(0,0,0,0.36)" : "rgba(0,0,0,0.07)") + ";\n";
    css += "@define-color headerbar_shade_color @shade_color;\n@define-color card_shade_color @shade_color;\n"
           "@define-color popover_shade_color @shade_color;\n@define-color sidebar_shade_color @shade_color;\n"
           "@define-color scrollbar_outline_color " + std::string(dark ? "rgba(0,0,0,0.5)" : "#" + hex6(base)) + ";\n";
    write_if_changed(dir + "/gtk.css", css);

    // ---- Qt: a KDE colour scheme, which qtengine, qt6ct and KDE's own apps all read
    auto rgb = [](const Color& col) {
        char b[24];
        snprintf(b, sizeof b, "%d,%d,%d", (int)std::lround(std::clamp(col.r, 0.0, 1.0) * 255),
                 (int)std::lround(std::clamp(col.g, 0.0, 1.0) * 255), (int)std::lround(std::clamp(col.b, 0.0, 1.0) * 255));
        return std::string(b);
    };
    auto group = [&](const char* name, const Color& bg, const Color& alt, const Color& fg) {
        return "[Colors:" + std::string(name) + "]\nBackgroundNormal=" + rgb(bg) + "\nBackgroundAlternate=" + rgb(alt) +
               "\nForegroundNormal=" + rgb(fg) + "\nForegroundInactive=" + rgb(subtext) + "\nForegroundActive=" + rgb(lavender) +
               "\nForegroundLink=" + rgb(blue) + "\nForegroundVisited=" + rgb(mauve) + "\nForegroundNegative=" + rgb(red) +
               "\nForegroundNeutral=" + rgb(yellow) + "\nForegroundPositive=" + rgb(green) + "\nDecorationFocus=" + rgb(lavender) +
               "\nDecorationHover=" + rgb(lavender) + "\n\n";
    };
    std::string kde = "# Written by eclipsed (theme = " + c.theme + ", " + c.theme_mode + "). Changes here are overwritten.\n"
                      "[General]\nColorScheme=Eclipse\nName=Eclipse\n\n";
    kde += group("Window", base, mantle, text);
    kde += group("View", dark ? mantle : base, base, text);
    kde += group("Button", surface0, base, text);
    kde += group("Header", mantle, base, text);
    kde += group("Tooltip", mantle, base, text);
    kde += group("Complementary", crust, mantle, text);
    // selected things: the accent with dark text on it
    kde += "[Colors:Selection]\nBackgroundNormal=" + rgb(lavender) + "\nBackgroundAlternate=" + rgb(mauve) +
           "\nForegroundNormal=" + rgb(crust) + "\nForegroundInactive=" + rgb(surface0) + "\nForegroundActive=" + rgb(crust) +
           "\nForegroundLink=" + rgb(crust) + "\nForegroundVisited=" + rgb(crust) + "\nForegroundNegative=" + rgb(red) +
           "\nForegroundNeutral=" + rgb(yellow) + "\nForegroundPositive=" + rgb(green) + "\nDecorationFocus=" + rgb(lavender) +
           "\nDecorationHover=" + rgb(lavender) + "\n\n";
    kde += "[WM]\nactiveBackground=" + rgb(mantle) + "\nactiveForeground=" + rgb(text) + "\ninactiveBackground=" + rgb(base) +
           "\ninactiveForeground=" + rgb(subtext) + "\n";
    write_if_changed(dir + "/eclipse.colors", kde);

    // ---- apps: the freedesktop dark/light preference (GTK, libadwaita, Qt through the portal)
    const std::string mode = dark ? "prefer-dark" : "prefer-light";
    if (mode != g_last_mode) {
        g_last_mode = mode;
        util::spawn("gsettings set org.gnome.desktop.interface color-scheme " + mode);
        // GTK 3's theme follows dark/light, but only once link_apps() has saved what it was
        // (before that, this would change it first and the saved copy would be ours)
        if (c.theme_apps == "on" && std::filesystem::exists(dir + "/gtk-theme.before-eclipse"))
            set_gtk3_theme(dark ? "adw-gtk3-dark" : "adw-gtk3");
    }
    return hypr_changed;
}

std::string hyprland_colors() {
    auto rgba = [](const Color& c, const char* alpha = "ff") { return "\"rgba(" + hex6(c) + alpha + ")\""; };
    const std::string active   = "{ colors = { " + rgba(lavender) + ", " + rgba(mauve) + " }, angle = 45 }";
    const std::string inactive = rgba(surface0, "cc");
    return "hl.config({ general = { col = { active_border = " + active + ", inactive_border = " + inactive + " } }, "
           "group = { col = { border_active = " + active + ", border_inactive = " + inactive +
           ", border_locked_active = " + active + ", border_locked_inactive = " + inactive + " }, "
           "groupbar = { text_color = " + rgba(crust) + ", col = { active = " + rgba(lavender, "d4") +
           ", inactive = " + rgba(surface1, "d4") + ", locked_active = " + rgba(mauve, "d4") +
           ", locked_inactive = " + rgba(surface0, "d4") + " } } }, misc = { background_color = " + rgba(crust) + " } })";
}

std::string link_apps(bool on) {
    const std::string dir = export_dir(), home = cfg_home();
    std::vector<std::string> done;
    std::error_code          ec;
    // GTK 3 and 4: gtk.css imports ours. GTK 3 keeps your other imports (after ours); its
    // @define-color lines and rules, and all of GTK 4's (often a whole copied theme, whose fixed
    // colours would hide the palette), stay in the backup.
    for (const char* v : {"3.0", "4.0"}) {
        const std::string path = home + "/gtk-" + v + "/gtk.css";
        auto              now  = util::read_file(path);
        if (on) {
            if (now && now->find(MARK) != std::string::npos) continue; // already
            back_up(path);
            std::string css = std::string(MARK) + "\n/* Eclipse's colours (eclipse.conf: theme_apps = on). What was here is in gtk.css.before-eclipse,\n"
                                                  "   and comes back with theme_apps = off. Your own rules can go at the end. */\n"
                                                  "@import url(\"file://" + dir + "/gtk.css\");\n";
            if (now && std::string(v) == "3.0") {
                std::istringstream in(*now);
                for (std::string line; std::getline(in, line);)
                    if (util::trim(line).rfind("@import", 0) == 0) css += util::trim(line) + "\n";
            }
            std::filesystem::create_directories(home + "/gtk-" + v, ec);
            std::ofstream(path) << css;
            done.push_back("gtk-" + std::string(v) + "/gtk.css");
        } else if (restore(path)) {
            done.push_back("gtk-" + std::string(v) + "/gtk.css restored");
        }
    }
    // GTK 3's theme: adw-gtk3 draws with the named colours (most others have them baked in)
    const std::string theme_bak = dir + "/gtk-theme.before-eclipse";
    if (on && adw_gtk3_installed()) {
        if (!std::filesystem::exists(theme_bak)) {
            std::string was = util::trim(util::capture("gsettings get org.gnome.desktop.interface gtk-theme 2>/dev/null").value_or(""));
            if (was.size() >= 2 && was.front() == '\'') was = was.substr(1, was.size() - 2);
            std::ofstream(theme_bak) << was << "\n";
            back_up(home + "/gtk-3.0/settings.ini");
            set_gtk3_theme(config().theme_mode == "light" ? "adw-gtk3" : "adw-gtk3-dark");
            done.push_back("GTK 3 theme adw-gtk3 (was " + (was.empty() ? std::string("unset") : was) + ")");
        }
    } else if (!on) {
        if (auto was = util::read_file(theme_bak)) {
            const std::string name = util::trim(*was);
            if (!name.empty()) util::spawn("gsettings set org.gnome.desktop.interface gtk-theme " + name);
            restore(home + "/gtk-3.0/settings.ini");
            unlink(theme_bak.c_str());
            done.push_back("GTK 3 theme back to " + name);
        }
    }
    // Qt: qtengine's colour scheme, and qt6ct's / qt5ct's
    const std::string scheme = dir + "/eclipse.colors";
    const std::string qte    = home + "/qtengine/config.json";
    if (std::filesystem::exists(qte) || std::filesystem::exists(qte + ".before-eclipse")) {
        if (on) {
            try {
                auto j = nlohmann::json::parse(util::read_file(qte).value_or("{}"));
                if (j["theme"].value("colorScheme", "") != scheme) {
                    back_up(qte);
                    j["theme"]["colorScheme"] = scheme;
                    std::ofstream(qte) << j.dump(4) << "\n";
                    done.push_back("qtengine");
                }
            } catch (...) {
                done.push_back("qtengine: config.json unreadable, left alone");
            }
        } else if (restore(qte)) {
            done.push_back("qtengine restored");
        }
    }
    for (const char* ct : {"qt6ct", "qt5ct"}) {
        const std::string path = home + "/" + ct + "/" + ct + ".conf";
        if (on) {
            auto text = util::read_file(path);
            if (!text || text->find("color_scheme_path=" + scheme) != std::string::npos) continue;
            back_up(path);
            std::ofstream(path) << ini_set(ini_set(*text, "Appearance", "color_scheme_path", scheme), "Appearance", "custom_palette", "true");
            done.push_back(ct);
        } else if (restore(path)) {
            done.push_back(std::string(ct) + " restored");
        }
    }
    std::string report;
    for (auto& d : done) report += (report.empty() ? "" : ", ") + d;
    return report;
}

void apply() {
    const Config& c    = config();
    const bool    dark = c.theme_mode != "light";
    Color         set[N];

    Color from_wallpaper;
    const bool have_wallpaper = wallpaper_accent(from_wallpaper);
    const Builtin* chosen = nullptr;
    for (auto& b : BUILTIN)
        if (c.theme == b.name) chosen = &b;
    if (c.theme == "wallpaper" && have_wallpaper) {
        generate(from_wallpaper, dark, set);
    } else {
        if (!chosen) {
            if (c.theme != "wallpaper") fprintf(stderr, "eclipse: no theme called `%s`; using catppuccin\n", c.theme.c_str());
            chosen = &BUILTIN[0]; // also: theme = wallpaper before any wallpaper has been seen
        }
        if (dark || chosen->light[BASE]) {
            for (int i = 0; i < N; i++) set[i] = hex(dark ? chosen->dark[i] : chosen->light[i]);
        } else { // no light variant of its own: build one around its accent, keeping its other accents' hues
            generate(hex(chosen->dark[LAVENDER]), false, set);
        }
    }

    Color fixed;
    if (c.accent == "wallpaper" && have_wallpaper) set[LAVENDER] = tune_accent(from_wallpaper, dark);
    else if (parse_hex(c.accent, fixed)) set[LAVENDER] = fixed;

    base = set[BASE], mantle = set[MANTLE], crust = set[CRUST], surface0 = set[SURFACE0], surface1 = set[SURFACE1];
    overlay0 = set[OVERLAY0], subtext = set[SUBTEXT], text = set[TEXT], lavender = set[LAVENDER], mauve = set[MAUVE];
    blue = set[BLUE], teal = set[TEAL], green = set[GREEN], yellow = set[YELLOW], peach = set[PEACH], red = set[RED];

    const double o = atof(c.opacity.c_str());
    opacity        = o > 0 ? std::clamp(o, 0.3, 1.0) : 0.94;
    // the bar on its own (Settings → Bar → Bar transparency); it may go all the way to see-through
    bar_opacity = c.bar_opacity.empty() ? opacity : std::clamp(atof(c.bar_opacity.c_str()), 0.0, 1.0);

    // The glyph icons live in a Nerd Font; name one after the chosen family so they are
    // always found, whatever font the text is in.
    const std::string family = c.font.empty() ? "JetBrainsMono Nerd Font" : c.font;
    const std::string stack  = family.find("Nerd Font") != std::string::npos ? family : family + ", JetBrainsMono Nerd Font";
    const int         size   = std::clamp(c.font_size, 6, 32);
    g_font = stack + " " + std::to_string(size);
    g_bold = stack + " Bold " + std::to_string(size);
    g_big  = stack + " " + std::to_string(size + 3);
    font = g_font.c_str(), font_bold = g_bold.c_str(), font_big = g_big.c_str();
}

} // namespace theme
