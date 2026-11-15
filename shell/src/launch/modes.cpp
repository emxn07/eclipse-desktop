// The rows each panel shows, read fresh from the system every time it opens or changes.

#include <signal.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>

#include "config.hpp"
#include "icons.hpp"
#include "panel.hpp"
#include "util.hpp"

namespace fs = std::filesystem;

// ------------------------------------------------------------------ helpers
std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out + "'";
}

void tell_eclipsed(const char* sig) { util::capture(std::string("pkill -") + sig + " -x eclipsed"); }

namespace {

std::string cap(const std::string& cmd) { return util::capture(cmd).value_or(""); }

// Run several commands at once and wait for all of them: a panel that needs four readings
// takes as long as the slowest one instead of all four added up.
std::vector<std::string> cap_all(const std::vector<std::string>& cmds) {
    std::vector<std::future<std::string>> jobs;
    for (auto& c : cmds) jobs.push_back(std::async(std::launch::async, [c] { return cap(c); }));
    std::vector<std::string> out;
    for (auto& j : jobs) out.push_back(j.get());
    return out;
}
bool        have(const std::string& prog) { return !cap("command -v " + prog).empty(); }

std::vector<std::string> lines_of(const std::string& s) {
    std::vector<std::string> v;
    std::istringstream       in(s);
    for (std::string l; std::getline(in, l);)
        if (!l.empty()) v.push_back(l);
    return v;
}

std::string runtime_file(const char* name) { return util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/" + name; }

Item header(const std::string& t) { Item i; i.kind = Kind::Header; i.title = t; return i; }
Item info(const std::string& t, const std::string& sub = "", const char* ic = nullptr, theme::Color c = theme::subtext) {
    Item i; i.kind = Kind::Info; i.title = t; i.subtitle = sub; i.icon = ic; i.icon_color = c; return i;
}
Item action(const std::string& t, const std::string& sub, const char* ic, theme::Color c, std::function<bool()> run) {
    Item i; i.title = t; i.subtitle = sub; i.icon = ic; i.icon_color = c; i.run = std::move(run); return i;
}
Item command(const std::string& t, const std::string& sub, const char* ic, theme::Color c, const std::string& cmd) {
    Item i; i.title = t; i.subtitle = sub; i.icon = ic; i.icon_color = c; i.command = cmd; return i;
}
Item toggle(const std::string& t, const std::string& sub, const char* ic, bool on, std::function<void(bool)> f) {
    Item i; i.kind = Kind::Toggle; i.title = t; i.subtitle = sub; i.icon = ic; i.icon_color = theme::lavender;
    i.on = on; i.toggle = std::move(f); return i;
}
Item slider(const std::string& t, const char* ic, int v, std::function<void(int)> f) {
    Item i; i.kind = Kind::Slider; i.title = t; i.icon = ic; i.icon_color = theme::lavender;
    i.value = std::clamp(v, 0, 100); i.set = std::move(f); return i;
}

// Run something in the background and pop up a notification saying how it went.
std::string with_result(const std::string& cmd, const std::string& ok, const std::string& fail, const std::string& why = "") {
    return "if " + cmd + " >/dev/null 2>&1; then notify-send -a Eclipse " + shell_quote(ok) +
           "; else notify-send -u critical -a Eclipse " + shell_quote(fail) + (why.empty() ? "" : " " + shell_quote(why)) +
           "; fi; pkill -USR1 -x eclipsed";
}

// "Volume: 0.45 [MUTED]" from wpctl
void parse_volume(const std::string& out, int& percent, bool& muted) {
    double v = 0;
    percent         = sscanf(out.c_str(), "Volume: %lf", &v) == 1 ? (int)std::lround(v * 100) : -1;
    muted           = out.find("MUTED") != std::string::npos;
}

// ------------------------------------------------------------------ launcher
void add_settings_apps(std::vector<App>& apps) {
    // "eclipse:" commands open another panel instead of running a program
    apps.push_back({"eclipse-settings", "Settings", "", "Bar, clock, wallpaper, notifications",
                    "settings preferences config control panel bar widgets", "eclipse:settings", false});
    apps.push_back({"eclipse-keys", "Keyboard shortcuts", "", "Every key combination, searchable",
                    "keybinds shortcuts hotkeys help cheat sheet", "eclipse:keys", false});
    apps.push_back({"eclipse-wallpaper", "Change wallpaper", "", "Pick a picture for the desktop",
                    "wallpaper background picture", "eclipse:wallpaper", false});
    apps.push_back({"eclipse-wifi", "Wi-Fi", "", "Connect to a network", "wifi network internet wireless", "eclipse:wifi", false});
    apps.push_back({"eclipse-bluetooth", "Bluetooth", "", "Connect headphones and other devices",
                    "bluetooth headphones earbuds speaker", "eclipse:bluetooth", false});
    apps.push_back({"eclipse-audio", "Sound", "", "Volume, microphone and output device",
                    "sound audio volume speakers microphone output", "eclipse:audio", false});
    apps.push_back({"eclipse-power", "Power", "", "Lock, log out, suspend, restart, shut down",
                    "power shutdown restart reboot logout lock suspend sleep", "eclipse:power", false});
}

Item app_item(Panel& p, const App& a) {
    Item it;
    it.title      = a.name;
    it.subtitle   = a.comment.empty() ? a.generic : a.comment;
    it.history_id = a.id;
    if (a.exec.rfind("eclipse:", 0) == 0) {
        Mode m;
        mode_from_flag("--" + a.exec.substr(8), m);
        it.icon       = mode_info(m).icon;
        it.icon_color = theme::lavender;
        it.run        = [&p, m, id = a.id] { p.history.bump(id); p.switch_to(m); return true; };
    } else {
        it.command = a.terminal ? config().terminal + " " + a.exec : a.exec;
    }
    return it;
}

std::vector<Item> app_results(Panel& p) {
    std::vector<Item> out;
    auto claude = [&](const std::string& prompt) {
        Item it = command("Ask Claude", prompt.empty() ? "Type what you want done, e.g. ? download the Arch ISO" : prompt,
                          icon::claude, theme::peach, prompt.empty() ? "" : config().claude + " " + shell_quote(prompt));
        out.push_back(it);
    };
    if (!p.query.empty() && p.query[0] == '?') {
        claude(util::trim(p.query.substr(1)));
        return out;
    }
    std::string q = lower(util::trim(p.query));
    std::vector<std::pair<int, const App*>> scored;
    for (auto& a : p.apps)
        if (int s = score(a, q)) scored.push_back({s + p.history.count(a.id) * 25, &a});
    std::stable_sort(scored.begin(), scored.end(), [](auto& x, auto& y) {
        if (x.first != y.first) return x.first > y.first;
        return lower(x.second->name) < lower(y.second->name);
    });
    for (auto& [s, a] : scored) out.push_back(app_item(p, *a));
    if (!q.empty()) claude(util::trim(p.query)); // always offer Claude last
    return out;
}

// ------------------------------------------------------------------ power
std::vector<Item> power_items() {
    return {
        command("Lock", "Lock the screen", icon::lock, theme::lavender, "pidof hyprlock || hyprlock"),
        command("Log out", "End the session", icon::logout, theme::blue, "hyprctl dispatch 'hl.dsp.exit()'"),
        command("Suspend", "Sleep, keeping your work open", icon::sleep, theme::teal, "systemctl suspend"),
        command("Restart", "Restart the computer", icon::restart, theme::peach, "systemctl reboot"),
        command("Shut down", "Turn the computer off", icon::power, theme::red, "systemctl poweroff"),
    };
}

// ------------------------------------------------------------------ wallpaper
std::vector<Item> wallpaper_items(Panel& p) {
    std::vector<Item>   items;
    std::error_code     ec;
    fs::path            current = fs::weakly_canonical(expand_home(config().wallpaper), ec);
    std::set<std::string> seen;
    for (std::string dir : {expand_home(config().wallpaper_dir), util::home() + "/.config/hypr/wallpapers"}) {
        std::vector<fs::path> files;
        for (auto& e : fs::directory_iterator(dir, ec)) {
            std::string ext = lower(e.path().extension().string());
            if (e.is_regular_file(ec) && (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp"))
                files.push_back(fs::weakly_canonical(e.path(), ec));
        }
        std::sort(files.begin(), files.end());
        for (auto& f : files) {
            if (!seen.insert(f.string()).second) continue;
            bool        now  = f == current;
            std::string path = f.string();
            items.push_back(action(f.stem().string(), now ? "on the desktop now" : "", now ? icon::check_circle : icon::image,
                                   now ? theme::green : theme::blue, [&p, path] {
                                       config_set("wallpaper", path);
                                       tell_eclipsed("USR2");
                                       config().load();
                                       p.rebuild(); // stay open so you can try a few
                                       return true;
                                   }));
        }
    }
    if (items.empty())
        items.push_back(info("No pictures found", "Put some in " + config().wallpaper_dir + " (set in Settings file)", icon::info));
    return items;
}

// ------------------------------------------------------------------ notifications
bool dnd_on() {
    std::ifstream f(runtime_file("eclipse-state"));
    for (std::string l; std::getline(f, l);)
        if (l == "dnd=1") return true;
    return false;
}

std::vector<Item> notification_items(Panel& p) {
    std::vector<Item> items;
    items.push_back(toggle("Do Not Disturb", "Only urgent notifications pop up", icon::bell_off, dnd_on(),
                           [](bool) { tell_eclipsed("RTMIN+2"); usleep(100000); }));

    std::vector<Item> notes;
    std::ifstream     f(runtime_file("eclipse-notifications"));
    auto unescape = [](const std::string& s) {
        std::string o;
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                char n = s[++i];
                o += n == 't' ? '\t' : n == 'n' ? '\n' : n;
            } else o += s[i];
        }
        return o;
    };
    long now = time(nullptr);
    for (std::string line; std::getline(f, line);) {
        std::vector<std::string> col;
        size_t start = 0, tab;
        while ((tab = line.find('\t', start)) != std::string::npos) { col.push_back(line.substr(start, tab - start)); start = tab + 1; }
        col.push_back(line.substr(start));
        if (col.size() < 4) continue;
        long        ago  = now - std::atol(col[0].c_str());
        std::string when = ago < 60 ? "just now" : ago < 3600 ? std::to_string(ago / 60) + " min ago"
                         : ago < 86400 ? std::to_string(ago / 3600) + " h ago" : std::to_string(ago / 86400) + " d ago";
        std::string app = unescape(col[1]), summary = unescape(col[2]), body = unescape(col[3]);
        std::string flat = body;
        std::replace(flat.begin(), flat.end(), '\n', ' ');
        notes.push_back(command(summary.empty() ? app : summary,
                                (app.empty() ? "" : app + " · ") + when + (flat.empty() ? "" : " · " + flat), icon::bell,
                                theme::peach,
                                "printf '%s' " + shell_quote(summary + (body.empty() ? "" : "\n" + body)) + " | wl-copy"));
    }
    if (notes.empty()) {
        items.push_back(info("You're all caught up", "New notifications show here", icon::check_circle, theme::green));
    } else {
        items.push_back(action("Clear all", "", icon::broom, theme::subtext, [&p] {
            tell_eclipsed("RTMIN+3");
            std::ofstream(runtime_file("eclipse-notifications"), std::ios::trunc);
            p.rebuild();
            return true;
        }));
        items.push_back(header("Recent · click one to copy it"));
        items.insert(items.end(), notes.begin(), notes.end());
    }
    return items;
}

// ------------------------------------------------------------------ wifi
std::vector<std::string> nmcli_fields(const std::string& line) {
    std::vector<std::string> f(1);
    for (size_t i = 0; i < line.size(); i++) {
        if (line[i] == '\\' && i + 1 < line.size()) f.back() += line[++i];
        else if (line[i] == ':') f.emplace_back();
        else f.back() += line[i];
    }
    return f;
}

std::vector<Item> wifi_items(Panel& p) {
    std::vector<Item> items;
    auto r = cap_all({"nmcli radio wifi", "nmcli -t -f NAME,TYPE connection show",
                      "nmcli -t -f IN-USE,SSID,SIGNAL,SECURITY device wifi list --rescan no"});
    bool on = r[0] == "enabled";
    items.push_back(toggle("Wi-Fi", "", icon::wifi[3], on, [&p](bool v) {
        cap(std::string("nmcli radio wifi ") + (v ? "on" : "off"));
        if (v) usleep(1500000); // give it a moment to find networks
        tell_eclipsed("USR1");
        p.rebuild();
    }));
    Item settings = command("More network settings", "Hidden networks, eduroam-style logins, VPN", icon::cog,
                            theme::subtext, config().network);
    if (!on) {
        items.push_back(settings);
        return items;
    }

    std::set<std::string> saved;
    for (auto& l : lines_of(r[1])) {
        auto f = nmcli_fields(l);
        if (f.size() >= 2 && f[1] == "802-11-wireless") saved.insert(f[0]);
    }
    struct Net { std::string ssid, security; int signal = 0; bool in_use = false; };
    std::vector<Net> nets;
    for (auto& l : lines_of(r[2])) {
        auto f = nmcli_fields(l);
        if (f.size() < 4 || f[1].empty()) continue; // hidden networks have no name
        Net  n{f[1], f[3], std::atoi(f[2].c_str()), f[0] == "*"};
        auto it = std::find_if(nets.begin(), nets.end(), [&](auto& x) { return x.ssid == n.ssid; });
        if (it == nets.end()) nets.push_back(n);
        else { it->signal = std::max(it->signal, n.signal); it->in_use |= n.in_use; } // several access points
    }
    std::stable_sort(nets.begin(), nets.end(), [](auto& a, auto& b) { return a.in_use != b.in_use ? a.in_use : a.signal > b.signal; });

    items.push_back(header(nets.empty() ? "Looking for networks… reopen in a moment" : "Networks"));
    for (auto& n : nets) {
        bool        open = n.security.empty() || n.security == "--";
        bool        ent  = n.security.find("802.1X") != std::string::npos;
        std::string sig  = std::to_string(n.signal) + "%";
        const char* ic   = icon::wifi[std::clamp(n.signal / 25, 0, 3)];
        std::string ok = "Connected to " + n.ssid, fail = "Couldn't connect to " + n.ssid;
        if (n.in_use) {
            items.push_back(action(n.ssid, "connected · " + sig, ic, theme::green, [] { return true; }));
        } else if (saved.count(n.ssid)) {
            items.push_back(command(n.ssid, "saved · " + sig, ic, theme::teal,
                                    with_result("nmcli connection up id " + shell_quote(n.ssid), ok, fail)));
        } else if (open) {
            items.push_back(command(n.ssid, "open · " + sig, ic, theme::teal,
                                    with_result("nmcli device wifi connect " + shell_quote(n.ssid), ok, fail)));
        } else if (ent) {
            items.push_back(command(n.ssid, "needs a username · opens network settings", ic, theme::teal, config().network));
        } else {
            std::string ssid = n.ssid;
            items.push_back(action(n.ssid, "password · " + sig, ic, theme::teal, [&p, ssid] {
                p.pw_ssid = ssid;
                p.query.clear();
                return true;
            }));
        }
    }
    items.push_back(settings);
    util::spawn("nmcli device wifi rescan"); // fresher list next time
    return items;
}

// ------------------------------------------------------------------ bluetooth
std::vector<Item> bluetooth_items(Panel& p) {
    std::vector<Item> items;
    auto r = cap_all({"bluetoothctl show", "bluetoothctl devices Connected", "bluetoothctl devices Paired",
                      "command -v blueman-manager"});
    std::string& show = r[0];
    if (show.empty() || show.find("Controller") == std::string::npos) {
        items.push_back(info("No Bluetooth adapter found", "Is Bluetooth turned on in the BIOS / service running?", icon::bt_off));
        return items;
    }
    bool powered = show.find("Powered: yes") != std::string::npos;
    items.push_back(toggle("Bluetooth", "", icon::bt, powered, [&p](bool v) {
        cap(std::string("bluetoothctl power ") + (v ? "on" : "off"));
        p.rebuild();
    }));
    bool        blueman  = !r[3].empty();
    std::string pair_cmd = blueman ? "blueman-manager" : "foot --app-id eclipse-float bluetoothctl";
    if (powered) {
        std::set<std::string> connected;
        for (auto& l : lines_of(r[1]))
            if (l.rfind("Device ", 0) == 0) connected.insert(l.substr(7, 17));
        auto paired = lines_of(r[2]);
        items.push_back(header(paired.empty() ? "No paired devices yet" : "Your devices"));
        for (auto& l : paired) {
            if (l.rfind("Device ", 0) != 0 || l.size() < 25) continue;
            std::string mac = l.substr(7, 17), name = l.substr(25);
            bool        on  = connected.count(mac);
            items.push_back(command(name, on ? "connected · click to disconnect" : "click to connect", on ? icon::bt_on : icon::headphones,
                                    on ? theme::green : theme::blue,
                                    on ? with_result("bluetoothctl disconnect " + mac, "Disconnected " + name, "Couldn't disconnect " + name)
                                       : with_result("bluetoothctl connect " + mac, "Connected to " + name, "Couldn't connect to " + name,
                                                     "Is it switched on and nearby?")));
        }
    }
    items.push_back(command("Pair a new device", blueman ? "" : "type: scan on, then pair <address>", icon::plus,
                            theme::subtext, pair_cmd));
    return items;
}

// ------------------------------------------------------------------ sound
std::vector<Item> audio_items(Panel& p) {
    std::vector<Item> items;
    int  vol, micv;
    bool muted, micm;
    auto r = cap_all({"wpctl get-volume @DEFAULT_AUDIO_SINK@", "wpctl get-volume @DEFAULT_AUDIO_SOURCE@",
                      "pactl -f json list sinks", "pactl get-default-sink"});
    parse_volume(r[0], vol, muted);
    parse_volume(r[1], micv, micm);

    if (vol >= 0) {
        items.push_back(slider("Volume", muted ? icon::vol_mute : icon::vol_hi, vol, [](int v) {
            cap("wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ " + std::to_string(v) + "%");
            tell_eclipsed("USR1");
        }));
        if (!muted) items.back().done = play_volume_sound; // hear the new level
        items.push_back(toggle("Mute", "", icon::vol_mute, muted, [&p](bool v) {
            cap(std::string("wpctl set-mute @DEFAULT_AUDIO_SINK@ ") + (v ? "1" : "0"));
            tell_eclipsed("USR1");
            p.rebuild();
        }));
    } else {
        items.push_back(info("No sound output found", "", icon::vol_mute));
    }
    if (micv >= 0) {
        items.push_back(slider("Microphone", micm ? icon::mic_off : icon::mic, micv, [](int v) {
            cap("wpctl set-volume -l 1 @DEFAULT_AUDIO_SOURCE@ " + std::to_string(v) + "%");
        }));
        items.push_back(toggle("Mute microphone", "", icon::mic_off, micm, [&p](bool v) {
            cap(std::string("wpctl set-mute @DEFAULT_AUDIO_SOURCE@ ") + (v ? "1" : "0"));
            p.rebuild();
        }));
    }

    // Output devices, with the long shared part of their names trimmed off
    try {
        auto        sinks = nlohmann::json::parse(r[2]);
        std::string def   = r[3];
        std::vector<std::pair<std::string, std::string>> outs; // name, description
        for (auto& s : sinks) outs.push_back({s.value("name", ""), s.value("description", "")});
        if (outs.size() > 1) {
            std::string pre = outs[0].second;
            for (auto& o : outs) {
                size_t i = 0;
                while (i < pre.size() && i < o.second.size() && pre[i] == o.second[i]) i++;
                pre.resize(i);
            }
            pre = pre.substr(0, pre.rfind(' ') == std::string::npos ? 0 : pre.rfind(' ') + 1);
            for (auto& o : outs)
                if (o.second.size() > pre.size()) o.second = o.second.substr(pre.size());
        }
        for (auto& o : outs) // "(Stereo)" tells nobody anything
            if (auto at = o.second.find(" (Stereo)"); at != std::string::npos) o.second.erase(at, 9);
        if (!outs.empty()) items.push_back(header("Play sound through"));
        for (auto& [name, desc] : outs) {
            bool        cur = name == def;
            std::string d   = lower(desc + name);
            const char* ic  = d.find("hdmi") != std::string::npos || d.find("displayport") != std::string::npos ? icon::monitor
                            : d.find("bluez") != std::string::npos || d.find("headphone") != std::string::npos ? icon::headphones
                            : icon::speaker;
            std::string n = name;
            items.push_back(action(desc, cur ? "in use" : "", cur ? icon::check_circle : ic, cur ? theme::green : theme::blue, [&p, n] {
                cap("pactl set-default-sink " + shell_quote(n));
                tell_eclipsed("USR1");
                p.rebuild();
                return true;
            }));
        }
    } catch (...) {
    }
    items.push_back(command("Advanced mixer", "Per-app volume and devices", icon::tune, theme::subtext, config().audio));
    return items;
}

// ------------------------------------------------------------------ brightness
std::vector<Item> brightness_items(Panel& p) {
    std::vector<Item> items;
    // brightnessctl -m: "intel_backlight,backlight,19393,100%,19393"
    auto f = lines_of(cap("brightnessctl -m -c backlight"));
    int  pct = -1;
    if (!f.empty()) {
        std::stringstream ss(f[0]);
        std::string       part;
        for (int i = 0; std::getline(ss, part, ','); i++)
            if (i == 3) pct = std::atoi(part.c_str());
    }
    if (pct < 0) items.push_back(info("This screen's brightness can't be changed here", "Use the buttons on the monitor", icon::sun));
    else
        items.push_back(slider("Brightness", icon::sun, pct, [](int v) {
            cap("brightnessctl -q set " + std::to_string(std::max(v, 1)) + "%"); // never all the way to black
            tell_eclipsed("USR1");
        }));
    if (have("hyprsunset")) {
        bool on = !cap("pgrep -x hyprsunset").empty();
        items.push_back(toggle("Night light", "Warmer colours, easier on the eyes at night", icon::night, on, [&p](bool v) {
            if (v) util::spawn("hyprsunset -t 4000");
            else cap("pkill -x hyprsunset");
            usleep(150000);
            p.rebuild();
        }));
    }
    return items;
}

// ------------------------------------------------------------------ battery
std::vector<Item> battery_items(Panel& p) {
    std::vector<Item> items;
    std::string       bat;
    std::error_code   ec;
    for (auto& e : fs::directory_iterator("/sys/class/power_supply", ec))
        if (e.path().filename().string().rfind("BAT", 0) == 0) { bat = e.path().string(); break; }
    auto rd = [&](const char* f) { return util::trim(util::read_file(bat + "/" + f).value_or("")); };
    if (bat.empty()) {
        items.push_back(info("No battery", "This computer runs on mains power", icon::plug));
    } else {
        int         pct    = std::atoi(rd("capacity").c_str());
        std::string status = rd("status");
        // time left: energy/power (µWh/µW) or charge/current (µAh/µA)
        double now  = std::atof(rd("energy_now").c_str()), rate = std::atof(rd("power_now").c_str());
        double full = std::atof(rd("energy_full").c_str());
        if (now <= 0) { now = std::atof(rd("charge_now").c_str()); rate = std::atof(rd("current_now").c_str()); full = std::atof(rd("charge_full").c_str()); }
        auto hm = [](double h) {
            int m = (int)std::lround(h * 60);
            return m >= 60 ? std::to_string(m / 60) + " h " + std::to_string(m % 60) + " min" : std::to_string(m) + " min";
        };
        std::string sub;
        if (status == "Discharging") sub = rate > 0 ? "on battery · about " + hm(now / rate) + " left" : "on battery";
        else if (status == "Charging") sub = rate > 0 && full > now ? "charging · full in about " + hm((full - now) / rate) : "charging";
        else if (status == "Full") sub = "plugged in · full";
        else if (status == "Not charging") sub = "plugged in · held here to look after the battery";
        else sub = lower(status);
        items.push_back(info(std::to_string(pct) + "%", sub, status == "Discharging" ? icon::bat_full : icon::plug,
                             pct <= 15 && status == "Discharging" ? theme::red : theme::green));
    }
    // Power modes straight from power-profiles-daemon over D-Bus (powerprofilesctl takes ~0.2 s to start)
    std::string bus;
    for (const char* b : {"org.freedesktop.UPower.PowerProfiles /org/freedesktop/UPower/PowerProfiles org.freedesktop.UPower.PowerProfiles",
                          "net.hadess.PowerProfiles /net/hadess/PowerProfiles net.hadess.PowerProfiles"})
        if (!cap(std::string("busctl get-property ") + b + " ActiveProfile").empty()) { bus = b; break; }
    if (!bus.empty()) {
        std::string cur = cap("busctl get-property " + bus + " ActiveProfile"); // s "balanced"
        cur = cur.size() > 3 ? cur.substr(3, cur.size() - 4) : "";
        std::string list = cap("busctl --json=short get-property " + bus + " Profiles");
        items.push_back(header("Power mode"));
        struct P { const char* id; const char* name; const char* sub; const char* ic; };
        for (P m : {P{"power-saver", "Power saver", "Longest battery life", icon::leaf},
                    P{"balanced", "Balanced", "The usual", icon::balance},
                    P{"performance", "Performance", "Fastest, uses more power", icon::rocket}}) {
            if (list.find(std::string("\"") + m.id + "\"") == std::string::npos) continue;
            bool        on = cur == m.id;
            std::string id = m.id;
            items.push_back(action(m.name, on ? std::string("on · ") + m.sub : m.sub, on ? icon::check_circle : m.ic,
                                   on ? theme::green : theme::blue, [&p, id, bus] {
                                       cap("busctl set-property " + bus + " ActiveProfile s " + id);
                                       p.rebuild();
                                       return true;
                                   }));
        }
    }
    return items;
}

// ------------------------------------------------------------------ media
std::vector<Item> media_items(Panel& p) {
    std::vector<Item> items;
    auto              m = p.status.media();
    if (!m.ok) {
        items.push_back(info("Nothing is playing", "Play something in Spotify, a browser or any music app", icon::music_off,
                             theme::overlay0));
        return items;
    }
    std::string from = m.player.substr(m.player.rfind('.') + 1);
    items.push_back(info(m.title.empty() ? "Unknown track" : m.title,
                         (m.artist.empty() ? "" : m.artist + " · ") + from, icon::music, m.playing ? theme::teal : theme::overlay0));
    auto ctl = [&p, player = m.player](const char* method) {
        return [&p, player, method] {
            p.status.media_command(player, method);
            usleep(200000); // let the player catch up before reading it again
            p.rebuild();
            return true;
        };
    };
    items.push_back(action(m.playing ? "Pause" : "Play", "", m.playing ? icon::pause : icon::play, theme::lavender, ctl("PlayPause")));
    items.push_back(action("Next", "", icon::next, theme::subtext, ctl("Next")));
    items.push_back(action("Previous", "", icon::prev, theme::subtext, ctl("Previous")));
    return items;
}

// ------------------------------------------------------------------ clipboard
std::vector<Item> clipboard_items(Panel& p) {
    std::vector<Item> items;
    auto              entries = lines_of(cap("cliphist list | head -n 200"));
    for (auto& line : entries) {
        auto        tab     = line.find('\t');
        std::string preview = tab == std::string::npos ? line : line.substr(tab + 1);
        bool        img     = preview.rfind("[[ binary data", 0) == 0;
        Item it = command(img ? "Picture" : util::trim(preview), img ? preview.substr(15, preview.size() - 18) : "",
                          img ? icon::image : icon::clipboard, img ? theme::blue : theme::subtext,
                          "printf '%s' " + shell_quote(line) + " | cliphist decode | wl-copy");
        it.remove = [&p, line] {
            cap("printf '%s' " + shell_quote(line) + " | cliphist delete");
            p.rebuild();
        };
        items.push_back(std::move(it));
    }
    if (items.empty()) items.push_back(info("Nothing copied yet", "Things you copy show up here", icon::clipboard));
    else items.push_back(action("Clear clipboard history", "", icon::broom, theme::subtext, [&p] {
             cap("cliphist wipe");
             p.rebuild();
             return true;
         }));
    return items;
}

// ------------------------------------------------------------------ settings
struct Widget { const char* id; const char* label; };
const Widget WIDGETS[] = {
    {"claude", "Claude button"},     {"logo", "Arch logo"},          {"search", "Search"},
    {"wallpaper", "Wallpaper picker"}, {"workspaces", "Workspaces"}, {"title", "Window title"},
    {"clock", "Clock"},              {"media", "Now playing"},       {"notifications", "Notifications"},
    {"clipboard", "Clipboard"},      {"network", "Wi-Fi"},           {"bluetooth", "Bluetooth"},
    {"volume", "Volume"},            {"brightness", "Brightness"},   {"battery", "Battery"},
    {"cpu", "CPU use"},              {"memory", "Memory use"},       {"power", "Power button"},
};

std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> w;
    std::istringstream       in(s);
    for (std::string x; in >> x;) w.push_back(x);
    return w;
}
std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (auto& x : v) s += (s.empty() ? "" : " ") + x;
    return s;
}

