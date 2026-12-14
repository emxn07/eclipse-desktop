#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "apps.hpp"
#include "audio.hpp"
#include "status.hpp"
#include "wifi.hpp"
#include "theme.hpp"

// Everything eclipse-launch can show. The launcher is one; the rest are the panels
// that drop down from the bar.
enum class Mode {
    Apps, Power, Wallpaper, Notifications, Wifi, Bluetooth, Audio, Brightness,
    Battery, Media, Calendar, Clipboard, Settings, Keys, TrayMenu, Windows, Weather, Emoji, Dmenu, System, Control, Side, Dashboard, DeskMenu,
    Agent // the Claude panel: the agent's answer as it is written (eclipse-agent), and a line to ask the next thing
};

enum class Kind {
    Action,  // Enter runs it
    Toggle,  // an on/off switch
    Slider,  // 0-100: Left/Right, scroll, or click on the track
    Header,  // a small section title
    Info,    // text that can't be selected
    Cover,   // album art with the title beside it (media); Enter runs it like an action
    Graph,   // a reading with the last minute drawn beside it (the system panel)
    Player,  // the media panel's large card: a spinning disc of the album art, a wavy progress
             // line (click or drag to seek), previous / play-pause / next; Left / Right: 5 % of the track
    Hero,    // a big card at the top of a panel (faces.cpp): the battery, the system's rings, the weather
    Tile,    // a square button; tiles in a row of the list sit `tile_cols` to a line (the control centre);
             // with no subtitle, a smaller one: its icon over its name.
             // With `toggle` it switches (lit while `on`); with `run` it acts. Ctrl + Enter: `run_ctrl`.
};

// What a hero card (Kind::Hero) or a dial shows besides its title and value
struct HeroData {
    int                      kind = 0;         // HERO_BATTERY, HERO_SYSTEM, HERO_WEATHER
    std::vector<float>       a;                // levels 0..1 (rings), or temperatures (the hours)
    std::vector<std::string> labels, icons;    // per ring or hour: its name / hour, and its icon
    std::vector<std::string> values;           // per ring: what it reads ("12%")
    std::vector<std::string> chips;            // small facts along its foot ("12.4 W", "Health 92%")
    std::vector<std::string> day_names, day_icons;
    std::vector<int>         day_hi, day_lo, day_rain;
    bool                     charging = false, plugged = false, battery = true;
};
constexpr int HERO_BATTERY = 1, HERO_SYSTEM = 2, HERO_WEATHER = 3;

struct Item {
    Kind         kind = Kind::Action;
    std::string  title, subtitle;
    const char*  icon       = nullptr;
    theme::Color icon_color = theme::subtext;
    std::string  app_icon;                // launcher: the app's own icon (its desktop file's Icon=)

    std::string           command;    // Action: run this in the background, then close
    std::string           history_id; // launcher: counts launches so favourites rise
    std::function<bool()> run;        // Action: do this instead; return true to keep the panel open

    bool                      on = false; // Toggle
    std::function<void(bool)> toggle;

    int                      value = 0;   // Slider
    std::function<void(int)> set;
    std::function<void()>    done;        // after a slider stops moving (e.g. play the volume sound)

    std::function<void()> remove;         // Delete key (clipboard entries)
    std::function<bool()> run_ctrl;       // Ctrl + Enter: the other way of doing it (wallpaper: just this screen)
    std::function<void()> context;        // right-click (or Ctrl + D) on it: its second action (an app: in or out of the dock)
    std::function<void(int)> shift_move;  // Shift + Up/Down (or Left/Right): move it one place, -1 or +1 (bar widgets)
    std::string           picture;        // a grid of thumbnails instead of rows (wallpapers): the file
    bool                  current = false; // picture grid: this one is in use
    bool                  after_close = false; // run `run` only once our panel is gone (focusing a window: Hyprland
                                               // gives focus back to the old window when an exclusive panel closes)
    std::string           cover;           // Cover rows: the picture (a local file once fetched)
    std::string           note;            // Cover rows: a third, smaller line (a notification card: when)
    std::string           group;           // a notification card: its app (they are grouped by it)
    bool faded = false;                   // Info: drawn dim (a menu entry that is switched off)
    bool line  = false;                   // Info: one line of a longer text (the Claude panel's answer): full width, close together
    bool page  = false;                   // Header: starts a page of Settings (its sidebar entry, with `icon`)
    bool notecard = false;                // a past notification, drawn as a card (the notification history)
    bool compact = false;                 // Tile: just its icon, in a short square (the desktop menu's top row)
    bool card  = false;                   // a network or device: a card round the Wi-Fi / Bluetooth popup's core (current: connected)
    std::vector<float> graph;             // Graph: the last readings, oldest first, 0..1
    int  tile_cols = 3;                   // Tile: how many to a line (a change of count starts a new set of tiles)
    int  meter     = -1;                  // Tile: 0-100 draws a level bar along its foot (CPU, memory...)
    int  hue       = -1;                  // picture rows: its colour group (wall_hue_names), -1 not known
    bool dial      = false;               // Slider: drawn as a big dial (faces.cpp), the level running from icon_color to color2
    theme::Color color2 = theme::lavender;
    std::function<void()> tap;            // a dial's middle clicked (the volume: mute)
    std::shared_ptr<HeroData> hero;       // Hero (and a dial's extras): what it shows
    // Player: where the track is (at `at`, monotonic seconds) and what the buttons do
    int64_t pos_us = -1, len_us = 0;
    double  at      = 0;
    bool    playing = false;
    std::function<void()>       prev, next;
    std::function<void(double)> seek_to; // 0..1 of the track

