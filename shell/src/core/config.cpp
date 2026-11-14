#include "config.hpp"

#include <cstdio>
#include <sstream>

#include "util.hpp"

Config& config() {
    static Config c;
    return c;
}

void Config::load() {
    std::string path = util::env_or("XDG_CONFIG_HOME", util::home() + "/.config") + "/eclipse/eclipse.conf";
    auto        text = util::read_file(path);
    if (!text) return;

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
        if (key == "terminal") terminal = val;
        else if (key == "claude") claude = val;
        else if (key == "system_monitor") system_mon = val;
        else if (key == "network") network = val;
        else if (key == "audio") audio = val;
        else if (key == "power_menu") power_menu = val;
        else if (key == "clock_format") clock_format = val;
        else if (key == "persistent_workspaces" || key == "notify_timeout_ms") {
            try {
                (key == "persistent_workspaces" ? persistent_workspaces : notify_timeout_ms) = std::stoi(val);
            } catch (...) {
                fprintf(stderr, "eclipse: %s:%d: `%s` needs a number\n", path.c_str(), lineno, key.c_str());
            }
        }
        else fprintf(stderr, "eclipse: %s:%d: unknown setting `%s`\n", path.c_str(), lineno, key.c_str());
    }
}