bool widget_shown(const std::string& id) {
    auto& c = config();
    for (auto* side : {&c.bar_left, &c.bar_center, &c.bar_right}) {
        auto w = words(*side);
        if (std::find(w.begin(), w.end(), id) != w.end()) return true;
    }
    return false;
}

// Show or hide a widget, keeping the order you have. A widget that comes back goes to
// its usual side, next to the widgets it normally sits beside.
void set_widget(const std::string& id, bool show) {
    auto&       c = config();
    Config      d;
    const char* keys[3]  = {"bar_left", "bar_center", "bar_right"};
    std::string* cur[3]  = {&c.bar_left, &c.bar_center, &c.bar_right};
    std::string* defs[3] = {&d.bar_left, &d.bar_center, &d.bar_right};
    if (!show) {
        for (int s = 0; s < 3; s++) {
            auto w = words(*cur[s]);
            auto it = std::find(w.begin(), w.end(), id);
            if (it != w.end()) { w.erase(it); config_set(keys[s], join(w)); }
        }
        return;
    }
    if (widget_shown(id)) return;
    int side = 2;
    for (int s = 0; s < 3; s++) {
        auto w = words(*defs[s]);
        if (std::find(w.begin(), w.end(), id) != w.end()) side = s;
    }
    auto def = words(*defs[side]);
    auto w   = words(*cur[side]);
    auto pos = std::find(def.begin(), def.end(), id);
    size_t at = 0; // after the nearest widget that normally comes before it
    for (auto it = def.begin(); it != pos; ++it) {
        auto f = std::find(w.begin(), w.end(), *it);
        if (f != w.end()) at = f - w.begin() + 1;
    }
    w.insert(w.begin() + std::min(at, w.size()), id);
    config_set(keys[side], join(w));
}

