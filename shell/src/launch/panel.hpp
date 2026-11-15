#pragma once
#include <functional>
#include <string>
#include <vector>

#include "apps.hpp"
#include "status.hpp"
#include "theme.hpp"

// Everything eclipse-launch can show. The launcher is one; the rest are the panels
// that drop down from the bar.
enum class Mode {
    Apps, Power, Wallpaper, Notifications, Wifi, Bluetooth, Audio, Brightness,
    Battery, Media, Calendar, Clipboard, Settings, Keys, Dock
};

enum class Kind {
    Action,  // Enter runs it
    Toggle,  // an on/off switch
    Slider,  // 0-100: Left/Right, scroll, or click on the track
    Header,  // a small section title
    Info,    // text that can't be selected
};

struct Item {
    Kind         kind = Kind::Action;
    std::string  title, subtitle;
    const char*  icon       = nullptr;
    theme::Color icon_color = theme::subtext;

    std::string           command;    // Action: run this in the background, then close
    std::string           history_id; // launcher: counts launches so favourites rise
    std::function<bool()> run;        // Action: do this instead; return true to keep the panel open

    bool                      on = false; // Toggle
    std::function<void(bool)> toggle;

    int                      value = 0;   // Slider
    std::function<void(int)> set;
    std::function<void()>    done;        // after a slider stops moving (e.g. play the volume sound)

    std::function<void()> remove;         // Delete key (clipboard entries)

    bool selectable() const { return kind != Kind::Header && kind != Kind::Info; }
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

struct Panel {
    Mode        mode = Mode::Apps;
    std::string query;
    std::string pw_ssid;      // Wi-Fi: typing this network's password
    int         cal_offset = 0; // Calendar: months away from this one
    Status      status;
    History     history;
    std::vector<App> apps;
    std::vector<Item> items;  // the current mode's rows, before filtering
    bool        running = true;
    bool        changed = true; // rows need rebuilding

    void switch_to(Mode m) { mode = m; query.clear(); pw_ssid.clear(); cal_offset = 0; changed = true; }
    void rebuild() { changed = true; }
};

// Rows for the current mode (reads system state).
std::vector<Item> build_items(Panel& p);
// What to show given the search text.
std::vector<Item> filter_items(Panel& p);

// Small helpers shared by the modes
std::string shell_quote(const std::string& s);
void        tell_eclipsed(const char* signal); // e.g. "USR1", "RTMIN+2"
