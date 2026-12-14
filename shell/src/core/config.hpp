#pragma once
#include <map>
#include <string>

// Settings read from ~/.config/eclipse/eclipse.conf (simple `key = value` lines).
// Anything missing keeps the default below. eclipsed reloads the file when it's saved.
struct Config {
    // commands
    std::string terminal     = "foot";   // must accept a command after it, like `foot btop`
    std::string editor       = "";        // empty: the first text editor that's installed
    std::string launcher     = "eclipse-launch";
    std::string launcher_standby = "on";  // keep one launcher pre-loaded so it opens at once (a few MB); off to save them
    std::string claude       = "foot --app-id eclipse-claude claude";
    std::string claude_folder = "";      // where Claude starts; empty: ~/Projects if it exists, else home
    std::string agent_model   = "sonnet"; // the agent (eclipse-agent: ? in the launcher): Claude model for quick asks
    std::string agent_effort  = "low";    // ... and how hard it thinks: low, medium, high
    std::string agent_provider = "auto";  // who answers: auto (Claude; at its limit Codex, Gemini, then a local model), claude, codex, gemini, local
    std::string agent_digest  = "off";    // on: after unlocking, Claude sums up the notifications that came in
    std::string agent_briefing = "off";   // off, on (first unlock of the day), or HH:MM (daily briefing at that time)
    std::string window_corners = "rounded"; // windows' corners: rounded, or square (Hyprland's rounding 0)
    std::string system_mon   = "foot --app-id eclipse-float btop";
    // nmtui in dark colours instead of its default cyan
    std::string network      = "foot --app-id eclipse-float env NEWT_COLORS='root=white,black;window=white,black;"
                               "border=magenta,black;shadow=black,black;title=magenta,black;textbox=white,black;"
                               "acttextbox=black,magenta;button=black,magenta;actbutton=black,brightmagenta;"
                               "compactbutton=white,black;listbox=white,black;actlistbox=black,magenta;"
                               "sellistbox=black,magenta;actsellistbox=black,brightmagenta;checkbox=white,black;"
                               "actcheckbox=black,magenta;entry=white,black;disentry=gray,black;label=white,black;"
                               "helpline=white,black;roottext=white,black;emptyscale=,black;fullscale=,magenta' nmtui";
    std::string bluetooth    = "foot --app-id eclipse-float bluetoothctl";
    std::string audio        = "";        // empty: pwvucontrol or pavucontrol
    std::string power_menu   = "eclipse-launch --power";