std::vector<Item> settings_items(Panel& p) {
    std::vector<Item> items;
    auto& c = config();

    items.push_back(header("Look"));
    items.push_back(action("Wallpaper", "Pick a picture for the desktop", icon::images, theme::blue,
                           [&p] { p.switch_to(Mode::Wallpaper); return true; }));

    items.push_back(header("Clock"));
    bool h24  = c.clock_format.find("%H") != std::string::npos || c.clock_format.find("%R") != std::string::npos;
    bool date = c.clock_format.find("%d") != std::string::npos;
    auto set_clock = [](bool h24, bool date) {
        config_set("clock_format", std::string(date ? "%a %d %b  " : "") + (h24 ? "%H:%M" : "%I:%M %p"));
    };
    items.push_back(toggle("24-hour clock", "", icon::clock, h24, [&p, set_clock, date](bool v) { set_clock(v, date); config().load(); p.rebuild(); }));
    items.push_back(toggle("Show the date", "", icon::calendar, date, [&p, set_clock, h24](bool v) { set_clock(h24, v); config().load(); p.rebuild(); }));

    items.push_back(header("Notifications"));
    items.push_back(toggle("Do Not Disturb", "Only urgent notifications pop up", icon::bell_off, dnd_on(),
                           [&p](bool) { tell_eclipsed("RTMIN+2"); usleep(100000); p.rebuild(); }));

    items.push_back(header("Dock"));
    bool dock_on = c.dock != "off";
    items.push_back(toggle("Show the dock", "Your favourite apps along the bottom", icon::dock, dock_on, [&p](bool v) {
        config_set("dock", v ? "always" : "off");
        config().load();
        p.rebuild();
    }));
    if (dock_on) {
        items.push_back(toggle("Hide it until you point at the bottom", "More room for windows", icon::dock,
                               c.dock == "autohide", [&p](bool v) {
                                   config_set("dock", v ? "autohide" : "always");
                                   config().load();
                                   p.rebuild();
                               }));
        items.push_back(action("Choose dock apps", "", icon::pin, theme::blue, [&p] { p.switch_to(Mode::Dock); return true; }));
    }

    items.push_back(header("Sound"));
    items.push_back(toggle("Play a sound when the volume changes", "So you can hear the new level", icon::vol_hi,
                           c.volume_sound != "off", [&p](bool v) {
                               config_set("volume_sound", v ? Config().volume_sound : "off");
                               config().load();
                               p.rebuild();
                           }));

    items.push_back(header("Show on the bar"));
    for (auto& w : WIDGETS) {
        std::string id = w.id;
        items.push_back(toggle(w.label, "", icon::dock_top, widget_shown(id), [&p, id](bool v) {
            set_widget(id, v);
            config().load();
            p.rebuild();
        }));
    }

    items.push_back(header("Help and more"));
    items.push_back(action("Keyboard shortcuts", "Every key combination", icon::keyboard, theme::blue,
                           [&p] { p.switch_to(Mode::Keys); return true; }));
    items.push_back(command("Edit the settings file", "Everything above, plus which apps things open", icon::file_edit,
                            theme::subtext, c.editor + " " + shell_quote(Config::path())));
    items.push_back(command("Edit keybinds and Hyprland", "~/.config/hypr", icon::pencil, theme::subtext,
                            c.editor + " " + shell_quote(util::home() + "/.config/hypr")));
    return items;
}

