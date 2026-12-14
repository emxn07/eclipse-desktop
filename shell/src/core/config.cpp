#include "config.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

#include "theme.hpp"
#include "util.hpp"

Config& config() {
    static Config c;
    return c;
}

std::string Config::path() {
    return util::env_or("XDG_CONFIG_HOME", util::home() + "/.config") + "/eclipse/eclipse.conf";
}

void play_volume_sound() {
    static long last = 0;
    timespec    t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    long now = t.tv_sec * 1000 + t.tv_nsec / 1000000;
    if (now - last < 120) return; // holding the key down: don't machine-gun it
    last = now;
    const auto& f = config().volume_sound;
    if (f.empty() || f == "off" || access(expand_home(f).c_str(), R_OK) != 0) return;
    util::spawn("pw-play --volume=0.6 '" + expand_home(f) + "' 2>/dev/null || paplay '" + expand_home(f) + "'");
}

double minutes(const std::string& setting) {
    char*  end = nullptr;
    double v   = strtod(setting.c_str(), &end);
    return end == setting.c_str() || v < 0 ? 0 : v; // "off", "never", rubbish: never
}

std::string lock_verified_path() {
    return util::env_or("XDG_STATE_HOME", util::home() + "/.local/state") + "/eclipse/lock-verified";
}
bool lock_verified() { return access(lock_verified_path().c_str(), F_OK) == 0; }
void mark_lock_verified() {
    if (lock_verified()) return;
    const std::string p = lock_verified_path();
    std::string       dir;
    for (size_t i = 1; i < p.size(); i++) // mkdir -p
        if (p[i] == '/') mkdir(p.substr(0, i).c_str(), 0700);
    std::ofstream(p) << "The lock screen has accepted this account's password on this machine.\n";
}

BarGeometry bar_geometry() {
    BarGeometry g;
    g.bottom   = config().bar_position == "bottom";
    g.autohide = config().bar_autohide == "on";
    g.height   = std::clamp(config().bar_height, 24, 56);
    g.vertical = config().bar_position == "left" || config().bar_position == "right";
    g.right    = config().bar_position == "right";
    if (g.vertical) { // wide enough for an icon and its pill; it stays out (bar_autohide is for top and bottom bars)
        g.height   = std::clamp(config().bar_height + 10, 38, 64);
        g.autohide = false;
    }
    if (config().bar_style == "full") g.edge = 0, g.side = 0, g.radius = 0;
    return g;
}

static time_t back_at(const char* file) { // written by eclipse-agent
    const std::string f = util::env_or("XDG_STATE_HOME", util::home() + "/.local/state") + "/eclipse/" + file;
    const time_t      t = (time_t)atoll(util::read_file(f).value_or("0").c_str());
    return t > time(nullptr) ? t : 0;
}
time_t claude_back_at() { return back_at("agent-claude-back-at"); }
time_t gemini_back_at() { return back_at("agent-gemini-back-at"); }
time_t codex_back_at() { return back_at("agent-codex-back-at"); }

void open_claude(const std::string& prompt) {
    const Config& c = config();
    std::string   dir = expand_home(c.claude_folder);
    if (dir.empty()) {
        // Claude Code asks before working in a folder it hasn't been trusted with, and offers
        // "No, exit" first. Home is rarely trusted; a projects folder usually is.
        dir = util::home() + "/Projects";
        if (access(dir.c_str(), X_OK) != 0) dir = util::home();
    }
    const std::string& who   = c.agent_provider;
    const bool         other = who == "gemini" || who == "codex" || who == "local" || (who != "claude" && claude_back_at());
    std::string        cmd   = other ? "eclipse-agent chat --new" : c.claude; // (it works out who, and the command)
    if (!prompt.empty()) {
        cmd += " '";
        for (char ch : prompt) cmd += ch == '\'' ? std::string("'\\''") : std::string(1, ch);
        cmd += "'";
    }
    util::spawn(cmd, dir);
}

std::string expand_home(const std::string& p) {
    if (p == "~") return util::home();
    if (p.rfind("~/", 0) == 0) return util::home() + p.substr(1);
    return p;
}