    // look
    std::string clock_format = "%a %d %b  %H:%M";
    std::string wallpaper    = "~/.config/hypr/wallpapers/eclipse.png"; // "none" leaves it to another tool
    std::string wallpaper_dir = "~/Pictures/Wallpapers";                // what the wallpaper picker lists
    std::string wallpaper_fill = "cover";                               // cover, fit, center or tile
    std::string wallpaper_transition = "fade";                          // fade, circle, wipe, blinds, pixels, slide or none
    std::string wallpaper_picker = "carousel";                          // carousel (slanted cards, colour chips) or grid
    std::map<std::string, std::string> wallpaper_on; // `wallpaper.HDMI-A-1 = ...`: one screen's own picture
    // The picture for this screen: its own if it has one, else `wallpaper`
    std::string wallpaper_for(const std::string& output) const {
        auto it = wallpaper_on.find(output);
        return it != wallpaper_on.end() && !it->second.empty() ? it->second : wallpaper;
    }
    std::string bar_left     = "claude logo search wallpaper workspaces taskbar title";
    std::string bar_center   = "clock";
    std::string bar_position = "top";       // top, bottom, left or right (a side bar)
    std::string bar_style    = "floating";  // floating (a rounded strip with a gap round it) or full (edge to edge)
    int         bar_height   = 34;          // logical px, 24 to 56
    // How some widgets look (after Serpantinum's bar; the first value is Eclipse's own)
    std::string bar_workspaces = "numbers"; // numbers (a highlight slides behind the current one), pills (dots; the current one a wide pill), or pacman
    std::string bar_logo = "auto";        // the logo widget: auto (this system's, from /etc/os-release), or arch, nixos, fedora... (core/logo.hpp)
    std::string bar_clock      = "text";    // text (clock_format), or material (a big hour, the minutes lower beside it, then the date)
    std::string bar_media      = "text";    // text (one line), or card (art, title over artist, previous / play / next)
    std::string dashboard      = "off";
    std::string lock_dashboard = "off";     // on: typing on the lock screen opens Serpantinum's lock dashboard (weather, system, music, what's coming up)     // on: the clock opens the dashboard (calendar, clock with the hours' weather round it, weather); right-click: the calendar
    std::string bar_pills      = "off";     // on: Wi-Fi and volume as filled pills, the battery as a pill filling up
    std::string bar_autohide = "off";
    std::string dock         = "smart";       // smart (shown while the workspace is empty, else at the touch of the bottom edge), on, autohide, off
    std::string dock_apps    = "foot firefox org.gnome.Nautilus thunar code spotify discord"; // pinned, by desktop file or name; missing ones are skipped
    // Hot edges and corners: the pointer against a screen edge or pushed into a corner opens a panel
    // (launcher, control, notifications, dashboard, windows, wallpaper, power, settings, or off).
    // An edge's panel slides in along it and goes when the pointer leaves; side_drawer's edge
    // opens the side drawer and isn't taken by these.
    std::string edge_left = "off", edge_right = "off";
    std::string corner_top_left = "off", corner_top_right = "off", corner_bottom_left = "off", corner_bottom_right = "off";
    std::string side_drawer  = "left";        // the pointer against this screen edge slides out quick controls; right, or off       // on: hidden until the pointer touches its screen edge, then over windows
    std::string bar_right    = "privacy lock_keys media visualizer tray notifications clipboard network bluetooth volume brightness battery awake cpu memory power";
    // One screen's own bar: `bar_left.HDMI-A-1 = ...` (likewise bar_center., bar_right.) replaces
    // that side on that screen; `bar.HDMI-A-1 = off` leaves the screen without a bar.
    std::map<std::string, std::string> bar_on;  // "left.HDMI-A-1" -> widgets, "bar.HDMI-A-1" -> off
    const std::string& bar_widgets(const char* side, const std::string& output) const { // side: left, center, right
        auto it = bar_on.find(std::string(side) + "." + output);
        if (it != bar_on.end()) return it->second;
        return side[0] == 'l' ? bar_left : side[0] == 'c' ? bar_center : bar_right;
    }
    bool bar_shown_on(const std::string& output) const {
        auto it = bar_on.find("bar." + output);
        return it == bar_on.end() || it->second != "off";
    }
    std::string icon_theme   = "";          // empty: the one your GTK / KDE settings name
    // `calendar.NAME = URL or file`: iCalendar feeds (a timetable, Google's "secret address in iCal format")
    std::map<std::string, std::string> calendars;
    // `custom.NAME.exec / interval / icon / click / right_click`: bar widgets of your own (eclipsed/custom.hpp)
    struct CustomWidget {
        std::string exec, icon, click, right_click;
        int         interval = 0; // seconds; 0: only at start and when asked
        bool operator==(const CustomWidget&) const = default;
    };
    std::map<std::string, CustomWidget> customs;
    int         calendar_remind  = 10;      // minutes before an event to say so (0: never)
    std::string weather_location = "";      // for the `weather` widget: a town ("Leeds") or "latitude,longitude"
    std::string weather_units    = "celsius"; // or fahrenheit
    // colours and fonts (see theme.hpp)
    std::string theme        = "catppuccin";      // catppuccin, tokyo-night, gruvbox, nord, dracula, or wallpaper
    std::string theme_mode   = "dark";            // dark or light
    std::string accent       = "theme";           // theme (the theme's own), wallpaper, or #rrggbb
    std::string opacity      = "0.94";            // of bar, panel and popup backgrounds, 0.3 to 1
    std::string bar_opacity  = "";                // the bar's alone, 0 (see-through) to 1; empty: as opacity
    std::string font         = "JetBrainsMono Nerd Font";
    int         font_size    = 10;
    std::string theme_desktop = "on";             // also colour Hyprland's borders, the terminal and apps' dark/light (see theme.hpp)
    std::string theme_apps    = "off";            // on: GTK and Qt apps take the whole palette (theme.hpp: link_apps)
    // the big clock on the wallpaper
    std::string desk_clock          = "on";              // on or off
    std::string desk_clock_position = "center";          // center, top, bottom, left, right, top-left, top-right, bottom-left, bottom-right
    std::string desk_clock_font     = "Adwaita Sans, Inter, Sans Bold";
    int         desk_clock_size     = 132;               // height of the digits, px
    std::string desk_clock_format   = "%H:%M";
    std::string desk_clock_date     = "%A, %d %B";       // "off" for no date line
    std::string desk_clock_color    = "auto";            // auto (from the wallpaper) or #rrggbb
    std::string desk_clock_style    = "line";            // line, or stacked (the hours over the minutes; the lock screen too)
    std::string desk_media             = "on";            // now-playing card on the desktop (only while something plays)
    std::string visualizer             = "on";            // bars that move with the music (cava), on the card and the `visualizer` widget
    std::string desk_media_position    = "bottom-left";
    std::string desk_calendar          = "off";           // this month on the desktop
    std::string desk_calendar_position = "top-right";
    std::string desk_analog            = "off";           // an analog clock with a wavy edge
    std::string desk_analog_position   = "right";
    std::string desk_usage             = "off";           // processor, memory and disk as rings
    std::string desk_usage_position    = "bottom-right";
    std::string desk_usage_style       = "rings";         // rings, or graph: the processor and memory over the last readings
    std::string login_animation        = "on";            // on: at login the wallpaper rises out of black as the bar's widgets rise in
    std::string desk_battery           = "off";           // the battery on a card: a big battery filling up, the charge, the time left
    std::string desk_battery_position  = "right";
    std::string desk_timer             = "off";           // the timer, stopwatch and pomodoro, played with on the desktop
    std::string desk_timer_position    = "left";
    std::string desk_weather           = "off";           // the weather now: its icon and the temperature, on a card (Serpantinum's compact face)
    std::string desk_weather_position  = "top-left";
    std::string volume_sound = "/usr/share/sounds/freedesktop/stereo/audio-volume-change.oga"; // "off" for silence
    // when you leave the PC alone: minutes, decimals allowed, 0 for never
    std::string idle_lock         = "5";
    std::string idle_screen_off   = "5.5";
    std::string idle_suspend      = "0";      // never, unless you ask: a PC that sleeps by itself is a surprise
    std::string idle_suspend_command = "systemctl suspend";
    std::string lock_before_sleep = "on";     // lock first whenever the computer suspends
    int         persistent_workspaces = 5;   // always show 1..N
    int         notify_timeout_ms     = 5000;
    std::string notify_history        = "on";  // keep the history across restarts (off: only until logout)
    std::string lock_info             = "on";  // what's playing and the weather on the lock screen
    int         lock_grace            = 5;     // seconds after an automatic (idle) lock in which a key unlocks; 0: never
    std::string notify_position       = "top-right"; // top-right, top-left, top-center, bottom-right, bottom-left, bottom-center
    // `notify_app.Discord = silent`: per app (its name or desktop file, any case): silent (history
    // only, no popup), ignore (not even history), a number (how long its popups stay, ms), on
    std::map<std::string, std::string> notify_app; // keys in lower case
    // `desk_scale.weather = 1.4`: a desktop card's size (0.6 to 2; dragging its bottom-right corner sets it)
    std::map<std::string, double> desk_scale;
    std::string notify_rule(const std::string& app, const std::string& desktop_entry = "") const {
        for (auto* k : {&app, &desktop_entry}) {
            std::string l;
            for (char c : *k) l += (char)std::tolower((unsigned char)c);
            if (auto it = notify_app.find(l); !l.empty() && it != notify_app.end() && it->second != "on") return it->second;
        }
        return "";
    }
    int         volume_step           = 5;    // percent per scroll notch on the bar