// ------------------------------------------------------------------ dock apps
std::vector<Item> dock_items(Panel& p) {
    std::vector<Item> items;
    if (p.apps.empty()) p.apps = load_apps();
    auto pinned = words(config().dock_apps);
    auto id_of  = [](const App& a) {
        std::string id = a.id;
        if (id.size() > 8 && id.compare(id.size() - 8, 8, ".desktop") == 0) id.resize(id.size() - 8);
        return id;
    };
    auto set_pinned = [&p, pinned, id_of](const App& a, bool on) {
        auto list = pinned;
        std::string id = id_of(a);
        list.erase(std::remove_if(list.begin(), list.end(), [&](auto& x) { const App* f = find_app(p.apps, x); return x == id || (f && f->id == a.id); }), list.end());
        if (on) list.push_back(id);
        config_set("dock_apps", join(list));
        config().load();
        p.rebuild();
    };
    // What's on the dock first, in dock order; then everything else A to Z
    std::vector<const App*> on, off;
    for (auto& key : pinned)
        if (const App* a = find_app(p.apps, key)) on.push_back(a);
    for (auto& a : p.apps)
        if (a.exec.rfind("eclipse:", 0) != 0 && std::find(on.begin(), on.end(), &a) == on.end()) off.push_back(&a);
    std::sort(off.begin(), off.end(), [](auto* x, auto* y) { return lower(x->name) < lower(y->name); });
    items.push_back(header(on.empty() ? "Nothing on the dock yet" : "On the dock"));
    for (auto* a : on) items.push_back(toggle(a->name, a->comment, icon::app, true, [a, set_pinned](bool v) { set_pinned(*a, v); }));
    items.push_back(header("Add to the dock"));
    for (auto* a : off) items.push_back(toggle(a->name, a->comment, icon::app, false, [a, set_pinned](bool v) { set_pinned(*a, v); }));
    return items;
}

