#include "config.hpp"

#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

#include "util.hpp"

Config& config() {
    static Config c;
    return c;
}

std::string Config::path() {
    return util::env_or("XDG_CONFIG_HOME", util::home() + "/.config") + "/eclipse/eclipse.conf";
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
    if (!text) return;

    std::map<std::string, std::string*> strings = {
        {"terminal", &terminal},       {"editor", &editor},          {"launcher", &launcher},
        {"claude", &claude},           {"system_monitor", &system_mon}, {"network", &network},
        {"bluetooth", &bluetooth},     {"audio", &audio},            {"clipboard", &clipboard},
        {"power_menu", &power_menu},   {"clock_format", &clock_format}, {"wallpaper", &wallpaper},
        {"wallpaper_dir", &wallpaper_dir}, {"bar_left", &bar_left},  {"bar_center", &bar_center},
        {"bar_right", &bar_right},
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
            fprintf(stderr, "eclipse: %s:%d: unknown setting `%s`\n", path.c_str(), lineno, key.c_str());
        }
    }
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
