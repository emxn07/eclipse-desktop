#include "config.hpp"

#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>
#include <unistd.h>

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

std::string expand_home(const std::string& p) {
    if (p == "~") return util::home();
    if (p.rfind("~/", 0) == 0) return util::home() + p.substr(1);
    return p;
}

void Config::load() {
    *this = Config{}; // a deleted line goes back to its default on reload
    std::string path = Config::path();
    auto        text = util::read_file(path);
    if (!text) { fill_in_defaults(); return; }

    std::map<std::string, std::string*> strings = {
        {"terminal", &terminal},       {"editor", &editor},          {"launcher", &launcher},
        {"claude", &claude},           {"system_monitor", &system_mon}, {"network", &network},
        {"bluetooth", &bluetooth},     {"audio", &audio},
        {"power_menu", &power_menu},   {"clock_format", &clock_format}, {"wallpaper", &wallpaper},
        {"wallpaper_dir", &wallpaper_dir}, {"bar_left", &bar_left},  {"bar_center", &bar_center},
        {"bar_right", &bar_right},        {"dock", &dock},
        {"dock_apps", &dock_apps},     {"volume_sound", &volume_sound},
    };
    std::map<std::string, int*> numbers = {
        {"persistent_workspaces", &persistent_workspaces},
        {"notify_timeout_ms", &notify_timeout_ms},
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
        if (auto s = strings.find(key); s != strings.end()) {
            *s->second = val;
        } else if (auto n = numbers.find(key); n != numbers.end()) {
            try {
                *n->second = std::stoi(val);
            } catch (...) {
                fprintf(stderr, "eclipse: %s:%d: `%s` needs a number\n", path.c_str(), lineno, key.c_str());
            }
        } else {
            if (key != "clipboard") // retired setting, ignore quietly
                fprintf(stderr, "eclipse: %s:%d: unknown setting `%s`\n", path.c_str(), lineno, key.c_str());
        }
    }
    fill_in_defaults();
}

namespace {
bool on_path(const std::string& cmd) {
    std::string bin = cmd.substr(0, cmd.find(' '));
    std::string path = util::env_or("PATH", "/usr/local/bin:/usr/bin");
    std::stringstream ss(path);
    for (std::string dir; std::getline(ss, dir, ':');)
        if (!dir.empty() && access((dir + "/" + bin).c_str(), X_OK) == 0) return true;
    return false;
}
std::string first_of(std::initializer_list<const char*> cmds, const std::string& fallback) {
    for (auto* c : cmds)
        if (on_path(c)) return c;
    return fallback;
}
} // namespace

// Settings left empty get whatever is installed, so the same file works on any machine.
void Config::fill_in_defaults() {
    if (editor.empty())
        editor = first_of({"code", "codium", "zeditor", "kate", "gnome-text-editor", "mousepad", "geany"}, terminal + " nano");
    if (audio.empty()) audio = first_of({"pwvucontrol", "pavucontrol"}, "pavucontrol");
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

    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f) return false;
        f << out;
        if (!f) return false;
    }
    return rename(tmp.c_str(), path.c_str()) == 0;
}