// ------------------------------------------------------------------ keyboard shortcuts
std::string pretty_key(std::string k) {
    static const std::pair<const char*, const char*> names[] = {
        {"Return", "Enter"}, {"Escape", "Esc"}, {"slash", "/"}, {"Print", "Print Screen"}, {"Page_Up", "Page Up"},
        {"Page_Down", "Page Down"}, {"mouse:272", "left-drag"}, {"mouse:273", "right-drag"}, {"mouse_down", "scroll down"},
        {"mouse_up", "scroll up"}, {"Backslash", "\\"}, {"backslash", "\\"}, {"Comma", ","}, {"comma", ","},
        {"Period", "."}, {"period", "."}, {"Minus", "-"}, {"minus", "-"}, {"Equal", "="}, {"equal", "="},
        {"Space", "Space"}, {"space", "Space"}, {"TAB", "Tab"}, {"Tab", "Tab"}, {"BackSpace", "Backspace"},
        {"Backspace", "Backspace"}, {"left", "←"}, {"right", "→"}, {"up", "↑"}, {"down", "↓"},
        {"Left", "←"}, {"Right", "→"}, {"Up", "↑"}, {"Down", "↓"}, {"Delete", "Delete"},
    };
    for (auto& [a, b] : names)
        if (k == a) return b;
    if (k.rfind("XF86", 0) == 0) { // XF86AudioRaiseVolume -> "Audio Raise Volume key"
        std::string o;
        for (size_t i = 4; i < k.size(); i++) {
            if (i > 4 && isupper((unsigned char)k[i])) o += ' ';
            o += k[i];
        }
        return o + " key";
    }
    if (k.size() == 1) return std::string(1, (char)toupper((unsigned char)k[0]));
    return k;
}

