#pragma once
#include <string>

// Settings read from ~/.config/eclipse/eclipse.conf (simple `key = value` lines).
// Anything missing keeps the default below.
struct Config {
    std::string terminal     = "foot";   // must accept a command after it, like `foot btop`
    std::string claude       = "foot --app-id eclipse-claude claude";
    std::string system_mon   = "foot --app-id eclipse-float btop";
    std::string network      = "foot --app-id eclipse-float nmtui";
    std::string audio        = "pavucontrol";
    std::string power_menu   = "eclipse-launch --power";
    std::string clock_format = "%a %d %b  %H:%M";
    int         persistent_workspaces = 5;   // always show 1..N
    int         notify_timeout_ms     = 5000;

    void load();
};

Config& config();