    void load();
    void fill_in_defaults();
    static std::string path();
};

Config& config();

// Change (or add) one `key = value` line in eclipse.conf, keeping everything else as it is.
bool config_set(const std::string& key, const std::string& value);
// Remove the `key = ...` line(s), so the default applies again. A key ending in '.' removes
// every key that starts with it (`custom.disk.` takes all of that widget's lines).
bool config_unset(const std::string& key);

// The little "pop" after a volume change, so you can hear the new level (eclipse.conf: volume_sound)
void play_volume_sound();

// Minutes from a setting like "5", "5.5", "0" or "off" (0 means never)
double minutes(const std::string& setting);

// Automatic locking only switches itself on once the lock screen has let you back in with
// your real password at least once (eclipse-lock, or eclipse-lock --check). Until then a
// PAM set-up nobody has tried could lock you out while you're away.
std::string lock_verified_path();
bool        lock_verified();
void        mark_lock_verified();

// Start Claude Code (eclipse.conf: claude) in claude_folder, with an optional first prompt. Opens
// Codex, Gemini or the local model instead when agent_provider says so, or (auto) at Claude's limit.
void open_claude(const std::string& prompt = "");
// When Claude's usage limit resets, if a quick ask found it reached; 0 when Claude can answer.
time_t claude_back_at();
time_t gemini_back_at(); // the same for Gemini's quota
time_t codex_back_at();  // and Codex's

// Where the bar is, for everything that has to fit around it (panels, tooltips, the desktop clock).
struct BarGeometry {
    bool   bottom = false; // on the bottom edge instead of the top
    bool   vertical = false; // bar_position = left or right: a side bar, its widgets one above another
    bool   right  = false;   // ... on the right
    bool   autohide = false; // shown only while the pointer is on it (it then reserves no space)
    int    height = 34;
    int    edge   = 8;     // gap between the bar and its screen edge
    int    side   = 12;    // gap at its two ends
    double radius = 10;
    int    outer() const { return edge + height; } // from the screen edge to the bar's far side (height: across it)
    // the room the bar takes at each screen edge (0 at the other three)
    int    top_room() const { return !vertical && !bottom ? outer() : 0; }
    int    bottom_room() const { return !vertical && bottom ? outer() : 0; }
    int    left_room() const { return vertical && !right ? outer() : 0; }
    int    right_room() const { return vertical && right ? outer() : 0; }
};
BarGeometry bar_geometry();

// "~/x" -> "/home/you/x"
std::string expand_home(const std::string& p);