std::string combo(int mods, const std::string& key) {
    std::string s;
    auto add = [&](const char* m) { s += std::string(s.empty() ? "" : " + ") + m; };
    if (mods & 64) add("SUPER");
    if (mods & 4) add("CTRL");
    if (mods & 8) add("ALT");
    if (mods & 1) add("SHIFT");
    if (key == "SUPER_L" || key == "Super_L") return "tap SUPER";
    add(pretty_key(key).c_str());
    return s;
}

std::vector<Item> keys_items() {
    std::vector<Item> items;
    std::vector<std::pair<std::string, std::vector<std::string>>> groups; // description -> combos, in config order
    try {
        for (auto& b : nlohmann::json::parse(cap("hyprctl -j binds"))) {
            if (!b.value("has_description", false)) continue;
            std::string d = b.value("description", ""), c = combo(b.value("modmask", 0), b.value("key", ""));
            if (auto bar = d.find('|'); bar != std::string::npos) { c = d.substr(bar + 1); d = d.substr(0, bar); }
            auto it = std::find_if(groups.begin(), groups.end(), [&](auto& g) { return g.first == d; });
            if (it == groups.end()) groups.push_back({d, {c}});
            else if (std::find(it->second.begin(), it->second.end(), c) == it->second.end()) it->second.push_back(c);
        }
    } catch (...) {
    }
    for (auto& [d, cs] : groups) {
        std::string sub;
        for (size_t i = 0; i < cs.size() && i < 3; i++) sub += (i ? "   or   " : "") + cs[i];
        items.push_back(info(d, sub, icon::keyboard, theme::lavender));
        items.back().kind = Kind::Action; // selectable so you can scroll through them
        items.back().run  = [] { return true; };
    }
    if (items.empty()) items.push_back(info("Couldn't read the keybinds", "Is Hyprland running?", icon::keyboard));
    return items;
}

} // namespace