void Config::load() {
    *this = Config{}; // a deleted line goes back to its default on reload
    std::string path = Config::path();
    auto        text = util::read_file(path);
    if (!text) { fill_in_defaults(); theme::apply(); return; }

    std::map<std::string, std::string*> strings = {
        {"terminal", &terminal},       {"editor", &editor},          {"launcher", &launcher},
        {"claude", &claude},           {"claude_folder", &claude_folder},
        {"agent_model", &agent_model}, {"agent_effort", &agent_effort}, {"agent_provider", &agent_provider}, {"agent_digest", &agent_digest}, {"agent_briefing", &agent_briefing}, {"window_corners", &window_corners}, {"bar_opacity", &bar_opacity},           {"system_monitor", &system_mon}, {"network", &network},
        {"bluetooth", &bluetooth},     {"audio", &audio},
        {"power_menu", &power_menu},   {"clock_format", &clock_format}, {"wallpaper", &wallpaper},
        {"wallpaper_dir", &wallpaper_dir}, {"wallpaper_fill", &wallpaper_fill}, {"wallpaper_transition", &wallpaper_transition}, {"wallpaper_picker", &wallpaper_picker}, {"bar_left", &bar_left},  {"bar_center", &bar_center},
        {"bar_right", &bar_right},        {"bar_position", &bar_position}, {"bar_style", &bar_style}, {"bar_workspaces", &bar_workspaces}, {"bar_logo", &bar_logo}, {"bar_clock", &bar_clock}, {"bar_media", &bar_media}, {"bar_pills", &bar_pills}, {"dashboard", &dashboard}, {"lock_dashboard", &lock_dashboard}, {"desk_clock_style", &desk_clock_style}, {"theme_apps", &theme_apps}, {"bar_autohide", &bar_autohide}, {"side_drawer", &side_drawer}, {"edge_left", &edge_left}, {"edge_right", &edge_right}, {"corner_top_left", &corner_top_left}, {"corner_top_right", &corner_top_right}, {"corner_bottom_left", &corner_bottom_left}, {"corner_bottom_right", &corner_bottom_right}, {"dock", &dock}, {"dock_apps", &dock_apps}, {"weather_location", &weather_location}, {"notify_position", &notify_position}, {"lock_info", &lock_info}, {"weather_units", &weather_units},        {"volume_sound", &volume_sound},
        {"icon_theme", &icon_theme},      {"desk_clock", &desk_clock},
        {"launcher_standby", &launcher_standby},
        {"theme", &theme},                {"theme_mode", &theme_mode},
        {"accent", &accent},              {"opacity", &opacity},
        {"font", &font},                  {"theme_desktop", &theme_desktop},
        {"idle_lock", &idle_lock},        {"idle_screen_off", &idle_screen_off},
        {"idle_suspend", &idle_suspend},  {"idle_suspend_command", &idle_suspend_command},
        {"lock_before_sleep", &lock_before_sleep}, {"notify_history", &notify_history},
        {"desk_clock_position", &desk_clock_position}, {"desk_clock_font", &desk_clock_font},
        {"desk_clock_format", &desk_clock_format},     {"desk_clock_date", &desk_clock_date},
        {"desk_clock_color", &desk_clock_color},
        {"visualizer", &visualizer},      {"desk_media", &desk_media},      {"desk_media_position", &desk_media_position},
        {"desk_calendar", &desk_calendar}, {"desk_calendar_position", &desk_calendar_position},
        {"desk_analog", &desk_analog}, {"desk_analog_position", &desk_analog_position},
        {"desk_usage", &desk_usage}, {"desk_usage_position", &desk_usage_position}, {"desk_usage_style", &desk_usage_style},
        {"desk_battery", &desk_battery}, {"login_animation", &login_animation}, {"desk_battery_position", &desk_battery_position},
        {"desk_timer", &desk_timer}, {"desk_timer_position", &desk_timer_position}, {"desk_weather", &desk_weather}, {"desk_weather_position", &desk_weather_position},
    };
    std::map<std::string, int*> numbers = {
        {"persistent_workspaces", &persistent_workspaces}, {"bar_height", &bar_height},
        {"notify_timeout_ms", &notify_timeout_ms},
        {"lock_grace", &lock_grace},
        {"calendar_remind", &calendar_remind},
        {"desk_clock_size", &desk_clock_size},
        {"volume_step", &volume_step},
        {"font_size", &font_size},
    };

    std::istringstream in(*text);
    std::string        line;
    int                lineno = 0;
    while (std::getline(in, line)) {
        lineno++;
        line = util::trim(line);
        if (line.empty() || line[0] == '#') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) {
            fprintf(stderr, "eclipse: %s:%d: expected `key = value`\n", path.c_str(), lineno);
            continue;
        }
        std::string key = util::trim(line.substr(0, eq)), val = util::trim(line.substr(eq + 1));
        if (key.rfind("wallpaper.", 0) == 0 && key.size() > 10) {
            wallpaper_on[key.substr(10)] = val; // empty: back to the shared one
        } else if (key.rfind("custom.", 0) == 0 && key.find('.', 7) != std::string::npos) {
            const std::string name = key.substr(7, key.find('.', 7) - 7), field = key.substr(key.find('.', 7) + 1);
            auto&             w    = customs[name];
            if (field == "exec") w.exec = val;
            else if (field == "icon") w.icon = val;
            else if (field == "click") w.click = val;
            else if (field == "right_click") w.right_click = val;
            else if (field == "interval") w.interval = std::max(0, atoi(val.c_str()));
            else fprintf(stderr, "eclipse: %s:%d: custom widgets have exec, interval, icon, click and right_click\n", path.c_str(), lineno);
        } else if (key.rfind("calendar.", 0) == 0 && key.size() > 9) {
            if (val.empty()) calendars.erase(key.substr(9));
            else calendars[key.substr(9)] = val;
        } else if (key.rfind("desk_scale.", 0) == 0 && key.size() > 11) {
            const double k = atof(val.c_str());
            if (k > 0) desk_scale[key.substr(11)] = std::clamp(k, 0.6, 2.0);
            else desk_scale.erase(key.substr(11));
        } else if (key.rfind("notify_app.", 0) == 0 && key.size() > 11) {
            std::string app = key.substr(11);
            for (auto& c : app) c = (char)std::tolower((unsigned char)c);
            notify_app[app] = val;
        } else if (key.rfind("bar_left.", 0) == 0 || key.rfind("bar_center.", 0) == 0 || key.rfind("bar_right.", 0) == 0 ||
                   key.rfind("bar.", 0) == 0) {
            bar_on[key.rfind("bar.", 0) == 0 ? key : key.substr(4)] = val; // "left.HDMI-A-1", "bar.HDMI-A-1"
        } else if (auto s = strings.find(key); s != strings.end()) {
            *s->second = val;
        } else if (auto n = numbers.find(key); n != numbers.end()) {
            try {
                *n->second = std::stoi(val);
            } catch (...) {
                fprintf(stderr, "eclipse: %s:%d: `%s` needs a number\n", path.c_str(), lineno, key.c_str());
            }
        } else {
            if (key != "clipboard") // retired settings, ignore quietly
                fprintf(stderr, "eclipse: %s:%d: unknown setting `%s`\n", path.c_str(), lineno, key.c_str());
        }
    }
    fill_in_defaults();
    theme::apply(); // colours and fonts follow the settings just read
}