    bool selectable() const { return kind != Kind::Header && kind != Kind::Info && kind != Kind::Graph && kind != Kind::Hero; }
};

struct ModeInfo {
    Mode        mode;
    const char* flag;    // command-line option
    const char* title;   // shown in the input line when it's empty
    const char* icon;
    bool        search;  // has a search box
    int         width;   // logical px
};

const ModeInfo& mode_info(Mode m);
bool            mode_from_flag(const std::string& flag, Mode& out);
const std::vector<ModeInfo>& all_modes();

// The input line taken over to type one value (a Wi-Fi password, a town, an address...).
// While it is active the panel shows a single row; Enter hands the text to `done`, Esc goes back.
struct Ask {
    std::string prompt;          // shown while nothing is typed
    std::string hint;            // the row's second line
    const char* icon   = nullptr;
    bool        secret = false;  // draw dots, never the text (passwords)
    bool        allow_empty = false; // Enter with nothing typed is an answer (clears a setting)
    std::function<bool(const std::string&)> done; // return true to keep the panel open
    // as it is typed: a word on it for the row's second line (the dock's apps: which aren't
    // installed), and whether that is a warning (drawn in red)
    std::function<std::string(const std::string&, bool& warn)> check;
    bool active() const { return (bool)done; }
};

struct Panel {
    Mode        mode = Mode::Apps;
    std::string query;
    std::string output;       // the screen we were opened on (--output), if we know
    Ask         ask;          // typing one value instead of searching (see ask_for)
    int         cal_offset = 0; // Calendar: months away from this one
    int         dash_day   = 0; // Dashboard: which day's weather (0 = today)
    std::string open_page;      // Settings: the page to open on (the desktop menu's Theme, Desktop widgets)
    std::string widget;         // the desktop menu, opened on a card: its _position key (Remove takes it away)
    std::string bar_screen;     // Settings: whose bar "Show on the bar" arranges ("": the shared one)
    int         wall_hue = -1;  // Wallpaper: only pictures of this colour group (-1: all)
    std::string menu_service, menu_path; // TrayMenu: whose menu (bus name, object)
    std::vector<int> menu_stack;         // TrayMenu: the submenus we have walked into
    Status      status;
    Audio       audio;        // connected only while the Sound panel is in use
    std::unique_ptr<Wifi> wifi; // made when the Wi-Fi panel first needs it
    bool        bt_search = false; // Bluetooth: looking for new devices
    int         live_ms    = 0; // rows show live readings: build them again this often while open (the system panel)
    int         recheck_ms = 0; // rows are waiting on something (a scan, Bluetooth waking up): build them again after this long
    bool        audio_changed = false; // PipeWire reported a change; rebuild the rows when convenient
    int         agent_fd = -1; // Agent: inotify on the agent's folder, so its answer shows as it is written
    History     history;
    std::vector<App> apps;
    struct OpenWindow {
        std::string address, title, cls, workspace; // workspace: its name; "special:minimized" while minimised
    };
    std::vector<OpenWindow> windows;        // asked of Hyprland the first time the search needs them
    bool                    windows_read = false;
    std::vector<std::string> dmenu_lines;   // Dmenu: the choices, read from stdin
    std::string              dmenu_prompt;  // shown while nothing is typed
    std::string              dmenu_choice;  // what was picked (printed on stdout)
    bool                     dmenu_chosen = false;
    std::vector<Item> items;  // the current mode's rows, before filtering
    bool        running = true;
    bool        changed = true; // rows need rebuilding

    void switch_to(Mode m) { mode = m; query.clear(); ask = {}; cal_offset = 0; dash_day = 0; changed = true; }
    void rebuild() { changed = true; }
    // Start typing a value; `initial` is put in the line to be edited (the current setting).
    void ask_for(Ask a, const std::string& initial = "") { ask = std::move(a); query = initial; }
};

// Every installed app plus Eclipse's own entries (Settings, Wi-Fi...), as the launcher lists them.
std::vector<App> launcher_apps();

// Rows for the current mode (reads system state).
std::vector<Item> build_items(Panel& p);
// What to show given the search text.
std::vector<Item> filter_items(Panel& p);
// The Claude panel is no longer on screen: stop watching the agent, and say we aren't showing
// its answer any more (so eclipse-agent sends it as a notification again)
void agent_panel_left(Panel& p);
// The Claude panel is on screen: watch the agent's folder (from the main loop only: the first rows
// are built on another thread, and the loop must have the watch before it waits)
void agent_watch(Panel& p);
// Read the watch's events: true if one of the files the panel shows changed
bool agent_change_matters(int fd);

// The wallpaper picker's colour groups, in the order its chips show them, and each one's colour
constexpr int WALL_HUES = 8;
extern const char* const  wall_hue_names[WALL_HUES];
extern const theme::Color wall_hue_colours[WALL_HUES];
// The carousel picker (eclipse.conf: wallpaper_picker = carousel, the default) or the grid
bool wallpaper_carousel();

// Small helpers shared by the modes
std::string shell_quote(const std::string& s);
std::string tell_eclipsed(const char* command); // an eclipse-msg command, e.g. "refresh"; returns the reply