// ------------------------------------------------------------------ modes
const std::vector<ModeInfo>& all_modes() {
    static const std::vector<ModeInfo> m = {
        {Mode::Apps, "", "Search apps, or type ? to ask Claude", "\U000F0349", true, 580},
        {Mode::Power, "--power", "Power", icon::power, false, 360},
        {Mode::Wallpaper, "--wallpaper", "Wallpaper", icon::images, true, 460},
        {Mode::Notifications, "--notifications", "Notifications", icon::bell, false, 460},
        {Mode::Wifi, "--wifi", "Wi-Fi", icon::wifi[3], false, 440},
        {Mode::Bluetooth, "--bluetooth", "Bluetooth", icon::bt, false, 420},
        {Mode::Audio, "--audio", "Sound", icon::vol_hi, false, 460},
        {Mode::Brightness, "--brightness", "Brightness", icon::sun, false, 400},
        {Mode::Battery, "--battery", "Battery", icon::bat_full, false, 420},
        {Mode::Media, "--media", "Now playing", icon::music, false, 420},
        {Mode::Calendar, "--calendar", "Calendar", icon::calendar, false, 340},
        {Mode::Clipboard, "--clipboard", "Clipboard", icon::clipboard, true, 540},
        {Mode::Settings, "--settings", "Settings", icon::cog, false, 460},
        {Mode::Keys, "--keys", "Keyboard shortcuts", icon::keyboard, true, 620},
        {Mode::Dock, "--dock", "Dock apps: search, then switch on", icon::dock, true, 500},
    };
    return m;
}

