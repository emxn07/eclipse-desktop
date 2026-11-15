#pragma once
#include <string>

// Settings read from ~/.config/eclipse/eclipse.conf (simple `key = value` lines).
// Anything missing keeps the default below. eclipsed reloads the file when it's saved.
struct Config {
    // commands
    std::string terminal     = "foot";   // must accept a command after it, like `foot btop`
    std::string editor       = "";        // empty: the first text editor that's installed
    std::string launcher     = "eclipse-launch";
    std::string claude       = "foot --app-id eclipse-claude claude";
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
    std::string bar_left     = "claude logo search wallpaper workspaces title";
    std::string bar_center   = "clock";
    std::string bar_right    = "media notifications clipboard network bluetooth volume brightness battery cpu memory power";
    std::string dock         = "always";    // always, autohide (appears when you point at the bottom) or off
    std::string dock_apps    = "firefox spotify discord"; // desktop file names, in order
    std::string volume_sound = "/usr/share/sounds/freedesktop/stereo/audio-volume-change.oga"; // "off" for silence
    int         persistent_workspaces = 5;   // always show 1..N
    int         notify_timeout_ms     = 5000;

    void load();
    void fill_in_defaults();
    static std::string path();
};

Config& config();

// Change (or add) one `key = value` line in eclipse.conf, keeping everything else as it is.
bool config_set(const std::string& key, const std::string& value);

// The little "pop" after a volume change, so you can hear the new level (eclipse.conf: volume_sound)
void play_volume_sound();

// "~/x" -> "/home/you/x"
std::string expand_home(const std::string& p);