namespace {
std::string first_of(std::initializer_list<const char*> cmds, const std::string& fallback) {
    for (auto* c : cmds)
        if (util::on_path(c)) return c;
    return fallback;
}
} // namespace

// Settings left empty get whatever is installed, so the same file works on any machine.
void Config::fill_in_defaults() {
    if (editor.empty())
        editor = first_of({"code", "codium", "zeditor", "kate", "gnome-text-editor", "mousepad", "geany"}, terminal + " nano");
    if (audio.empty()) audio = first_of({"pwvucontrol", "pavucontrol"}, "pavucontrol");
}

// Write the whole file at once (a temporary file renamed over it), so eclipsed's watch never
// sees half a file.
static bool replace_config(const std::string& path, const std::string& out) {
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f) return false;
        f << out;
        if (!f) return false;
    }
    return rename(tmp.c_str(), path.c_str()) == 0;
}

bool config_set(const std::string& key, const std::string& value) {
    std::string path = Config::path();
    std::string out;
    bool        done = false;
    if (auto text = util::read_file(path)) {
        std::istringstream in(*text);
        std::string        line;
        while (std::getline(in, line)) {
            std::string t  = util::trim(line);
            auto        eq = t.find('=');
            if (!done && !t.empty() && t[0] != '#' && eq != std::string::npos && util::trim(t.substr(0, eq)) == key) {
                // keep the alignment of the original line
                std::string lhs = line.substr(0, line.find('=') + 1);
                line            = lhs + " " + value;
                done            = true;
            }
            out += line + "\n";
        }
    }
    if (!done) out += key + " = " + value + "\n";
    return replace_config(path, out);
}

bool config_unset(const std::string& key) {
    const std::string path = Config::path();
    auto              text = util::read_file(path);
    if (!text) return true; // nothing to remove
    const bool        prefix = !key.empty() && key.back() == '.';
    std::string       out;
    bool              removed = false;
    std::istringstream in(*text);
    for (std::string line; std::getline(in, line);) {
        std::string t  = util::trim(line);
        auto        eq = t.find('=');
        if (!t.empty() && t[0] != '#' && eq != std::string::npos) {
            const std::string k = util::trim(t.substr(0, eq));
            if (prefix ? k.rfind(key, 0) == 0 : k == key) {
                removed = true;
                continue;
            }
        }
        out += line + "\n";
    }
    return !removed || replace_config(path, out);
}