const ModeInfo& mode_info(Mode m) {
    for (auto& i : all_modes())
        if (i.mode == m) return i;
    return all_modes()[0];
}

bool mode_from_flag(const std::string& flag, Mode& out) {
    for (auto& i : all_modes())
        if (flag == i.flag || (i.mode == Mode::Apps && (flag == "--apps" || flag.empty()))) { out = i.mode; return true; }
    return false;
}

std::vector<Item> build_items(Panel& p) {
    switch (p.mode) {
        case Mode::Apps:
            if (p.apps.empty()) { p.apps = load_apps(); add_settings_apps(p.apps); }
            return {};
        case Mode::Power: return power_items();
        case Mode::Wallpaper: return wallpaper_items(p);
        case Mode::Notifications: return notification_items(p);
        case Mode::Wifi: return wifi_items(p);
        case Mode::Bluetooth: return bluetooth_items(p);
        case Mode::Audio: return audio_items(p);
        case Mode::Brightness: return brightness_items(p);
        case Mode::Battery: return battery_items(p);
        case Mode::Media: return media_items(p);
        case Mode::Calendar: return {};
        case Mode::Clipboard: return clipboard_items(p);
        case Mode::Settings: return settings_items(p);
        case Mode::Keys: return keys_items();
        case Mode::Dock: return dock_items(p);
    }
    return {};
}

std::vector<Item> filter_items(Panel& p) {
    if (!p.pw_ssid.empty()) { // typing a Wi-Fi password
        std::string ssid = p.pw_ssid;
        Item it = action("Connect to " + ssid, p.query.empty() ? "type the password, then Enter · Esc goes back" : "Enter to connect",
                         icon::lock, theme::lavender, [&p, ssid] {
                             if (p.query.empty()) return true;
                             util::spawn(with_result("nmcli device wifi connect " + shell_quote(ssid) + " password " +
                                                         shell_quote(p.query),
                                                     "Connected to " + ssid, "Couldn't connect to " + ssid,
                                                     "Wrong password, or the network turned it down."));
                             return false;
                         });
        return {it};
    }
    if (p.mode == Mode::Apps) return app_results(p);
    if (!mode_info(p.mode).search || p.query.empty()) return p.items;
    std::string       q = lower(util::trim(p.query));
    std::vector<Item> out;
    for (auto& it : p.items)
        if (it.kind != Kind::Header && lower(it.title + " " + it.subtitle).find(q) != std::string::npos) out.push_back(it);
    return out;
}
