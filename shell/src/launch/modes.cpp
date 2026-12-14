// The rows each panel shows, read fresh from the system every time it opens or changes.

#include <pwd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/inotify.h>
#include <unistd.h>

#include <algorithm>
#include <optional>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>
#include <thread>

#include "backlight.hpp"
#include "calc.hpp"
#include "config.hpp"
#include "dbus.hpp"
#include "draw.hpp"
#include "icons.hpp"
#include "logo.hpp"
#include "theme.hpp"
#include "icontheme.hpp"
#include "image.hpp"
#include "ipc.hpp"
#include "panel.hpp"
#include "util.hpp"
#include "weather.hpp"

namespace fs = std::filesystem;

// ------------------------------------------------------------------ helpers

std::string tell_eclipsed(const char* command) { return ipc::send(command).value_or(""); }

namespace {

std::string cap(const std::string& cmd) { return util::capture(cmd).value_or(""); }

std::vector<std::string> lines_of(const std::string& s) {
    std::vector<std::string> v;
    std::istringstream       in(s);
    for (std::string l; std::getline(in, l);)
        if (!l.empty()) v.push_back(l);
    return v;
}

std::string runtime_file(const char* name) { return util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/" + name; }

Item header(const std::string& t) { Item i; i.kind = Kind::Header; i.title = t; return i; }
// A Settings page: a header that has its own entry in the window's sidebar
Item page(const std::string& t, const char* ic) { Item i = header(t); i.page = true; i.icon = ic; return i; }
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
Item tile(const std::string& t, const std::string& state, const char* ic, theme::Color c, bool on);

// The night light is hyprsunset (a warmer screen through Hyprland). Every switch for it goes
// through here, so that without hyprsunset installed a switch says how to get it rather than
// doing nothing.
bool night_light_installed() { return util::on_path("hyprsunset"); }
bool night_light_on() { return util::pid_of("hyprsunset") > 0; }
void set_night_light(bool on) {
    if (!night_light_installed()) {
        util::spawn("notify-send -a Eclipse -i weather-clear-night 'Night light needs hyprsunset' "
                    "'Install it with:  sudo pacman -S hyprsunset'");
        return;
    }
    if (on && !night_light_on()) util::spawn("hyprsunset -t 4000");
    else if (!on)
        if (int pid = util::pid_of("hyprsunset")) kill(pid, SIGTERM);
}
std::string night_light_state() { return !night_light_installed() ? "not installed" : night_light_on() ? "warm · 4000 K" : "off"; }

// Ask eclipsed to do something that takes a while and report how it went in a notification.
// The arguments travel as one tab-separated line (they may contain spaces). False if eclipsed
// isn't running, in which case the caller does the job itself, without the report.
bool hand_to_eclipsed(const std::vector<std::string>& words) {
    std::string line;
    for (auto& w : words) line += (line.empty() ? "" : "\t") + w;
    return ipc::send(line).has_value();
}

// ------------------------------------------------------------------ launcher
// One request to Hyprland's control socket ("" if Hyprland isn't there).
std::string hypr_request(const std::string& cmd) {
    const std::string sig = util::env_or("HYPRLAND_INSTANCE_SIGNATURE", "");
    if (sig.empty()) return "";
    const std::string path = util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/hypr/" + sig + "/.socket.sock";
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof addr.sun_path) return "";
    memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return "";
    std::string out;
    if (connect(fd, (sockaddr*)&addr, sizeof addr) == 0 && write(fd, cmd.data(), cmd.size()) == (ssize_t)cmd.size()) {
        char    buf[8192];
        ssize_t n;
        while ((n = read(fd, buf, sizeof buf)) > 0) out.append(buf, (size_t)n);
    }
    close(fd);
    return out;
}

void read_windows(Panel& p) {
    if (p.windows_read) return;
    p.windows_read = true;
    try {
        for (auto& w : nlohmann::json::parse(hypr_request("j/clients"))) {
            if (!w.value("mapped", true)) continue;
            Panel::OpenWindow x{w.value("address", ""), w.value("title", ""), w.value("class", ""), ""};
            if (w.contains("workspace")) x.workspace = w["workspace"].value("name", "");
            p.windows.push_back(std::move(x));
        }
    } catch (...) {
    }
}

// Switch to a window, bringing it back to where you are first if it was minimised
std::function<bool()> focus_window(const std::string& addr, bool minimised) {
    return [addr, minimised] {
        if (minimised) {
            std::string here = "1";
            try { here = std::to_string(nlohmann::json::parse(hypr_request("j/activeworkspace")).value("id", 1)); } catch (...) {}
            hypr_request("dispatch hl.dsp.window.move({ workspace = " + here + ", window = \"address:" + addr + "\", follow = false })");
        }
        hypr_request("dispatch hl.dsp.focus({ window = \"address:" + addr + "\" })");
        return false;
    };
}

// The installed app a window belongs to (same rules as the taskbar), for its name and icon
const App* app_of_window(const Panel& p, const std::string& cls) {
    const std::string c = lower(cls);
    for (auto& a : p.apps) {
        std::string id = lower(a.id);
        if (id.size() > 8 && id.compare(id.size() - 8, 8, ".desktop") == 0) id.resize(id.size() - 8);
        const std::string tail = id.substr(id.rfind('.') == std::string::npos ? 0 : id.rfind('.') + 1);
        if ((!a.wm_class.empty() && lower(a.wm_class) == c) || id == c || tail == c || lower(a.name) == c) return &a;
    }
    return nullptr;
}

void add_settings_apps(std::vector<App>& apps) {
    // "eclipse:" commands open another panel instead of running a program
    apps.push_back({"eclipse-settings", "Settings", "", "Bar, clock, wallpaper, notifications",
                    "settings preferences config control panel bar widgets", "eclipse:settings", false});
    apps.push_back({"eclipse-control", "Control centre", "", "Quick switches, volume, brightness, what's playing",
                    "control center centre quick settings toggles", "eclipse:control", false});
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

// The name an app has in dock_apps, if it is in the dock ("" if not)
std::string dock_name(Panel& p, const App& a) {
    std::istringstream in(config().dock_apps);
    for (std::string w; in >> w;)
        if (const App* d = find_app(p.apps, w); d && d->id == a.id) return w;
    return "";
}

Item app_item(Panel& p, const App& a) {
    Item it;
    it.title      = a.name;
    it.subtitle   = a.comment.empty() ? a.generic : a.comment;
    it.history_id = a.id;
    if (a.exec.rfind("eclipse:", 0) != 0) { // right-click (or Ctrl + D): into the dock, or out of it
        const std::string in_dock = dock_name(p, a);
        if (!in_dock.empty()) it.subtitle = "In the dock · " + it.subtitle;
        it.context = [&p, in_dock, id = a.id] {
            std::istringstream in(config().dock_apps);
            std::string        list;
            for (std::string w; in >> w;)
                if (w != in_dock) list += (list.empty() ? "" : " ") + w;
            if (in_dock.empty()) { // at the end, by its desktop file's name
                std::string name = id;
                if (name.size() > 8 && name.compare(name.size() - 8, 8, ".desktop") == 0) name.resize(name.size() - 8);
                list += (list.empty() ? "" : " ") + name;
            }
            config_set("dock_apps", list); // eclipsed sees the file change and redraws the dock
            config().load();
            p.rebuild();
        };
    }
    if (a.exec.rfind("eclipse:", 0) == 0) {
        Mode m;
        mode_from_flag("--" + a.exec.substr(8), m);
        it.icon       = mode_info(m).icon;
        it.icon_color = theme::lavender;
        it.run        = [&p, m, id = a.id] { p.history.bump(id); p.switch_to(m); return true; };
    } else {
        it.command  = a.terminal ? config().terminal + " " + a.exec : a.exec;
        it.app_icon = a.icon;
    }
    return it;
}

// ------------------------------------------------------------------ files and web addresses
// Opened with the app set for their type (core/apps: the same choice xdg-open makes), and
// the row says which app that is.
Item open_item(const std::string& title, const std::string& target, const std::string& mime, const std::string& what) {
    Item it;
    it.title = title;
    if (auto a = default_app(mime)) {
        it.subtitle = what + "opens in " + a->name;
        it.app_icon = a->icon;
        it.command  = (a->terminal ? config().terminal + " " : "") + open_command(*a, target);
    } else {
        it.subtitle   = what + "no app is set for " + mime;
        it.icon       = icon::file_edit;
        it.icon_color = theme::subtext;
        it.command    = "xdg-open " + shell_quote(target); // it may still know better
    }
    return it;
}

// "/etc/fs", "~/Down", "~/Projects/": the matching files and folders. Enter opens a file
// or goes into a folder; Ctrl + Enter opens the folder itself.
bool path_results(Panel& p, std::vector<Item>& out) {
    std::string q = p.query;
    if (q.rfind("file://", 0) == 0) q = q.substr(7);
    if (q.empty() || (q[0] != '/' && q[0] != '~')) return false;
    const std::string home = util::home();
    const std::string path = expand_home(q);
    const bool        into = path.back() == '/';
    const fs::path    dir  = into ? fs::path(path) : fs::path(path).parent_path();
    const std::string pre  = into ? "" : lower(fs::path(path).filename().string());
    auto shown = [&](const fs::path& f) {
        std::string s = f.string();
        return s.rfind(home + "/", 0) == 0 ? "~" + s.substr(home.size()) : s;
    };
    struct E { fs::path path; bool dir; bool exact; };
    std::vector<E>  found;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        const std::string name = e.path().filename().string();
        if (name[0] == '.' && (pre.empty() || pre[0] != '.')) continue; // hidden unless you start with a dot
        const std::string l = lower(name);
        if (l.rfind(pre, 0) != 0) continue;
        found.push_back({e.path(), e.is_directory(ec), l == pre});
    }
    std::sort(found.begin(), found.end(), [](const E& a, const E& b) {
        if (a.exact != b.exact) return a.exact;
        if (a.dir != b.dir) return a.dir;
        return lower(a.path.filename().string()) < lower(b.path.filename().string());
    });
    if (into && fs::is_directory(dir, ec)) // the folder itself first
        found.insert(found.begin(), {dir, true, true});
    if (found.size() > 60) found.resize(60);
    for (auto& f : found) {
        const std::string target = f.path.string();
        std::string       title  = f.path == dir ? shown(dir) : f.path.filename().string() + (f.dir ? "/" : "");
        Item it = open_item(title, target, f.dir ? "inode/directory" : mime_type(target), "");
        if (f.dir && f.path != dir) { // Enter goes in (you're looking for something inside); Ctrl + Enter opens it
            it.subtitle = "folder · Ctrl+Enter " + it.subtitle;
            it.run_ctrl = [cmd = it.command] {
                util::spawn(cmd);
                return false;
            };
            it.command.clear();
            it.run = [&p, s = shown(f.path) + "/"] {
                p.query = s;
                p.rebuild();
                return true;
            };
        }
        out.push_back(std::move(it));
    }
    if (found.empty()) out.push_back(info(fs::is_directory(dir, ec) ? "Nothing here starts with that" : "No such folder", shown(dir), icon::info));
    return true;
}

// "https://...", "www.example.com", "archlinux.org/news": a web address. Anything else with
// a scheme (mailto:, steam://, obsidian://) goes to the app that handles that scheme.
std::optional<std::pair<std::string, std::string>> as_address(const std::string& raw) { // {address, its mime}
    const std::string q = util::trim(raw);
    if (q.empty() || q.find_first_of(" \t") != std::string::npos) return std::nullopt;
    const size_t colon = q.find(':');
    if (colon != std::string::npos && colon > 1) {
        const std::string scheme = lower(q.substr(0, colon));
        const bool        word   = std::all_of(scheme.begin(), scheme.end(), [](char c) { return std::isalnum((unsigned char)c) || c == '+' || c == '-' || c == '.'; });
        if (word && std::isalpha((unsigned char)scheme[0]) && (q.compare(colon, 3, "://") == 0 || scheme == "mailto"))
            return std::pair{q, "x-scheme-handler/" + scheme};
    }
    // A host name: letters, digits and dashes in dotted parts, ending in a two-letter-or-longer
    // name of letters ("1.5" is a number, not an address), then perhaps :port and /path.
    const size_t      end  = q.find_first_of("/:?#");
    const std::string host = q.substr(0, end);
    const size_t      dot  = host.rfind('.');
    if (dot == std::string::npos || dot == 0 || host.find("..") != std::string::npos) return std::nullopt;
    const std::string tld = host.substr(dot + 1);
    if (tld.size() < 2 || !std::all_of(tld.begin(), tld.end(), [](char c) { return std::isalpha((unsigned char)c); })) return std::nullopt;
    if (!std::all_of(host.begin(), host.end(), [](char c) { return std::isalnum((unsigned char)c) || c == '-' || c == '.'; })) return std::nullopt;
    return std::pair{"https://" + q, std::string("x-scheme-handler/https")};
}

// ------------------------------------------------------------------ emoji
// The list is Noctalia's (MIT, see shell/third_party/noctalia), compiled in: no file to find.
#include "emoji_data.inc"

struct Emoji {
    std::string glyph, name, keywords, category;
};
const std::vector<Emoji>& emoji_list() {
    static const std::vector<Emoji> list = [] {
        std::vector<Emoji> v;
        std::istringstream in(EMOJI_DATA);
        for (std::string line; std::getline(in, line);) {
            std::vector<std::string> f;
            std::stringstream        ss(line);
            for (std::string x; std::getline(ss, x, '\t');) f.push_back(x);
            if (f.size() >= 2) v.push_back({f[0], f[1], f.size() > 2 ? f[2] : "", f.size() > 3 ? f[3] : ""});
        }
        return v;
    }();
    return list;
}

// Best first: the name starts with it, a word of the name does, a keyword does, it's anywhere.
// What you pick often rises (launch history, "emoji:😀").
std::vector<Item> emoji_results(Panel& p, const std::string& query) {
    const std::string q = lower(util::trim(query));
    std::vector<std::pair<int, const Emoji*>> hits;
    for (auto& e : emoji_list()) {
        int s = 0;
        if (q.empty()) s = 1;
        else if (e.name == q) s = 500; // "fire" is 🔥 before 🧑‍🚒
        else if (e.name.rfind(q, 0) == 0) s = 400;
        else if (e.name.find(" " + q) != std::string::npos) s = 300;
        else if (e.keywords.rfind(q, 0) == 0 || e.keywords.find(" " + q) != std::string::npos) s = 200;
        else if ((e.name + " " + e.keywords + " " + e.category).find(q) != std::string::npos) s = 100;
        if (s) hits.push_back({s + p.history.count("emoji:" + e.glyph) * 25, &e});
    }
    std::stable_sort(hits.begin(), hits.end(), [](auto& a, auto& b) { return a.first > b.first; });
    if (hits.size() > 80) hits.resize(80);
    std::vector<Item> out;
    for (auto& [score, e] : hits) {
        Item it;
        it.title    = e->glyph + "   " + e->name;
        it.subtitle = e->keywords;
        it.run      = [&p, g = e->glyph] {
            p.history.bump("emoji:" + g);
            util::spawn("printf '%s' " + shell_quote(g) + " | wl-copy && notify-send -a Emoji -t 3000 " + shell_quote(g + " copied") +
                        " 'Paste it with Ctrl+V (Ctrl+Shift+V in a terminal)'");
            return false;
        };
        out.push_back(std::move(it));
    }
    if (out.empty()) out.push_back(info("No emoji called that", "Try a simpler word: heart, smile, fire", icon::info));
    return out;
}

// ------------------------------------------------------------------ dmenu
// `printf 'a\nb\n' | eclipse-launch --dmenu`: the lines as rows; the one chosen (or, if
// nothing matches, what was typed) is printed on stdout. Escape prints nothing, exit status 1.
std::vector<Item> dmenu_items(Panel& p) {
    std::vector<Item> out;
    for (auto& line : p.dmenu_lines) {
        Item it;
        it.title = line;
        it.run   = [&p, line] {
            p.dmenu_choice = line;
            p.dmenu_chosen = true;
            return false;
        };
        out.push_back(std::move(it));
    }
    return out;
}

std::vector<Item> app_results(Panel& p) {
    std::vector<Item> out;
    if (!p.query.empty() && p.query[0] == ':') return emoji_results(p, p.query.substr(1)); // ":fire"
    auto open = [&] { // Claude Code with no prompt
        out.push_back(action("Claude", "Open Claude Code", icon::claude, theme::peach, [] {
            open_claude();
            return false;
        }));
    };
    auto ask = [&](const std::string& prompt) { // the agent: it does it, and the answer shows in the Claude panel
        Item it = action("Ask Claude: " + prompt, "Enter: it does it here · Ctrl+Enter: in Claude Code instead", icon::claude, theme::peach,
                         [&p, prompt] {
                             util::spawn("eclipse-agent ask " + shell_quote(prompt));
                             p.switch_to(Mode::Agent);
                             return true;
                         });
        it.run_ctrl = [prompt] { open_claude(prompt); return false; };
        out.push_back(std::move(it));
    };
    if (!p.query.empty() && p.query[0] == '?') { // "? turn the volume down"; a bare "?" opens the Claude panel
        const std::string prompt = util::trim(p.query.substr(1));
        if (prompt.empty()) {
            out.push_back(action("Ask Claude", "the Claude panel: type what you want done", icon::claude, theme::peach, [&p] {
                p.switch_to(Mode::Agent);
                return true;
            }));
            open();
        } else ask(prompt);
        return out;
    }
    if (path_results(p, out)) return out;
    // A web address with a scheme (or www.) goes first; a bare "example.com" after the apps,
    // as it might as well be the name of a file you meant to search for.
    const std::string typed   = util::trim(p.query);
    const auto        address = as_address(typed);
    const bool        sure    = address && (address->first != "https://" + typed || typed.rfind("www.", 0) == 0); // had a scheme, or www.
    if (sure) out.push_back(open_item("Open " + typed, address->first, address->second, ""));
    std::string q = lower(util::trim(p.query));
    // Typing its name finds Claude itself, ahead of anything that merely contains the letters
    if (q.size() >= 3 && std::string("claude").rfind(q, 0) == 0) open();
    // A sum works out at the top: "12*7+3", "sqrt(2)". Enter copies the answer.
    if (auto v = calc::evaluate(p.query)) {
        const std::string answer = calc::format(*v);
        out.push_back(action("= " + answer, util::trim(p.query) + "  ·  Enter copies it", icon::calculator, theme::lavender, [answer] {
            util::spawn("printf '%s' " + shell_quote(answer) + " | wl-copy");
            return false;
        }));
    }

    // Apps, their extra actions ("New Private Window"), and open windows, by how well they match
    std::vector<std::pair<int, Item>> ranked;
    for (auto& a : p.apps)
        if (int s = score(a, q)) ranked.push_back({s + p.history.count(a.id) * 25, app_item(p, a)});
    if (q.size() >= 2) {
        for (auto& a : p.apps)
            for (auto& act : a.actions) {
                App as; // scored on the action's own name, then the app's
                as.name    = act.name;
                as.generic = a.name;
                const std::string hist = a.id + "#" + act.name;
                int s = score(as, q);
                if (s < 400) continue; // the loose letters-in-order match is fine for apps, too noisy for actions
                Item it;
                it.title      = act.name;
                it.subtitle   = a.name;
                it.app_icon   = a.icon;
                it.command    = a.terminal ? config().terminal + " " + act.exec : act.exec;
                it.history_id = hist;
                ranked.push_back({s - 50 + p.history.count(hist) * 25, it}); // just below an app that matches as well
            }
        read_windows(p);
        for (auto& w : p.windows) {
            const App* owner = app_of_window(p, w.cls);
            App        as;
            as.name     = w.title.empty() ? w.cls : w.title;
            as.generic  = w.cls + " " + (owner ? owner->name : "");
            int s       = score(as, q);
            if (!s) continue;
            const bool minimised = w.workspace == "special:minimized";
            Item it;
            it.title    = as.name;
            it.subtitle = std::string(minimised ? "minimised window" : "open window · workspace " + w.workspace) + (owner ? " · " + owner->name : "");
            it.app_icon = owner ? owner->icon : w.cls;
            it.run      = focus_window(w.address, minimised);
            it.after_close = true;
            ranked.push_back({s + 10, it}); // a window you already have open edges out starting a new one
        }
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](auto& x, auto& y) {
        if (x.first != y.first) return x.first > y.first;
        return lower(x.second.title) < lower(y.second.title);
    });
    for (auto& [s, it] : ranked) out.push_back(std::move(it));
    if (address && !sure) out.push_back(open_item("Open " + typed, address->first, address->second, ""));
    if (!q.empty() && std::string("claude").rfind(q, 0) != 0) ask(util::trim(p.query)); // always offer Claude last
    return out;
}

// ------------------------------------------------------------------ power
std::vector<Item> power_items() {
    return {
        command("Lock", "Lock the screen", icon::lock, theme::lavender, "eclipse-lock"),
        command("Log out", "End the session", icon::logout, theme::blue, "hyprctl dispatch 'hl.dsp.exit()'"),
        command("Suspend", "Sleep, keeping your work open", icon::sleep, theme::teal, "systemctl suspend"),
        command("Restart", "Restart the computer", icon::restart, theme::peach, "systemctl reboot"),
        command("Shut down", "Turn the computer off", icon::power, theme::red, "systemctl poweroff"),
    };
}

// ------------------------------------------------------------------ wallpaper

// A picture's colour group, from the colour that gives it its character (image::accent),
// worked out once per picture and kept in ~/.cache/eclipse/wallpaper-colours
int picture_hue(const std::string& path) {
    static std::map<std::string, int> known; // "mtime path" -> group
    static bool                       loaded = false;
    const std::string file = util::env_or("XDG_CACHE_HOME", util::home() + "/.cache") + "/eclipse/wallpaper-colours";
    if (!loaded) {
        loaded = true;
        std::ifstream in(file);
        for (std::string line; std::getline(in, line);)
            if (auto tab = line.rfind('\t'); tab != std::string::npos) known[line.substr(0, tab)] = std::atoi(line.c_str() + tab + 1);
    }
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) return -1;
    const std::string key = std::to_string((long long)st.st_mtime) + " " + path;
    if (auto it = known.find(key); it != known.end()) return it->second;
    int hue = -1;
    if (cairo_surface_t* img = image::load(path, 64, 40)) { // small: a JPEG decodes at an eighth of its size
        const theme::Color c = image::accent(image::thumb(img));
        cairo_surface_destroy(img);
        const double mx = std::max({c.r, c.g, c.b}), mn = std::min({c.r, c.g, c.b}), d = mx - mn;
        if (mx <= 0 || d / mx < 0.2) hue = 7; // grey: hardly any colour
        else {
            double h = mx == c.r ? std::fmod((c.g - c.b) / d, 6.0) : mx == c.g ? (c.b - c.r) / d + 2 : (c.r - c.g) / d + 4;
            h *= 60;
            if (h < 0) h += 360;
            hue = h < 15 || h >= 345 ? 0 : h < 45 ? 1 : h < 70 ? 2 : h < 170 ? 3 : h < 255 ? 4 : h < 290 ? 5 : 6;
        }
    }
    known[key] = hue;
    std::error_code ec;
    fs::create_directories(fs::path(file).parent_path(), ec);
    std::ofstream(file, std::ios::app) << key << '\t' << hue << '\n';
    return hue;
}

std::vector<Item> wallpaper_items(Panel& p) {
    std::vector<Item>     items;
    std::error_code       ec;
    const Config&         c = config();
    std::set<std::string> in_use; // every screen's picture
    in_use.insert(fs::weakly_canonical(expand_home(c.wallpaper), ec).string());
    for (auto& [out, path] : c.wallpaper_on)
        if (!path.empty()) in_use.insert(fs::weakly_canonical(expand_home(path), ec).string());
    // Ctrl + Enter means the screen we were opened on; from a keybind, the focused one
    std::string here = p.output;
    if (here.empty()) {
        try {
            for (auto& m : nlohmann::json::parse(hypr_request("j/monitors")))
                if (m.value("focused", false)) here = m.value("name", "");
        } catch (...) {
        }
    }
    std::set<std::string> seen;
    for (std::string dir : {expand_home(c.wallpaper_dir), util::home() + "/.config/hypr/wallpapers"}) {
        std::vector<fs::path> files;
        for (auto& e : fs::directory_iterator(dir, ec)) {
            std::string ext = lower(e.path().extension().string());
            // the extension picks candidates; the first bytes decide (an AVIF saved as .jpg would
            // otherwise show as an empty tile and give a plain-colour desktop when chosen)
            if (e.is_regular_file(ec) && (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp") &&
                image::decodable(e.path().string()))
                files.push_back(fs::weakly_canonical(e.path(), ec));
        }
        std::sort(files.begin(), files.end());
        for (auto& f : files) {
            if (!seen.insert(f.string()).second) continue;
            const std::string path = f.string();
            Item it = action(f.stem().string(), "", icon::image, theme::blue, [&p, path] {
                config_set("wallpaper", path); // every screen: drop any screen's own picture too
                for (auto& [out, own] : config().wallpaper_on)
                    if (!own.empty()) config_set("wallpaper." + out, "");
                tell_eclipsed("reload");
                config().load();
                p.rebuild(); // stay open so you can try a few
                return true;
            });
            if (!here.empty())
                it.run_ctrl = [&p, path, here] {
                    config_set("wallpaper." + here, path);
                    tell_eclipsed("reload");
                    config().load();
                    p.rebuild();
                    return true;
                };
            it.picture = path;
            it.current = in_use.count(path) > 0;
            it.hue     = picture_hue(path);
            if (p.wall_hue >= 0 && it.hue != p.wall_hue) continue; // a colour chip is chosen: only that colour
            items.push_back(std::move(it));
        }
    }
    if (items.empty() && p.wall_hue >= 0)
        items.push_back(info(std::string("No ") + wall_hue_names[p.wall_hue] + " pictures", "Up or Down for another colour", icon::info));
    else if (items.empty())
        items.push_back(info("No pictures found", "Put some in " + c.wallpaper_dir + " (set in Settings file)", icon::info));
    return items;
}

// ------------------------------------------------------------------ notifications
// Where eclipsed keeps the history (see Notifier::history_path)
std::string notification_history() {
    if (config().notify_history == "off") return runtime_file("eclipse-notifications");
    return util::env_or("XDG_STATE_HOME", util::home() + "/.local/state") + "/eclipse/notifications";
}

bool dnd_on() {
    std::ifstream f(runtime_file("eclipse-state"));
    for (std::string l; std::getline(f, l);)
        if (l == "dnd=1") return true;
    return false;
}

std::vector<Item> notification_items(Panel& p) {
    std::vector<Item> items;
    items.push_back(toggle("Do Not Disturb", "Only urgent notifications pop up", icon::bell_off, dnd_on(),
                           [](bool v) { tell_eclipsed(v ? "dnd on" : "dnd off"); }));

    std::vector<Item> notes;
    std::ifstream     f(notification_history());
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
        Item n = command(summary.empty() ? app : summary, flat, icon::bell, theme::lavender,
                         "printf '%s' " + shell_quote(summary + (body.empty() ? "" : "\n" + body)) + " | wl-copy");
        n.notecard = true;
        n.note     = when;
        n.app_icon = lower(app); // the app's icon from the icon theme, by its name (Firefox -> firefox)
        std::replace(n.app_icon.begin(), n.app_icon.end(), ' ', '-');
        n.subtitle = flat;
        n.title    = summary.empty() ? app : summary;
        n.tile_cols = 0;
        n.remove = [&p, stamp = col[0], summary] { // Delete, or the card's ×: just this one
            hand_to_eclipsed({"notifications-forget", stamp, summary});
            usleep(80000); // let eclipsed write the history again before it is read back
            p.rebuild();
        };
        n.group = app.empty() ? "Other" : app;
        notes.push_back(std::move(n));
        if (!app.empty() && config().notify_rule(app) != "silent")
            notes.back().run_ctrl = [&p, app] { // no more popups from this app; still kept here
                config_set("notify_app." + app, "silent");
                config().load();
                p.rebuild();
                return true;
            };
    }
    if (notes.empty()) {
        items.push_back(info("You're all caught up", "New notifications show here", icon::check_circle, theme::green));
    } else {
        items.push_back(action("Clear all", "", icon::broom, theme::subtext, [&p] {
            tell_eclipsed("notifications clear");
            std::ofstream(notification_history(), std::ios::trunc);
            p.rebuild();
            return true;
        }));
        // grouped by app (after Serpantinum's notification box), the apps in the order of their newest
        std::vector<std::string> apps;
        for (auto& n : notes)
            if (std::find(apps.begin(), apps.end(), n.group) == apps.end()) apps.push_back(n.group);
        for (auto& a : apps) {
            int count = 0;
            for (auto& n : notes) count += n.group == a;
            items.push_back(header(a + (count > 1 ? "  ·  " + std::to_string(count) : "")));
            for (auto& n : notes)
                if (n.group == a) items.push_back(n);
        }
        items.push_back(info("Click: copy  ·  Delete or ×: remove  ·  Ctrl+Enter: no more popups from that app", "", nullptr, theme::overlay0));
    }
    // Apps with rules of their own (notify_app.NAME in eclipse.conf)
    bool first = true;
    for (auto& [app, rule] : config().notify_app) {
        if (rule == "on") continue;
        if (first) items.push_back(header("Silenced apps · Enter lets one pop up again"));
        first = false;
        const std::string what = rule == "silent" ? "kept here, no popups" : rule == "ignore" ? "ignored completely" : "popups stay " + rule + " ms";
        items.push_back(action(app, what, icon::bell_off, theme::overlay0, [&p, app] {
            config_set("notify_app." + app, "on");
            config().load();
            p.rebuild();
            return true;
        }));
    }
    return items;
}

// ------------------------------------------------------------------ wifi
// NetworkManager is asked directly (core/wifi): no nmcli, and a password never appears on a
// command line.
Wifi& wifi_of(Panel& p) {
    if (!p.wifi) p.wifi = std::make_unique<Wifi>(p.status.system_bus());
    return *p.wifi;
}

// Connect, with eclipsed watching the attempt so it can say how it ended.
void wifi_connect(Panel& p, const Wifi::Net& net, const std::string& password) {
    if (!hand_to_eclipsed({"wifi-connect", net.ssid, password})) wifi_of(p).connect_blind(net, password);
}

std::vector<Item> wifi_items(Panel& p) {
    std::vector<Item> items;
    Wifi&             wifi = wifi_of(p);
    Item settings = command("More network settings", "Hidden networks, eduroam-style logins, VPN", icon::cog, theme::subtext,
                            config().network);
    if (!wifi.available()) {
        items.push_back(info("No Wi-Fi here", "NetworkManager isn't running, or there is no Wi-Fi card", icon::wifi_off));
        items.push_back(settings);
        return items;
    }
    const bool on = wifi.enabled();
    items.push_back(toggle("Wi-Fi", "", icon::wifi[3], on, [&p](bool v) {
        wifi_of(p).set_enabled(v);
        tell_eclipsed("refresh");
        p.rebuild();
    }));
    if (!on) {
        items.push_back(settings);
        return items;
    }

    auto nets = wifi.networks();
    if (nets.empty()) p.recheck_ms = 700; // just switched on, or still scanning: look again shortly
    items.push_back(header(nets.empty() ? "Looking for networks…" : "Networks"));
    for (auto& n : nets) {
        const size_t      before = items.size();
        struct Mark { std::vector<Item>& v; size_t at; ~Mark() { if (v.size() > at) v[at].card = true; } } mark{items, before}; // (whichever kind of row it gets)
        const std::string sig = std::to_string(n.signal) + "%";
        const char*       ic  = icon::wifi[std::clamp(n.signal / 25, 0, 3)];
        if (n.in_use) {
            items.push_back(action(n.ssid, "connected · " + sig, ic, theme::green, [] { return true; }));
            items.back().current = true;
        } else if (n.saved || !n.secured) {
            items.push_back(action(n.ssid, (n.saved ? "saved · " : "open · ") + sig, ic, theme::teal, [&p, n] {
                wifi_connect(p, n, "");
                return false;
            }));
        } else if (n.enterprise) {
            items.push_back(command(n.ssid, "needs a username · opens network settings", ic, theme::teal, config().network));
        } else {
            items.push_back(action(n.ssid, "password · " + sig, ic, theme::teal, [&p, ssid = n.ssid] {
                Ask a;
                a.prompt = "Password for " + ssid;
                a.hint   = "Connect to " + ssid;
                a.icon   = icon::lock;
                a.secret = true;
                a.done   = [&p, ssid](const std::string& pw) {
                    for (auto& n : wifi_of(p).networks())
                        if (n.ssid == ssid) {
                            wifi_connect(p, n, pw);
                            break;
                        }
                    return false;
                };
                p.ask_for(std::move(a));
                return true;
            }));
        }
    }
    items.push_back(settings);
    wifi.rescan(); // fresher list next time
    return items;
}

// ------------------------------------------------------------------ bluetooth
// BlueZ is asked directly (core/status): no bluetoothctl.
std::vector<Item> bluetooth_items(Panel& p) {
    std::vector<Item> items;
    Status::Bluetooth bt;
    auto              devices = p.status.bluetooth_devices(&bt);
    if (!bt.ok) {
        items.push_back(info("No Bluetooth adapter found", "Is Bluetooth switched on in the BIOS, and the service running?", icon::bt_off));
        return items;
    }
    items.push_back(toggle("Bluetooth", "", icon::bt, bt.powered, [&p](bool v) {
        p.status.bluetooth_set_power(v);
        p.recheck_ms = 400; // the adapter takes a moment to come up
        p.rebuild();
    }));
    const bool        blueman  = util::on_path("blueman-manager");
    const std::string pair_cmd = blueman ? "blueman-manager" : config().bluetooth;
    if (bt.powered) {
        std::erase_if(devices, [](auto& d) { return !d.paired; });
        std::stable_sort(devices.begin(), devices.end(), [](auto& a, auto& b) { return a.connected > b.connected; });
        items.push_back(header(devices.empty() ? "No paired devices yet" : "Your devices"));
        for (auto& d : devices) {
            const char* ic = d.connected ? icon::bt_on
                           : d.icon.find("audio") != std::string::npos ? icon::headphones
                           : d.icon.find("input-keyboard") != std::string::npos ? icon::keyboard
                           : icon::bt;
            const std::string bat = d.battery >= 0 ? " · battery " + std::to_string(d.battery) + "%" : "";
            items.push_back(action(d.name, d.connected ? "connected" + bat + " · click to disconnect" : "click to connect", ic,
                                   d.connected ? theme::green : theme::blue, [&p, d] {
                                       if (!hand_to_eclipsed({d.connected ? "bluetooth-disconnect" : "bluetooth-connect", d.path, d.name}))
                                           p.status.bluetooth_connect(d.path, !d.connected);
                                       return false;
                                   }));
            items.back().card    = true;
            items.back().current = d.connected;
        }
    }
    if (bt.powered && !p.bt_search) {
        items.push_back(action("Look for new devices", "Put the device in pairing mode first", icon::plus, theme::blue, [&p] {
            p.bt_search = true;
            p.status.bluetooth_search(true); // stops by itself when this panel closes
            p.rebuild();
            return true;
        }));
    } else if (bt.powered) {
        // Nearby and not paired: named ones only, strongest signal first
        auto all = p.status.bluetooth_devices();
        std::erase_if(all, [](auto& d) { return d.paired || !d.named; });
        std::stable_sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.rssi > b.rssi; });
        items.push_back(header(all.empty() ? "Looking for devices…" : "Nearby · click one to pair"));
        for (auto& d : all) {
            const char* ic = d.icon.find("audio") != std::string::npos ? icon::headphones
                           : d.icon.find("input") != std::string::npos ? icon::keyboard
                           : icon::bt;
            const std::string sig = d.rssi > -999 ? (d.rssi > -60 ? "close by" : d.rssi > -80 ? "in range" : "far away") : "";
            items.push_back(action(d.name, sig, ic, theme::blue, [&p, d] {
                if (!hand_to_eclipsed({"bluetooth-pair", d.path, d.name}))
                    p.status.bluetooth_pair(d.path, [](const std::string&) {});
                return false;
            }));
            items.back().card = true;
        }
        p.recheck_ms = 1500; // new devices keep turning up
    }
    items.push_back(command("Pair with a code (keyboards...)", blueman ? "Bluetooth Manager" : "bluetoothctl", icon::cog, theme::subtext, pair_cmd));
    return items;
}

// ------------------------------------------------------------------ sound
// Everything here talks to PipeWire directly (core/audio): a slider drag is applied in
// microseconds, with no helper programs, and the bar hears about it from PipeWire itself.
std::vector<Item> audio_items(Panel& p) {
    std::vector<Item> items;
    using K = Audio::Kind;
    if (!p.audio.connected()) {
        p.audio.on_change = [&p] { p.audio_changed = true; };
        if (p.audio.connect()) p.audio.wait_ready(400);
    }
    if (!p.audio.connected()) {
        items.push_back(info("Sound isn't available", "PipeWire isn't running", icon::vol_mute));
        return items;
    }
    const auto out = p.audio.output(), in = p.audio.input();

    if (out.ok) { // the volume as a big dial: drag round it or scroll on it; its middle mutes
        Item d = slider("Volume", out.muted ? icon::vol_mute : icon::vol_hi, out.percent, [&p](int v) { p.audio.set_volume(K::Output, v); });
        d.dial = true, d.icon_color = theme::teal, d.color2 = theme::lavender, d.faded = out.muted;
        d.tap  = [&p, muted = out.muted] { p.audio.set_mute(K::Output, !muted); p.rebuild(); };
        if (!out.muted) d.done = play_volume_sound; // hear the new level
        items.push_back(std::move(d));
    } else {
        items.push_back(info("No sound output found", "", icon::vol_mute));
    }
    { // quick switches, as tiles
        auto add = [&](Item t) { t.tile_cols = 3; items.push_back(std::move(t)); };
        if (out.ok) {
            Item m = tile("Mute", "", out.muted ? icon::vol_mute : icon::vol_hi, out.muted ? theme::red : theme::teal, out.muted);
            m.toggle = [&p](bool v) { p.audio.set_mute(K::Output, v); p.rebuild(); };
            add(std::move(m));
        }
        if (in.ok) {
            Item m = tile(in.muted ? "Mic off" : "Mic on", "", in.muted ? icon::mic_off : icon::mic, in.muted ? theme::red : theme::mauve, in.muted);
            m.toggle = [&p](bool v) { p.audio.set_mute(K::Input, v); p.rebuild(); };
            add(std::move(m));
        }
        Item mixer = tile("Mixer", "", icon::tune, theme::blue, false);
        mixer.command = config().audio;
        add(std::move(mixer));
    }
    if (in.ok)
        items.push_back(slider("Microphone", in.muted ? icon::mic_off : icon::mic, in.percent,
                               [&p](int v) { p.audio.set_volume(K::Input, v); }));

    // Each app that is playing, with its own volume (the same scale as the main one)
    auto playing = p.audio.streams();
    if (!playing.empty()) {
        items.push_back(header("Apps"));
        for (auto& st : playing) {
            const uint32_t id = st.id;
            Item it = slider(st.app, st.muted ? icon::vol_mute : icon::speaker, st.percent,
                             [&p, id](int v) { p.audio.set_stream_volume(id, v); });
            it.subtitle = st.title;
            items.push_back(std::move(it));
        }
    }

    // Devices, with the long shared part of their names trimmed off
    auto list = [&](K kind, const char* heading) {
        auto devs = p.audio.devices(kind);
        if (devs.size() < 2 && kind == K::Input) return; // one microphone: nothing to choose
        if (devs.size() > 1) {
            std::string pre = devs[0].description;
            for (auto& d : devs) {
                size_t i = 0;
                while (i < pre.size() && i < d.description.size() && pre[i] == d.description[i]) i++;
                pre.resize(i);
            }
            pre = pre.substr(0, pre.rfind(' ') == std::string::npos ? 0 : pre.rfind(' ') + 1);
            for (auto& d : devs)
                if (d.description.size() > pre.size()) d.description = d.description.substr(pre.size());
        }
        if (!devs.empty()) items.push_back(header(heading));
        for (auto& d : devs) {
            if (auto at = d.description.find(" (Stereo)"); at != std::string::npos) d.description.erase(at, 9); // tells nobody anything
            std::string low = lower(d.description + d.name);
            const char* ic  = kind == K::Input ? icon::mic
                            : low.find("hdmi") != std::string::npos || low.find("displayport") != std::string::npos ? icon::monitor
                            : low.find("bluez") != std::string::npos || low.find("headphone") != std::string::npos ? icon::headphones
                            : icon::speaker;
            std::string name = d.name;
            Item t = tile(d.description, d.is_default ? "in use" : "switch to it", ic, kind == K::Input ? theme::mauve : theme::teal, d.is_default);
            t.tile_cols = 2;
            t.run = [&p, kind, name] {
                p.audio.set_default(kind, name);
                p.rebuild();
                return true;
            };
            items.push_back(std::move(t));
        }
    };
    list(K::Output, "Play sound through");
    list(K::Input, "Record from");
    return items;
}

// ------------------------------------------------------------------ brightness
// Monitors on a cable, through DDC/CI (ddcutil). Asking a monitor takes ~0.2 s, so the panel
// shows what was found last time at once and asks again in the background; the answer
// arrives a moment later. Changes are queued on a lock and each applies the latest level, so
// holding an arrow key can't leave the monitor at an old one.
void external_brightness(Panel& p, std::vector<Item>& items) {
    if (!util::on_path("ddcutil")) return;
    const std::string dir   = util::env_or("XDG_CACHE_HOME", util::home() + "/.cache") + "/eclipse";
    const std::string cache = dir + "/ddc";
    static long       asked = 0; // this panel's background check
    struct stat       st{};
    const long        made = stat(cache.c_str(), &st) == 0 ? st.st_mtime : 0;
    if (!asked) {
        asked = time(nullptr);
        util::spawn("mkdir -p " + shell_quote(dir) + "; T=\"$(printf '\\t')\"; ddcutil detect --brief 2>/dev/null | "
                    "awk '/^Display/{d=1} /^Invalid/{d=0} d&&/I2C bus:/{sub(/.*i2c-/,\"\");b=$0} "
                    "d&&/DRM connector:/{sub(/.*card[0-9]+-/,\"\");c=$0} d&&/Monitor:/{n=split($2,m,\":\");print c\"\\t\"b\"\\t\"m[2]; d=0}' | "
                    "while IFS=\"$T\" read -r con bus model; do v=$(ddcutil --bus \"$bus\" getvcp 10 --brief 2>/dev/null | awk '{print $4}'); "
                    "[ -n \"$v\" ] && printf '%s\\t%s\\t%s\\t%s\\n' \"$con\" \"$bus\" \"$v\" \"$model\"; done > " +
                    shell_quote(cache + ".part") + " && mv " + shell_quote(cache + ".part") + " " + shell_quote(cache));
    }
    if (made < asked) p.recheck_ms = 300; // the fresh answer isn't in yet
    std::istringstream in(util::read_file(cache).value_or(""));
    for (std::string line; std::getline(in, line);) {
        std::vector<std::string> f;
        std::stringstream        ss(line);
        for (std::string x; std::getline(ss, x, '\t');) f.push_back(x);
        if (f.size() < 3) continue;
        const std::string con = f[0], bus = f[1], model = f.size() > 3 && !f[3].empty() ? f[3] : f[0];
        int               v   = std::atoi(f[2].c_str());
        const std::string want = dir + "/ddc-want-" + bus;
        auto chosen = std::make_shared<int>(v);
        items.push_back(slider(model, icon::monitor, v, [chosen](int x) { *chosen = x; }));
        items.back().done = [want, bus, cache, chosen] {
            const int level = *chosen;
            std::ofstream(want) << level;
            util::spawn("flock " + shell_quote(want + ".lock") + " sh -c 'ddcutil --bus " + bus + " setvcp 10 \"$(cat " + shell_quote(want) +
                        ")\" --noverify'");
            // remember it, so the next panel opens at this level
            std::string all = util::read_file(cache).value_or(""), out;
            std::istringstream lines(all);
            for (std::string l; std::getline(lines, l);) {
                std::vector<std::string> g;
                std::stringstream        ls(l);
                for (std::string x; std::getline(ls, x, '\t');) g.push_back(x);
                if (g.size() >= 3 && g[1] == bus) g[2] = std::to_string(level);
                for (size_t i = 0; i < g.size(); i++) out += (i ? "\t" : "") + g[i];
                out += "\n";
            }
            std::ofstream(cache) << out;
        };
    }
}

// Read from /sys, changed through logind (core/backlight): no brightnessctl.
std::vector<Item> brightness_items(Panel& p) {
    std::vector<Item> items;
    const auto        now = backlight::read();
    if (!now.ok) items.push_back(info("This screen's brightness can't be changed here", "Use the buttons on the monitor", icon::sun));
    else { // a big dial, sunrise colours
        Item d = slider("Brightness", icon::sun, now.percent, [&p](int v) {
            backlight::set(p.status.system_bus(), std::max(v, 1)); // never all the way to black
            tell_eclipsed("refresh");
        });
        d.dial = true, d.icon_color = theme::peach, d.color2 = theme::yellow;
        items.push_back(std::move(d));
    }
    if (const auto kb = backlight::keyboard(); kb.ok) {
        if (kb.max <= 3) { // a few steps: a tile, each press the next one
            static const char* names[4][4] = {{"off"}, {"off", "on"}, {"off", "low", "high"}, {"off", "low", "medium", "high"}};
            const int          next = kb.level >= kb.max ? 0 : kb.level + 1;
            Item t = tile("Keyboard", names[kb.max][kb.level], icon::keyboard, theme::yellow, kb.level > 0);
            t.tile_cols = 2;
            t.run = [&p, next] {
                backlight::set_keyboard(p.status.system_bus(), next);
                p.rebuild();
                return true;
            };
            items.push_back(std::move(t));
        } else {
            items.push_back(slider("Keyboard light", icon::keyboard, kb.level * 100 / kb.max, [&p, max = kb.max](int v) {
                backlight::set_keyboard(p.status.system_bus(), (int)std::lround(v * max / 100.0));
            }));
        }
    }
    external_brightness(p, items);
    {
        const bool on = night_light_on();
        Item       t  = tile("Night light", night_light_state(), icon::night, theme::peach, on);
        t.tile_cols   = 2;
        t.toggle      = [&p](bool v) {
            set_night_light(v);
            p.recheck_ms = 150; // let it start or stop before we look again
            p.rebuild();
        };
        // with the keyboard light (if it is a tile), side by side: the night light first
        auto at = std::find_if(items.begin(), items.end(), [](const Item& i) { return i.kind == Kind::Tile; });
        items.insert(at, std::move(t));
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
    auto hm = [](double h) {
        int m = (int)std::lround(h * 60);
        return m >= 60 ? std::to_string(m / 60) + " h " + std::to_string(m % 60) + " min" : std::to_string(m) + " min";
    };
    if (auto u = p.status.battery(); u.ok) { // UPower already has it all, and answers at once
        Item h;
        h.kind  = Kind::Hero;
        h.hero  = std::make_shared<HeroData>();
        h.hero->kind = HERO_BATTERY, h.hero->charging = u.charging, h.hero->plugged = u.plugged;
        h.value = u.percent, h.icon_color = theme::lavender;
        h.title = u.charging ? "Charging" : u.plugged ? (u.percent >= 99 ? "Full" : "Plugged in") : "On battery";
        if (u.charging) h.subtitle = u.seconds > 0 ? "Full in about " + hm(u.seconds / 3600.0) : "";
        else if (u.plugged) h.subtitle = u.percent >= 99 ? "" : "Held here to look after the battery";
        else h.subtitle = u.seconds > 0 ? "About " + hm(u.seconds / 3600.0) + " left" : "";
        if (u.watts >= 0.5) {
            char w[32];
            snprintf(w, sizeof w, "%.1f W %s", u.watts, u.charging ? "in" : "out");
            h.hero->chips.push_back(w);
        }
        for (auto& d : p.status.power_devices()) { // how worn it is: chips along the card's foot
            if (!d.laptop || d.health <= 0) continue;
            h.hero->chips.push_back("Health " + std::to_string((int)std::lround(std::min(d.health, 100.0))) + "%");
            if (d.full_wh > 0) {
                char wh[48];
                snprintf(wh, sizeof wh, "%.0f of %.0f Wh", d.full_wh, d.design_wh);
                h.hero->chips.push_back(wh);
            }
            if (d.cycles >= 0) h.hero->chips.push_back(std::to_string(d.cycles) + " cycles");
            break;
        }
        items.push_back(std::move(h));
    } else if (bat.empty()) {
        items.push_back(info("No battery", "This computer runs on mains power", icon::plug));
    } else { // no UPower: the kernel's own files (slower: the first read waits on the embedded controller)
        auto        rd     = [&](const char* f) { return util::trim(util::read_file(bat + "/" + f).value_or("")); };
        int         pct    = std::atoi(rd("capacity").c_str());
        std::string status = rd("status");
        // time left: energy/power (µWh/µW) or charge/current (µAh/µA)
        double now  = std::atof(rd("energy_now").c_str()), rate = std::atof(rd("power_now").c_str());
        double full = std::atof(rd("energy_full").c_str());
        if (now <= 0) { now = std::atof(rd("charge_now").c_str()); rate = std::atof(rd("current_now").c_str()); full = std::atof(rd("charge_full").c_str()); }
        std::string sub;
        if (status == "Discharging") sub = rate > 0 ? "on battery · about " + hm(now / rate) + " left" : "on battery";
        else if (status == "Charging") sub = rate > 0 && full > now ? "charging · full in about " + hm((full - now) / rate) : "charging";
        else if (status == "Full") sub = "plugged in · full";
        else if (status == "Not charging") sub = "plugged in · held here to look after the battery";
        else sub = lower(status);
        items.push_back(info(std::to_string(pct) + "%", sub, status == "Discharging" ? icon::bat_full : icon::plug,
                             pct <= 15 && status == "Discharging" ? theme::red : theme::green));
    }
    // How worn this computer's battery is, and the batteries of mice, headsets and the like
    const auto devices = p.status.power_devices();
    for (auto& d : devices) {
        if (!d.laptop || d.health <= 0 || (!items.empty() && items[0].kind == Kind::Hero)) continue; // (on the card already)
        std::string sub;
        if (d.full_wh > 0 && d.design_wh > 0) {
            char wh[64];
            snprintf(wh, sizeof wh, "%.1f of %.1f Wh", d.full_wh, d.design_wh); // full now, of full when new
            sub = wh;
        }
        if (d.cycles >= 0) sub += (sub.empty() ? "" : " · ") + std::to_string(d.cycles) + " cycles";
        const int h = (int)std::lround(std::min(d.health, 100.0));
        items.push_back(info("Health " + std::to_string(h) + "%", sub, icon::heart_pulse,
                             h >= 80 ? theme::green : h >= 60 ? theme::yellow : theme::red));
    }
    bool first_device = true;
    for (auto& d : devices) {
        if (d.laptop) continue;
        if (first_device) items.push_back(header("Devices"));
        first_device = false;
        struct K { int type; const char* name; const char* ic; };
        static constexpr K kinds[] = {{5, "Mouse", icon::mouse},           {6, "Keyboard", icon::keyboard},   {8, "Phone", icon::phone},
                                      {10, "Tablet", icon::monitor},       {12, "Game controller", icon::gamepad}, {13, "Pen", icon::pencil},
                                      {14, "Touchpad", icon::mouse},       {17, "Headset", icon::headphones}, {18, "Speakers", icon::speaker},
                                      {19, "Headphones", icon::headphones}};
        const char* kind = "Device";
        const char* ic   = icon::bt;
        for (auto& k : kinds)
            if (k.type == d.type) kind = k.name, ic = k.ic;
        items.push_back(info(d.name.empty() ? kind : d.name, d.percent >= 0 ? std::to_string(d.percent) + "%" : "battery level not reported", ic,
                             d.percent >= 0 && d.percent <= 15 ? theme::red : theme::blue));
    }
    // Power modes, straight from power-profiles-daemon over D-Bus
    const auto profiles = p.status.power_profiles();
    if (profiles.ok) {
        items.push_back(header("Power mode"));
        struct P { const char* id; const char* name; const char* ic; theme::Color c; };
        for (P m : {P{"power-saver", "Saver", icon::leaf, theme::green},
                    P{"balanced", "Balanced", icon::balance, theme::blue},
                    P{"performance", "Performance", icon::rocket, theme::peach}}) {
            if (std::find(profiles.available.begin(), profiles.available.end(), m.id) == profiles.available.end()) continue;
            const std::string id = m.id;
            Item t = tile(m.name, "", m.ic, m.c, profiles.active == m.id);
            t.tile_cols = 3;
            t.run = [&p, id] {
                p.status.set_power_profile(id);
                p.rebuild();
                return true;
            };
            items.push_back(std::move(t));
        }
    }
    return items;
}

// ------------------------------------------------------------------ system
// Live readings, once a second while the panel is open (nothing is sampled otherwise), each
// with the last minute beside it. Straight from /proc and /sys.
struct SysSample {
    double cpu = -1, mem_used = 0, mem_total = 0, swap_used = 0, temp = -1, rx = -1, tx = -1;
};
SysSample sample_system() {
    SysSample          s;
    static long long   last_busy = -1, last_total = -1, last_rx = -1, last_tx = -1;
    static timespec    last_t{};
    timespec           now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    const double       dt = last_t.tv_sec ? (now.tv_sec - last_t.tv_sec) + (now.tv_nsec - last_t.tv_nsec) / 1e9 : 0;
    last_t             = now;
    {   // processor: the share of time not idle since the last look
        std::istringstream in(util::read_file("/proc/stat").value_or(""));
        std::string        cpu;
        long long          v[8] = {0};
        in >> cpu >> v[0] >> v[1] >> v[2] >> v[3] >> v[4] >> v[5] >> v[6] >> v[7];
        long long total = 0;
        for (auto x : v) total += x;
        const long long busy = total - v[3] - v[4];
        if (last_total >= 0 && total > last_total) s.cpu = 100.0 * (busy - last_busy) / (total - last_total);
        last_busy = busy, last_total = total;
    }
    {   // memory, as `free` counts it: total minus available
        std::istringstream in(util::read_file("/proc/meminfo").value_or(""));
        std::map<std::string, double> kb;
        std::string k, unit;
        double      v;
        while (in >> k >> v) { kb[k] = v; std::getline(in, unit); }
        s.mem_total = kb["MemTotal:"] / 1048576.0;
        s.mem_used  = (kb["MemTotal:"] - kb["MemAvailable:"]) / 1048576.0;
        s.swap_used = (kb["SwapTotal:"] - kb["SwapFree:"]) / 1048576.0;
    }
    {   // temperature: the processor package if the kernel names it, else the first zone
        static std::string zone = [] {
            std::error_code ec;
            std::string     first;
            for (auto& e : fs::directory_iterator("/sys/class/thermal", ec)) {
                const std::string n = e.path().filename().string();
                if (n.rfind("thermal_zone", 0) != 0) continue;
                const std::string type = util::trim(util::read_file(e.path().string() + "/type").value_or(""));
                if (type == "x86_pkg_temp" || type == "TCPU" || type == "cpu-thermal" || type == "k10temp") return e.path().string();
                if (first.empty()) first = e.path().string();
            }
            return first;
        }();
        if (auto t = util::read_file(zone + "/temp"); !zone.empty() && t) s.temp = std::atof(t->c_str()) / 1000.0;
    }
    {   // network: bytes in and out on everything but loopback, per second
        std::istringstream in(util::read_file("/proc/net/dev").value_or(""));
        std::string        line;
        long long          rx = 0, tx = 0;
        while (std::getline(in, line)) {
            auto c = line.find(':');
            if (c == std::string::npos || util::trim(line.substr(0, c)) == "lo") continue;
            std::istringstream f(line.substr(c + 1));
            long long          v[9] = {0};
            for (auto& x : v) f >> x;
            rx += v[0], tx += v[8];
        }
        if (last_rx >= 0 && dt > 0) s.rx = (rx - last_rx) / dt, s.tx = (tx - last_tx) / dt;
        last_rx = rx, last_tx = tx;
    }
    return s;
}

std::string bytes_per_s(double b) {
    char buf[32];
    if (b < 1024) snprintf(buf, sizeof buf, "%.0f B/s", b);
    else if (b < 1048576) snprintf(buf, sizeof buf, "%.0f KB/s", b / 1024);
    else snprintf(buf, sizeof buf, "%.1f MB/s", b / 1048576);
    return buf;
}

std::vector<Item> system_items(Panel& p) {
    p.live_ms = 1000;
    struct History { std::vector<float> cpu, mem, temp, net; double net_peak = 1; };
    static History h;
    auto push = [](std::vector<float>& v, float x) { v.push_back(x); if (v.size() > 60) v.erase(v.begin()); };
    const SysSample s = sample_system();
    if (s.cpu >= 0) push(h.cpu, (float)(s.cpu / 100));
    if (s.mem_total > 0) push(h.mem, (float)(s.mem_used / s.mem_total));
    if (s.temp >= 0) push(h.temp, (float)std::clamp((s.temp - 30) / 70, 0.0, 1.0)); // 30-100 °C
    if (s.rx >= 0) {
        h.net_peak = std::max({h.net_peak * 0.98, s.rx + s.tx, 65536.0}); // the scale follows the busiest moment, slowly
        push(h.net, (float)((s.rx + s.tx) / h.net_peak));
    }
    auto graph = [](const std::string& title, const std::string& sub, const char* ic, theme::Color c, const std::vector<float>& g) {
        Item it;
        it.kind = Kind::Graph, it.title = title, it.subtitle = sub, it.icon = ic, it.icon_color = c, it.graph = g;
        return it;
    };
    std::vector<Item> items;
    char              buf[96];
    const std::string load = util::trim(util::read_file("/proc/loadavg").value_or("")).substr(0, 14);
    { // the rings: processor, memory, temperature, disk
        Item h;
        h.kind = Kind::Hero;
        h.hero = std::make_shared<HeroData>();
        h.hero->kind = HERO_SYSTEM;
        auto ring = [&](double level, const std::string& name, const std::string& value) {
            h.hero->a.push_back((float)std::clamp(level, 0.0, 1.0));
            h.hero->labels.push_back(name);
            h.hero->values.push_back(value);
        };
        ring(s.cpu >= 0 ? s.cpu / 100 : 0, "Processor", s.cpu >= 0 ? std::to_string((int)std::lround(s.cpu)) + "%" : "–");
        snprintf(buf, sizeof buf, "%.1f GB", s.mem_used);
        ring(s.mem_total > 0 ? s.mem_used / s.mem_total : 0, "Memory", buf);
        if (s.temp >= 0) ring((s.temp - 30) / 70, "Temperature", std::to_string((int)std::lround(s.temp)) + "°");
        struct statvfs v{};
        if (statvfs("/", &v) == 0 && v.f_blocks) {
            const double used = 1.0 - (double)v.f_bavail / v.f_blocks;
            ring(used, "Disk", std::to_string((int)std::lround(used * 100)) + "%");
        }
        h.hero->chips.push_back(std::to_string(std::thread::hardware_concurrency()) + " threads · load " + load.substr(0, load.find(' ')));
        const double up = std::atof(util::read_file("/proc/uptime").value_or("0").c_str());
        const int    dd = (int)(up / 86400), hr = (int)(up / 3600) % 24, mi = (int)(up / 60) % 60;
        h.hero->chips.push_back("up " + (dd ? std::to_string(dd) + " d " : "") + std::to_string(hr) + " h " + std::to_string(mi) + " min");
        items.push_back(std::move(h));
    }
    items.push_back(graph(s.cpu >= 0 ? "Processor " + std::to_string((int)std::lround(s.cpu)) + "%" : "Processor",
                          std::to_string(std::thread::hardware_concurrency()) + " threads · load " + load.substr(0, load.find(' ')),
                          icon::gauge, theme::peach, h.cpu));
    snprintf(buf, sizeof buf, "Memory %.1f of %.1f GB", s.mem_used, s.mem_total);
    std::string swap;
    if (s.swap_used >= 0.05) { char b2[32]; snprintf(b2, sizeof b2, "swap %.1f GB", s.swap_used); swap = b2; }
    items.push_back(graph(buf, swap, icon::memory, theme::mauve, h.mem));
    if (s.temp >= 0) {
        snprintf(buf, sizeof buf, "Temperature %.0f °C", s.temp);
        items.push_back(graph(buf, "", "\U000F050F", s.temp >= 85 ? theme::red : theme::yellow, h.temp));
    }
    items.push_back(graph("Network", s.rx >= 0 ? "↓ " + bytes_per_s(s.rx) + "  ↑ " + bytes_per_s(s.tx) : "", icon::ethernet, theme::teal, h.net));
    // disks: / and home if it is somewhere else
    std::set<std::pair<unsigned long, unsigned long>> seen; // size and free space: btrfs subvolumes share them, not their ids
    for (std::string where : {std::string("/"), util::home()}) {
        if (where == "/") { // (its ring is on the card: just remember it, so home is shown only if it is elsewhere)
            struct statvfs r{};
            if (statvfs("/", &r) == 0) seen.insert({r.f_blocks * r.f_frsize, r.f_bavail * r.f_frsize});
            continue;
        }
        struct statvfs v{};
        if (statvfs(where.c_str(), &v) != 0 || !seen.insert({v.f_blocks * v.f_frsize, v.f_bavail * v.f_frsize}).second) continue;
        const double total = (double)v.f_blocks * v.f_frsize / 1e9, free = (double)v.f_bavail * v.f_frsize / 1e9;
        snprintf(buf, sizeof buf, "%.0f of %.0f GB used", total - free, total);
        items.push_back(info(where == "/" ? "Disk" : "Home", buf, "\U000F02CA", (total - free) / total > 0.9 ? theme::red : theme::blue));
    }
    items.push_back(command("Open the system monitor", "every process (" + config().system_mon.substr(config().system_mon.rfind(' ') + 1) + ")",
                            icon::tune, theme::blue, config().system_mon));
    return items;
}

// ------------------------------------------------------------------ weather
// What eclipsed last fetched for the bar's `weather` widget (core/weather).
std::vector<Item> weather_items() {
    std::vector<Item> items;
    const auto        w = weather::read(true); // (with the hours: the card's curve)
    const auto        k = util::read_file(weather::dir() + "/key").value_or("");
    if (!w.ok || k != weather::cache_key()) {
        items.push_back(info(config().weather_location.empty() ? "Where are you?" : "No weather yet",
                             config().weather_location.empty() ? "Set weather_location = your town in ~/.config/eclipse/eclipse.conf"
                                                               : "Put the weather widget on the bar; it fetches every 30 minutes",
                             weather::icon(3, true)));
        return items;
    }
    // one card: now, the next twelve hours as a curve, the next days in columns
    Item h;
    h.kind       = Kind::Hero;
    h.hero       = std::make_shared<HeroData>();
    h.hero->kind = HERO_WEATHER;
    h.icon       = weather::icon(w.code, w.day);
    h.icon_color = w.code >= 51 ? theme::blue : w.code >= 2 ? theme::lavender : theme::yellow; // rain, cloud, sun
    h.title      = std::to_string(w.temp) + "°";
    h.subtitle   = weather::describe(w.code);
    char   when[16];
    time_t f = w.fetched;
    tm     lt;
    localtime_r(&f, &lt);
    strftime(when, sizeof when, "%H:%M", &lt);
    h.note = w.place + " · " + when;
    if (w.feels != w.temp) h.hero->chips.push_back("Feels like " + std::to_string(w.feels) + "°");
    if (w.humidity >= 0) h.hero->chips.push_back("Humidity " + std::to_string(w.humidity) + "%");
    if (w.wind >= 0) h.hero->chips.push_back("Wind " + std::to_string(w.wind) + " " + w.wind_unit);
    { // from this hour on
        time_t now = time(nullptr);
        tm     nt;
        localtime_r(&now, &nt);
        char here[20];
        strftime(here, sizeof here, "%Y-%m-%dT%H:00", &nt);
        size_t i = 0;
        while (i < w.hours.size() && w.hours[i].time < here) i++;
        for (size_t n = 0; i < w.hours.size() && n < 13; i++, n++) {
            const auto& hr = w.hours[i];
            h.hero->a.push_back((float)hr.temp);
            h.hero->icons.push_back(weather::icon(hr.code, hr.day));
            h.hero->labels.push_back(n == 0 ? "Now" : hr.time.substr(11, 5));
        }
    }
    for (size_t i = 0; i < w.days.size() && i < 6; i++) {
        const auto& d    = w.days[i];
        std::string name = i == 0 ? "Today" : d.date;
        tm          t{};
        if (i > 0 && strptime(d.date.c_str(), "%Y-%m-%d", &t)) {
            char buf[16];
            strftime(buf, sizeof buf, "%a", &t);
            name = buf;
        }
        h.hero->day_names.push_back(name);
        h.hero->day_icons.push_back(weather::icon(d.code, true));
        h.hero->day_hi.push_back(d.hi);
        h.hero->day_lo.push_back(d.lo);
        h.hero->day_rain.push_back(d.rain);
    }
    items.push_back(std::move(h));
    items.push_back(info("Open-Meteo", std::string("updated at ") + when + " · every 30 minutes", icon::info));
    return items;
}

// ------------------------------------------------------------------ media
// Album art as a local file. Players give a file:// address, or (Spotify) an https:// one;
// those are fetched once, in the background, into ~/.cache/eclipse/art.
std::string local_art(Panel& p, const std::string& url) {
    if (url.rfind("file://", 0) == 0) return url.substr(7);
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) return "";
    const std::string dir = util::env_or("XDG_CACHE_HOME", util::home() + "/.cache") + "/eclipse/art";
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : url) h = (h ^ c) * 1099511628211ull;
    char name[32];
    snprintf(name, sizeof name, "/%016llx", (unsigned long long)h);
    const std::string file = dir + name;
    if (access(file.c_str(), R_OK) == 0) return file;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (access((file + ".part").c_str(), F_OK) != 0)
        util::spawn("curl -sfL --max-time 15 -o " + shell_quote(file + ".part") + " " + shell_quote(url) + " && mv " +
                    shell_quote(file + ".part") + " " + shell_quote(file) + " || rm -f " + shell_quote(file + ".part"));
    p.recheck_ms = 500; // look again when it has arrived
    return "";
}

std::vector<Item> media_items(Panel& p) {
    std::vector<Item> items;
    auto              all = p.status.players();
    if (all.empty()) {
        items.push_back(info("Nothing is playing", "Play something in Spotify, a browser or any music app", icon::music_off,
                             theme::overlay0));
        return items;
    }
    auto ctl = [&p](const std::string& player, const char* method) {
        return [&p, player, method] {
            p.status.media_command(player, method);
            usleep(200000); // let the player catch up before reading it again
            p.rebuild();
            return true;
        };
    };
    for (size_t i = 0; i < all.size(); i++) {
        const auto& m = all[i];
        Item cover;
        cover.kind       = Kind::Cover;
        cover.title      = m.title.empty() ? "Unknown track" : m.title;
        cover.subtitle   = m.artist;
        cover.note       = m.name + (m.playing ? " · playing · Enter pauses" : " · paused · Enter plays");
        cover.icon       = m.playing ? icon::music : icon::music_off;
        cover.icon_color = m.playing ? theme::teal : theme::overlay0;
        cover.cover      = local_art(p, m.art);
        cover.run        = ctl(m.player, "PlayPause");
        if (i == 0) { // the first: the large card, played with directly
            cover.kind    = Kind::Player;
            cover.note    = m.name;
            cover.playing = m.playing;
            cover.prev    = [run = ctl(m.player, "Previous")] { run(); };
            cover.next    = [run = ctl(m.player, "Next")] { run(); };
            timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            cover.at = now.tv_sec + now.tv_nsec / 1e9;
            if (m.can_seek && m.length > 0) {
                cover.pos_us  = p.status.media_position(m.player);
                cover.len_us  = m.length;
                cover.seek_to = [&p, player = m.player, track = m.track, len = m.length](double f) {
                    p.status.media_seek(player, track, (int64_t)(len * std::clamp(f, 0.0, 1.0)));
                    p.rebuild();
                };
            }
            if (m.playing) p.live_ms = 1000; // its state, read again while the panel is open
            items.push_back(std::move(cover));
        } else {
            items.push_back(std::move(cover));
        }
        if (i == 0) { // the first (playing) one gets the buttons; others play/pause from their cover
            items.push_back(action("Next", "", icon::next, theme::subtext, ctl(m.player, "Next")));
            items.push_back(action("Previous", "", icon::prev, theme::subtext, ctl(m.player, "Previous")));
        }
    }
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
    {"claude", "Claude button"},     {"logo", "Logo"},               {"search", "Search"},
    {"control", "Control centre"},
    {"wallpaper", "Wallpaper picker"}, {"workspaces", "Workspaces"}, {"title", "Window title"},
    {"clock", "Clock"},              {"media", "Now playing"},       {"notifications", "Notifications"},
    {"clipboard", "Clipboard"},      {"network", "Wi-Fi"},           {"bluetooth", "Bluetooth"},
    {"volume", "Volume"},            {"brightness", "Brightness"},   {"battery", "Battery"},
    {"cpu", "CPU use"},              {"memory", "Memory use"},       {"power", "Power button"},
    {"visualizer", "Music visualizer"}, {"keyboard", "Keyboard layout"},
    {"tray", "System tray"},          {"taskbar", "Open windows"},    {"awake", "Stay awake button"},
    {"weather", "Weather"},           {"privacy", "Recording indicator"}, {"lock_keys", "Caps Lock"},
};

// A name that is safe as part of a setting's key (`calendar.NAME`, `custom.NAME.exec`):
// lower case, letters, digits, - and _.
std::string key_name(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '_' || c == '-') o += (char)std::tolower(c);
        else if (!o.empty() && o.back() != '-') o += '-';
    }
    while (!o.empty() && o.back() == '-') o.pop_back();
    return o;
}

// "https://calendar.google.com/calendar/ical/x/basic.ics" -> "calendar.google.com"; a file stays as it is
std::string short_address(const std::string& a) {
    auto s = a.find("://");
    if (s == std::string::npos) return a;
    auto e = a.find('/', s + 3);
    return a.substr(s + 3, e == std::string::npos ? std::string::npos : e - s - 3);
}

// Apps that have sent notifications, newest first, as they named themselves
std::vector<std::string> notifying_apps() {
    std::vector<std::string> apps;
    std::set<std::string>    seen;
    std::ifstream            f(notification_history());
    std::vector<std::string> all;
    for (std::string line; std::getline(f, line);) {
        auto a = line.find('\t');
        auto b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b != std::string::npos) all.push_back(line.substr(a + 1, b - a - 1));
    }
    for (auto it = all.rbegin(); it != all.rend(); ++it)
        if (!it->empty() && it->find('\\') == std::string::npos && seen.insert(lower(*it)).second) apps.push_back(*it);
    return apps;
}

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

// The three sides of a bar as settings: the shared bar (screen "") or one screen's own
// (`bar_left.HDMI-A-1` ...). A screen without its own lists shows the shared ones.
struct BarSides {
    std::string              key[3];
    std::vector<std::string> w[3];
};
BarSides bar_sides(const std::string& screen) {
    static const char* side[3] = {"left", "center", "right"};
    BarSides           b;
    for (int s = 0; s < 3; s++) {
        b.key[s] = std::string("bar_") + side[s] + (screen.empty() ? "" : "." + screen);
        b.w[s]   = words(config().bar_widgets(side[s], screen));
    }
    return b;
}

// Has this screen its own widget lists?
bool own_widgets(const std::string& screen) {
    auto& on = config().bar_on;
    return on.count("left." + screen) || on.count("center." + screen) || on.count("right." + screen);
}

bool widget_shown(const std::string& id, const std::string& screen = "") {
    auto b = bar_sides(screen);
    for (auto& w : b.w)
        if (std::find(w.begin(), w.end(), id) != w.end()) return true;
    return false;
}

// Show or hide a widget, keeping the order you have. A widget that comes back goes to
// its usual side, next to the widgets it normally sits beside.
void set_widget(const std::string& id, bool show, const std::string& screen = "") {
    Config   d;
    BarSides b       = bar_sides(screen);
    std::string* defs[3] = {&d.bar_left, &d.bar_center, &d.bar_right};
    if (!show) {
        for (int s = 0; s < 3; s++) {
            auto it = std::find(b.w[s].begin(), b.w[s].end(), id);
            if (it != b.w[s].end()) { b.w[s].erase(it); config_set(b.key[s], join(b.w[s])); }
        }
        return;
    }
    if (widget_shown(id, screen)) return;
    int side = 2;
    for (int s = 0; s < 3; s++) {
        auto w = words(*defs[s]);
        if (std::find(w.begin(), w.end(), id) != w.end()) side = s;
    }
    auto  def = words(*defs[side]);
    auto& w   = b.w[side];
    auto  pos = std::find(def.begin(), def.end(), id);
    size_t at = 0; // after the nearest widget that normally comes before it
    for (auto it = def.begin(); it != pos; ++it) {
        auto f = std::find(w.begin(), w.end(), *it);
        if (f != w.end()) at = f - w.begin() + 1;
    }
    w.insert(w.begin() + std::min(at, w.size()), id);
    config_set(b.key[side], join(w));
}

// Move a widget one place along the bar as you read it, left to right: through the left side,
// the middle, then the right side. Past the end of a side it goes on to the next one.
void move_widget(const std::string& id, int d, const std::string& screen = "") {
    BarSides b = bar_sides(screen);
    auto&    w = b.w;
    int    s = -1;
    size_t i = 0;
    for (int k = 0; k < 3 && s < 0; k++)
        if (auto it = std::find(w[k].begin(), w[k].end(), id); it != w[k].end()) s = k, i = it - w[k].begin();
    if (s < 0) return;
    int to = s;
    if (d > 0 && i + 1 < w[s].size()) std::swap(w[s][i], w[s][i + 1]);
    else if (d < 0 && i > 0) std::swap(w[s][i], w[s][i - 1]);
    else {
        to = s + d;
        if (id == "title" && to == 1) to += d; // the window title only shrinks to fit on a side, not in the middle
        if (to < 0 || to > 2) return;
        w[s].erase(w[s].begin() + i);
        if (d > 0) w[to].insert(w[to].begin(), id);
        else w[to].push_back(id);
    }
    config_set(b.key[s], join(w[s])); // an empty side stays empty (not back to its default)
    if (to != s) config_set(b.key[to], join(w[to]));
}

// Who answers quick asks and opens with SUPER + A (agent_provider): Enter for the next
Item agent_provider_row(Panel& p) {
    static const std::vector<std::string> choices = {"auto", "claude", "codex", "gemini", "local"};
    size_t at = 0;
    for (size_t i = 0; i < choices.size(); i++)
        if (choices[i] == config().agent_provider) at = i;
    static const char* const names[] = {"Automatic", "Claude", "Codex", "Gemini", "This laptop"};
    static const char* const about[] = {"Claude, then Codex, Gemini and this laptop at its limit", "always Claude, also at its limit",
                                        "always Codex (OpenAI; sign in once with: codex login)",
                                        "always Gemini, for quick asks and full chats",
                                        "always the model on this laptop (slow, private)"};
    std::string sub = about[at];
    auto until = [](time_t t) { // "18:40", or "14:45 on Mon 21 Dec"
        char buf[48];
        tm   lt{}, today{};
        const time_t now = time(nullptr);
        localtime_r(&t, &lt);
        localtime_r(&now, &today);
        strftime(buf, sizeof buf, lt.tm_yday == today.tm_yday ? "%H:%M" : "%H:%M on %a %-d %b", &lt);
        return std::string(buf);
    };
    const time_t claude = claude_back_at(), gemini = gemini_back_at(), codex = codex_back_at();
    const bool   signed_in = access((util::home() + "/.codex/auth.json").c_str(), F_OK) == 0; // (auto skips Codex until then)
    if (claude && at < 2)
        sub = "Claude is at its limit until " + until(claude) +
              (at == 1 ? "" : signed_in && !codex ? ": Codex answers" : !gemini ? ": Gemini answers" : ": this laptop answers");
    else if (codex && at == 2)
        sub = "Codex is at its limit until " + until(codex);
    else if (gemini && at == 3)
        sub = "Gemini is at its limit until " + until(gemini);
    return action(std::string("Who answers: ") + names[at], sub + " · Enter for the next", icon::claude, theme::peach, [&p, at] {
        config_set("agent_provider", choices[(at + 1) % choices.size()]);
        config().load();
        p.rebuild();
        return true;
    });
}

std::vector<Item> settings_items(Panel& p) {
    std::vector<Item> items;
    auto& c = config();
    // Enter on one of these steps through the usual choices
    auto cycle = [&p](const char* key, const std::vector<std::string>& choices, const std::string& now) {
        size_t at = choices.size() - 1;
        for (size_t i = 0; i < choices.size(); i++)
            if (choices[i] == now) at = i;
        config_set(key, choices[(at + 1) % choices.size()]);
        config().load();
        p.rebuild();
        return true;
    };

    items.push_back(page("Look", icon::palette));
    items.push_back(action("Wallpaper", "Pick a picture for the desktop", icon::images, theme::blue,
                           [&p] { p.switch_to(Mode::Wallpaper); return true; }));
    {
        std::error_code ec;
        const bool      there = fs::is_directory(expand_home(c.wallpaper_dir), ec);
        items.push_back(action("Wallpaper folder: " + c.wallpaper_dir,
                               there ? "What the picker shows · Enter to change" : "This folder doesn't exist · Enter to change",
                               icon::images, there ? theme::blue : theme::yellow, [&p, &c] {
                                   Ask a;
                                   a.prompt      = "A folder, e.g. ~/Pictures/Wallpapers";
                                   a.hint        = "The wallpaper picker shows the pictures in it";
                                   a.icon        = icon::images;
                                   a.allow_empty = true; // back to the usual one
                                   a.done        = [&p](const std::string& dir) {
                                       std::string d = dir;
                                       while (d.size() > 1 && d.back() == '/') d.pop_back();
                                       if (d.empty()) config_unset("wallpaper_dir");
                                       else config_set("wallpaper_dir", d);
                                       config().load();
                                       p.rebuild();
                                       return true;
                                   };
                                   p.ask_for(std::move(a), c.wallpaper_dir);
                                   return true;
                               }));
    }
    {
        static const char* fills[][2] = {{"cover", "fills the screen, edges cropped"}, {"fit", "the whole picture, bands beside it"},
                                         {"center", "at its own size, in the middle"}, {"tile", "at its own size, repeated"}};
        std::string now = "cover", what = fills[0][1];
        for (auto& f : fills)
            if (c.wallpaper_fill == f[0] || (c.wallpaper_fill == "centre" && std::string(f[0]) == "center")) now = f[0], what = f[1];
        items.push_back(action("Wallpaper fill: " + now, what + std::string(" · Enter for the next"), icon::images, theme::blue,
                               [cycle, now] { return cycle("wallpaper_fill", {"cover", "fit", "center", "tile"}, now); }));
    }
    {
        const std::string t    = c.wallpaper_transition;
        const char*       what = t == "circle" ? "the new picture opens out from the middle"
                               : t == "wipe"   ? "the new picture sweeps in from the left"
                               : t == "blinds" ? "the new picture opens like blinds"
                               : t == "pixels" ? "the new picture appears in scattered blocks"
                               : t == "slide"  ? "the new picture slides in from the right"
                               : t == "none"   ? "the new picture just appears"
                                               : "the new picture fades in";
        items.push_back(action("Wallpaper change: " + (t.empty() ? std::string("fade") : t), what + std::string(" · Enter for the next"),
                               icon::images, theme::blue,
                               [cycle, t] { return cycle("wallpaper_transition", {"fade", "circle", "wipe", "blinds", "pixels", "slide", "none"}, t); }));
    }

    items.push_back(action("Theme: " + c.theme, "Enter for the next one", icon::palette, theme::lavender, [&p] {
        auto   all = theme::names();
        size_t at  = 0;
        for (size_t i = 0; i < all.size(); i++)
            if (all[i] == config().theme) at = i;
        config_set("theme", all[(at + 1) % all.size()]);
        config().load();
        p.rebuild();
        return true;
    }));
    items.push_back(toggle("Light mode", "", icon::sun, c.theme_mode == "light", [&p](bool v) {
        config_set("theme_mode", v ? "light" : "dark");
        config().load();
        p.rebuild();
    }));
    items.push_back(toggle("Accent colour from the wallpaper", "Instead of the theme's own", icon::image, c.accent == "wallpaper", [&p](bool v) {
        config_set("accent", v ? "wallpaper" : "theme");
        config().load();
        p.rebuild();
    }));

    items.push_back(page("Bar", icon::dock_top));
    { // how much of the wallpaper shows through the bar: 0% solid, 100% none of its background
        const int clear = (int)std::lround((1.0 - theme::bar_opacity) * 100);
        items.push_back(slider("Bar transparency", icon::dock_top, clear, [](int v) {
            char buf[16];
            snprintf(buf, sizeof buf, "%.2f", 1.0 - std::clamp(v, 0, 100) / 100.0);
            config_set("bar_opacity", buf); // eclipsed applies it as soon as the file changes
        }));
        items.back().subtitle = "0%: solid · more: the wallpaper shows through";
    }
    items.push_back(action("Bar position: " + c.bar_position, "Enter: top, bottom, or a side bar on the left or right", icon::dock_top, theme::blue,
                           [cycle, &c] { return cycle("bar_position", {"top", "bottom", "left", "right"}, c.bar_position); }));
    {
        const std::string style = c.bar_style == "full" || c.bar_style == "islands" ? c.bar_style : "floating";
        const char*       what  = style == "full" ? "edge to edge, square corners"
                                : style == "islands" ? "no strip: each widget in a pill of its own"
                                                     : "a rounded strip with a gap round it";
        items.push_back(action("Bar style: " + style, std::string(what) + " · Enter for the next", icon::dock_top, theme::blue,
                               [cycle, style] { return cycle("bar_style", {"floating", "full", "islands"}, style); }));
    }
    items.push_back(toggle("Rounded window corners", "Off: every window has square corners", icon::window,
                           c.window_corners != "square", [&p](bool v) {
                               config_set("window_corners", v ? "rounded" : "square");
                               config().load();
                               p.rebuild();
                           }));
    items.push_back(toggle("Hide the bar", "It comes out when the pointer touches the screen edge", icon::dock_top,
                           c.bar_autohide == "on", [&p](bool v) {
                               config_set("bar_autohide", v ? "on" : "off");
                               config().load();
                               p.rebuild();
                           }));
    items.push_back(action("Bar height: " + std::to_string(std::clamp(c.bar_height, 24, 56)), "Enter for the next size (a side bar: its width, a little more)", icon::dock_top, theme::blue,
                           [cycle, &c] {
                               return cycle("bar_height", {"28", "30", "32", "34", "38", "42"}, std::to_string(std::clamp(c.bar_height, 24, 56)));
                           }));
    // after Serpantinum's bar
    auto bar_look = [&p](const char* key, const char* on, const char* off) {
        return [&p, key, on, off](bool v) {
            config_set(key, v ? on : off);
            config().load();
            p.rebuild();
        };
    };
    {
        const std::string ws   = c.bar_workspaces == "pills" || c.bar_workspaces == "pacman" ? c.bar_workspaces : "numbers";
        const char*       what = ws == "pills"  ? "dots, the current one a wide pill that slides along"
                               : ws == "pacman" ? "pellets and ghosts (windows); Pac-Man eats his way to the current one"
                                                : "numbers, a highlight sliding behind the current one";
        items.push_back(action("Workspaces: " + ws, std::string(what) + " · Enter for the next", icon::dock_top, theme::blue,
                               [cycle, ws] { return cycle("bar_workspaces", {"numbers", "pills", "pacman"}, ws); }));
    }
    {
        const std::string now  = c.bar_logo.empty() || !logo::by_id(c.bar_logo) ? "auto" : c.bar_logo;
        const auto&       mark = logo::pick(now);
        const std::string what = now == "auto" ? std::string("this system's (") + mark.id + ")" : "always this one";
        std::vector<std::string> all{"auto"};
        for (auto& m : logo::marks) all.push_back(m.id);
        items.push_back(action("Logo: " + now, what + " · Enter for the next", mark.glyph, theme::hex(mark.rgb),
                               [cycle, now, all] { return cycle("bar_logo", all, now); }));
    }
    items.push_back(toggle("Media as a card", "Album art, title over artist, previous / play / next", icon::music,
                           c.bar_media == "card", bar_look("bar_media", "card", "text")));
    items.push_back(toggle("Filled pills", "Wi-Fi and volume filled in, the battery filling up with its charge", icon::dock_top,
                           c.bar_pills == "on", bar_look("bar_pills", "on", "off")));

    items.push_back(page("Clock", icon::clock));
    bool h24  = c.clock_format.find("%H") != std::string::npos || c.clock_format.find("%R") != std::string::npos;
    bool date = c.clock_format.find("%d") != std::string::npos;
    auto set_clock = [](bool h24, bool date) {
        config_set("clock_format", std::string(date ? "%a %d %b  " : "") + (h24 ? "%H:%M" : "%I:%M %p"));
        config_set("desk_clock_format", h24 ? "%H:%M" : "%I:%M"); // the desktop clock follows
    };
    items.push_back(toggle("24-hour clock", "", icon::clock, h24, [&p, set_clock, date](bool v) { set_clock(v, date); config().load(); p.rebuild(); }));
    items.push_back(toggle("Show the date", "", icon::calendar, date, [&p, set_clock, h24](bool v) { set_clock(h24, v); config().load(); p.rebuild(); }));
    items.push_back(toggle("Material clock", "A big hour, the minutes lower beside it, then the date", icon::clock,
                           c.bar_clock == "material", bar_look("bar_clock", "material", "text")));
    items.push_back(toggle("The clock opens the dashboard", "The month, the hours' weather round the clock, the day's weather · right-click: the calendar",
                           icon::calendar, c.dashboard == "on", bar_look("dashboard", "on", "off")));

    // set one key, read the file back, show the new state
    auto save = [&p](const std::string& key, const std::string& value) {
        if (value.empty()) config_unset(key);
        else config_set(key, value);
        config().load();
        p.rebuild();
    };

    items.push_back(page("Notifications", icon::bell));
    items.push_back(toggle("Do Not Disturb", "Only urgent notifications pop up", icon::bell_off, dnd_on(),
                           [&p](bool v) { tell_eclipsed(v ? "dnd on" : "dnd off"); p.rebuild(); }));
    items.push_back(action("Popups: " + c.notify_position, "Enter moves them to the next corner", icon::tune, theme::blue, [cycle, &c] {
        return cycle("notify_position", {"top-right", "top-center", "top-left", "bottom-left", "bottom-center", "bottom-right"},
                     c.notify_position);
    }));
    {
        // every app with a rule, then the ones that have sent something lately
        std::vector<std::string> apps;
        std::set<std::string>    listed;
        for (auto& a : notifying_apps())
            if (listed.insert(lower(a)).second) apps.push_back(a);
        for (auto& [k, v] : c.notify_app)
            if (listed.insert(k).second) apps.push_back(k);
        std::stable_sort( // apps with a rule first; otherwise newest first, as they came
apps.begin(), apps.end(), [&](const std::string& a, const std::string& b) {
            return c.notify_app.count(lower(a)) > c.notify_app.count(lower(b));
        });
        if (apps.size() > 12) apps.resize(12);
        auto describe = [](const std::string& rule) -> std::string {
            if (rule.empty() || rule == "on") return "pops up as usual";
            if (rule == "silent") return "silent: kept in the history, no popup";
            if (rule == "ignore") return "ignored: not even kept";
            if (std::all_of(rule.begin(), rule.end(), ::isdigit)) return "popups stay " + std::to_string(std::atoi(rule.c_str()) / 1000) + " s";
            return rule;
        };
        for (auto& app : apps) {
            auto        it   = c.notify_app.find(lower(app));
            std::string rule = it == c.notify_app.end() ? "" : it->second;
            Item row = action("  " + app, describe(rule) + " · Enter changes", icon::bell, theme::peach, [save, app, rule] {
                // as usual -> silent -> ignored -> as usual
                save("notify_app." + lower(app), rule.empty() || rule == "on" ? "silent" : rule == "silent" ? "ignore" : "");
                return true;
            });
            items.push_back(std::move(row));
        }
        items.push_back(action("  Another app…", "Type its name as its notifications give it", icon::plus, theme::subtext, [&p, save] {
            Ask a;
            a.prompt = "App name, e.g. Discord";
            a.hint   = "Its popups become silent; Enter on its row changes that";
            a.icon   = icon::bell;
            a.done   = [save](const std::string& app) {
                save("notify_app." + lower(app), "silent");
                return true;
            };
            p.ask_for(std::move(a));
            return true;
        }));
    }

    items.push_back(page("Desktop clock", icon::clock));
    const bool desk_on = c.desk_clock != "off";
    items.push_back(toggle("Show a big clock on the desktop", "It takes its colour from the wallpaper", icon::clock, desk_on, [&p](bool v) {
        config_set("desk_clock", v ? "on" : "off");
        config().load();
        p.rebuild();
    }));
    {
        const std::string face = c.desk_clock_style == "stacked" || c.desk_clock_style == "digital" ? c.desk_clock_style : "line";
        const char*       what = face == "stacked" ? "the hours over the minutes (the lock screen too)"
                               : face == "digital" ? "a card: the hour over the minutes, the date in a pill"
                                                   : "one line";
        items.push_back(action("Clock face: " + face, std::string(what) + " · Enter for the next", icon::clock, theme::blue,
                               [cycle, face] { return cycle("desk_clock_style", {"line", "stacked", "digital"}, face); }));
    }
    if (desk_on) {
        items.push_back(toggle("Show the date under it", "", icon::calendar, c.desk_clock_date != "off" && !c.desk_clock_date.empty(),
                               [&p](bool v) {
                                   config_set("desk_clock_date", v ? Config().desk_clock_date : "off");
                                   config().load();
                                   p.rebuild();
                               }));
        items.push_back(action("Where: " + c.desk_clock_position, "Enter moves it to the next place", icon::tune, theme::blue, [&p] {
            static const char* places[] = {"center", "top", "top-right", "right", "bottom-right", "bottom", "bottom-left", "left", "top-left"};
            size_t at = 0;
            for (size_t i = 0; i < std::size(places); i++)
                if (config().desk_clock_position == places[i]) at = i;
            config_set("desk_clock_position", places[(at + 1) % std::size(places)]);
            config().load();
            p.rebuild();
            return true;
        }));
        // the slider's 0-100 covers digits 60 to 260 px tall
        items.push_back(slider("Size", icon::clock, (std::clamp(c.desk_clock_size, 60, 260) - 60) / 2,
                               [](int v) { config_set("desk_clock_size", std::to_string(60 + v * 2)); }));
    }

    items.push_back(page("When you're away", icon::lock));
    // Enter steps through the usual choices; any number of minutes can be typed into the settings file
    auto idle_row = [&p](const char* key, const std::string& current, const char* label, const char* ic) {
        const double m = minutes(current);
        char now[48];
        if (m <= 0) snprintf(now, sizeof now, "never");
        else if (m == (int)m) snprintf(now, sizeof now, "after %d min", (int)m);
        else snprintf(now, sizeof now, "after %g min", m);
        return action(label, now, ic, theme::blue, [&p, key = std::string(key), m] {
            static const double steps[] = {0, 1, 2, 5, 10, 15, 30, 60};
            double next = steps[0];
            for (size_t i = 0; i < std::size(steps); i++)
                if (steps[i] > m) { next = steps[i]; break; }
            char v[16];
            snprintf(v, sizeof v, "%g", next);
            config_set(key, v);
            config().load();
            p.rebuild();
            return true;
        });
    };
    items.push_back(idle_row("idle_lock", c.idle_lock, "Lock the screen", icon::lock));
    items.push_back(idle_row("idle_screen_off", c.idle_screen_off, "Turn the screen off", icon::monitor));
    items.push_back(idle_row("idle_suspend", c.idle_suspend, "Suspend", icon::sleep));
    items.push_back(toggle("Lock before sleeping", "Whenever the computer suspends, lid included", icon::lock, c.lock_before_sleep != "off",
                           [&p](bool v) {
                               config_set("lock_before_sleep", v ? "on" : "off");
                               config().load();
                               p.rebuild();
                           }));
    if (!lock_verified())
        items.push_back(info("Automatic locking isn't on yet", "Lock once with SUPER + L and unlock, and it will be", icon::info, theme::yellow));
    items.push_back(toggle("Music and weather on the lock screen", "", icon::lock, c.lock_info != "off",
                           [save](bool v) { save("lock_info", v ? "on" : "off"); }));
    items.push_back(action("Unlock without a password: " +
                               (c.lock_grace <= 0 ? std::string("never") : "for " + std::to_string(c.lock_grace) + " s"),
                           "After an automatic lock, a key in this time unlocks · Enter changes", icon::lock, theme::blue,
                           [cycle, &c] { return cycle("lock_grace", {"0", "5", "10", "30"}, std::to_string(c.lock_grace)); }));
    items.push_back(toggle("Lock screen dashboard", "Typing opens it: the weather, the system, music, what's coming up", icon::lock,
                           c.lock_dashboard == "on", [save](bool v) { save("lock_dashboard", v ? "on" : "off"); }));

    items.push_back(page("On the desktop", icon::monitor));
    const std::vector<std::string> places{"top-left", "top", "top-right", "right", "bottom-right", "bottom", "bottom-left", "left", "center"};
    items.push_back(toggle("What's playing", "Album art and title; click it to play or pause", icon::music, c.desk_media != "off", [&p](bool v) {
        config_set("desk_media", v ? "on" : "off");
        config().load();
        p.rebuild();
    }));
    if (c.desk_media != "off")
        items.push_back(action("  Where: " + c.desk_media_position, "Enter moves it", icon::tune, theme::blue,
                               [cycle, places, &c] { return cycle("desk_media_position", places, c.desk_media_position); }));
    items.push_back(toggle("This month's calendar", "", icon::calendar, c.desk_calendar != "off", [&p](bool v) {
        config_set("desk_calendar", v ? "on" : "off");
        config().load();
        p.rebuild();
    }));
    if (c.desk_calendar != "off")
        items.push_back(action("  Where: " + c.desk_calendar_position, "Enter moves it", icon::tune, theme::blue,
                               [cycle, places, &c] { return cycle("desk_calendar_position", places, c.desk_calendar_position); }));
    items.push_back(toggle("An analog clock", "With a wavy edge, in the accent colours", icon::clock, c.desk_analog == "on", [&p](bool v) {
        config_set("desk_analog", v ? "on" : "off");
        config().load();
        p.rebuild();
    }));
    if (c.desk_analog == "on")
        items.push_back(action("  Where: " + c.desk_analog_position, "Enter moves it", icon::tune, theme::blue,
                               [cycle, places, &c] { return cycle("desk_analog_position", places, c.desk_analog_position); }));
    items.push_back(toggle("Processor, memory and disk", c.desk_usage_style == "graph" ? "As a graph over time" : "As three rings", icon::gauge, c.desk_usage == "on", [&p](bool v) {
        config_set("desk_usage", v ? "on" : "off");
        config().load();
        p.rebuild();
    }));
    if (c.desk_usage == "on") {
        items.push_back(action("  Where: " + c.desk_usage_position, "Enter moves it", icon::tune, theme::blue,
                               [cycle, places, &c] { return cycle("desk_usage_position", places, c.desk_usage_position); }));
        items.push_back(action("  Look: " + c.desk_usage_style, "Enter: rings, or a graph over time", icon::tune, theme::blue,
                               [cycle, &c] { return cycle("desk_usage_style", {"rings", "graph"}, c.desk_usage_style); }));
    }
    items.push_back(toggle("Timer, stopwatch and pomodoro", "Click it to start and pause; scroll to set the minutes", icon::clock,
                           c.desk_timer == "on", [&p](bool v) {
                               config_set("desk_timer", v ? "on" : "off");
                               config().load();
                               p.rebuild();
                           }));
    if (c.desk_timer == "on")
        items.push_back(action("  Where: " + c.desk_timer_position, "Enter moves it", icon::tune, theme::blue,
                               [cycle, places, &c] { return cycle("desk_timer_position", places, c.desk_timer_position); }));
    items.push_back(toggle("The weather", "Its icon and the temperature, on a card", weather::icon(2, true), c.desk_weather == "on", [&p](bool v) {
        config_set("desk_weather", v ? "on" : "off");
        config().load();
        p.rebuild();
    }));
    if (c.desk_weather == "on")
        items.push_back(action("  Where: " + c.desk_weather_position, "Enter moves it", icon::tune, theme::blue,
                               [cycle, places, &c] { return cycle("desk_weather_position", places, c.desk_weather_position); }));
    items.push_back(toggle("The battery", "A big battery filling up, the charge and the time left", icon::bat_full, c.desk_battery == "on", [&p](bool v) {
        config_set("desk_battery", v ? "on" : "off");
        config().load();
        p.rebuild();
    }));
    if (c.desk_battery == "on")
        items.push_back(action("  Where: " + c.desk_battery_position, "Enter moves it", icon::tune, theme::blue,
                               [cycle, places, &c] { return cycle("desk_battery_position", places, c.desk_battery_position); }));

    items.push_back(page("Sound", icon::vol_hi));
    items.push_back(toggle("Play a sound when the volume changes", "So you can hear the new level", icon::vol_hi,
                           c.volume_sound != "off", [&p](bool v) {
                               config_set("volume_sound", v ? Config().volume_sound : "off");
                               config().load();
                               p.rebuild();
                           }));

    // ---- weather
    items.push_back(page("Weather", weather::icon(2, true)));
    items.push_back(action("Town: " + (c.weather_location.empty() ? std::string("not set") : c.weather_location),
                           "A town or latitude,longitude · Enter to change", icon::sun, theme::yellow, [&p, save, &c] {
                               Ask a;
                               a.prompt      = "A town, e.g. Leeds, or 52.41,-1.51";
                               a.hint        = "Weather for this place";
                               a.icon        = icon::sun;
                               a.allow_empty = true;
                               a.done        = [save](const std::string& town) {
                                   save("weather_location", town);
                                   if (!town.empty() && !widget_shown("weather")) { // that's what a town is for
                                       set_widget("weather", true);
                                       config().load();
                                   }
                                   return true;
                               };
                               p.ask_for(std::move(a), c.weather_location);
                               return true;
                           }));
    items.push_back(toggle("Fahrenheit", "Instead of Celsius", icon::sun, c.weather_units == "fahrenheit",
                           [save](bool v) { save("weather_units", v ? "fahrenheit" : "celsius"); }));

    // ---- calendars
    items.push_back(page("Calendars", icon::calendar));
    for (auto& [name, address] : c.calendars) {
        Item row = action(name, short_address(address) + " · Enter edits, Delete removes", icon::calendar, theme::blue,
                          [&p, save, name, address] {
                              Ask a;
                              a.prompt = "iCal address (https or webcal) or an .ics file";
                              a.hint   = "The address for " + name;
                              a.icon   = icon::calendar;
                              a.done   = [save, name](const std::string& v) {
                                  save("calendar." + name, v);
                                  return true;
                              };
                              p.ask_for(std::move(a), address);
                              return true;
                          });
        row.remove = [save, name] { save("calendar." + name, ""); };
        items.push_back(std::move(row));
    }
    items.push_back(action("Add a calendar", "A timetable, Google's or Outlook's \"iCal\" address", icon::plus, theme::subtext, [&p, save] {
        Ask a;
        a.prompt = "iCal address (https or webcal) or an .ics file";
        a.hint   = "Add this calendar";
        a.icon   = icon::calendar;
        a.done   = [&p, save](const std::string& address) {
            // then a name for it, offered from the address
            std::string guess = address.find("://") == std::string::npos
                                    ? key_name(fs::path(expand_home(address)).stem().string()) // a file: its name
                                    : key_name(short_address(address));                       // the site
            if (auto dash = guess.find('-'); guess.rfind("calendar-", 0) == 0 || guess.rfind("www-", 0) == 0) guess = guess.substr(dash + 1);
            if (guess.empty() || guess.size() > 24) guess = "calendar";
            Ask n;
            n.prompt = "A short name for it, e.g. work";
            n.hint   = "Name the calendar";
            n.icon   = icon::calendar;
            n.done   = [save, address](const std::string& typed) {
                std::string name = key_name(typed);
                if (name.empty()) name = "calendar";
                for (int i = 2; config().calendars.count(name); i++) name = key_name(typed.empty() ? "calendar" : typed) + "-" + std::to_string(i);
                save("calendar." + name, address);
                return true;
            };
            p.ask_for(std::move(n), guess);
            return true;
        };
        p.ask_for(std::move(a));
        return true;
    }));
    if (!c.calendars.empty())
        items.push_back(action("Reminders: " + (c.calendar_remind <= 0 ? std::string("off") : std::to_string(c.calendar_remind) + " min before"),
                               "Enter changes", icon::bell, theme::blue,
                               [cycle, &c] { return cycle("calendar_remind", {"0", "5", "10", "15", "30", "60"}, std::to_string(c.calendar_remind)); }));

    // ---- screens: only worth showing with more than one
    std::vector<std::string> screens;
    try {
        for (auto& m : nlohmann::json::parse(hypr_request("j/monitors")))
            if (!m.value("name", "").empty()) screens.push_back(m.value("name", ""));
    } catch (...) {
    }
    if (screens.size() > 1) {
        items.push_back(page("Screens", icon::monitor));
        for (auto& s : screens) {
            items.push_back(toggle("Bar on " + s, "", icon::monitor, c.bar_shown_on(s),
                                   [save, s](bool v) { save("bar." + s, v ? "" : "off"); }));
            if (!c.bar_shown_on(s)) continue;
            items.push_back(toggle("  " + s + " has widgets of its own", "Arrange them under \"Show on the bar\"", icon::dock_top,
                                   own_widgets(s), [&p, s](bool v) {
                                       static const char* side[3] = {"left", "center", "right"};
                                       for (int k = 0; k < 3; k++) {
                                           const std::string key = std::string("bar_") + side[k] + "." + s;
                                           if (v) config_set(key, config().bar_widgets(side[k], "")); // start from the shared bar
                                           else config_unset(key);
                                       }
                                       p.bar_screen = v ? s : ""; // arrange the one just made
                                       config().load();
                                       p.rebuild();
                                   }));
        }
    }

    // ---- your own widgets (custom.NAME)
    items.push_back(page("Your own widgets", icon::pencil));
    for (auto& [name, w] : c.customs) {
        Item row = action(name, (w.exec.empty() ? std::string("no command") : w.exec) + " · Enter edits, Delete removes", icon::pencil,
                          theme::mauve, [&p, save, name, exec = w.exec] {
                              Ask a;
                              a.prompt = "A command; its first line is shown";
                              a.hint   = "The command for " + name;
                              a.icon   = icon::pencil;
                              a.done   = [save, name](const std::string& v) {
                                  save("custom." + name + ".exec", v);
                                  return true;
                              };
                              p.ask_for(std::move(a), exec);
                              return true;
                          });
        row.remove = [&p, name] {
            set_widget("custom." + name, false);
            config_unset("custom." + name + ".");
            config().load();
            p.rebuild();
        };
        items.push_back(std::move(row));
    }
    items.push_back(action("Add a widget", "A command whose output the bar shows", icon::plus, theme::subtext, [&p, save] {
        Ask a;
        a.prompt = "A short name for it, e.g. disk";
        a.hint   = "Name the widget";
        a.icon   = icon::pencil;
        a.done   = [&p, save](const std::string& typed) {
            std::string name = key_name(typed);
            if (name.empty()) return true; // nothing usable typed: back to the list
            Ask cmd;
            cmd.prompt = "Command, e.g. df -h / | awk 'NR==2{print $4}'";
            cmd.hint   = "Its first line goes on the bar, the second in the tooltip; every minute";
            cmd.icon   = icon::pencil;
            cmd.done   = [&p, name](const std::string& exec) {
                config_set("custom." + name + ".exec", exec);
                config_set("custom." + name + ".interval", "60");
                config().load();
                set_widget("custom." + name, true);
                config().load();
                p.rebuild();
                return true;
            };
            p.ask_for(std::move(cmd), config().customs.count(name) ? config().customs.at(name).exec : "");
            return true;
        };
        p.ask_for(std::move(a));
        return true;
    }));

    // ---- the bar's widgets, in the order they sit on it; Shift + Up/Down moves one
    auto label_of = [](const std::string& id) -> std::string {
        for (auto& w : WIDGETS)
            if (id == w.id) return w.label;
        if (id.rfind("custom.", 0) == 0) return id.substr(7) + " (your own)";
        return id; // a widget this list doesn't know by name
    };
    // which bar: the shared one, or a screen's own (only offered when a screen has its own)
    std::vector<std::string> own;
    for (auto& s : screens)
        if (own_widgets(s)) own.push_back(s);
    if (std::find(own.begin(), own.end(), p.bar_screen) == own.end()) p.bar_screen.clear();
    const std::string screen = p.bar_screen;
    auto widget_row = [&p, screen](const std::string& id, const std::string& label) {
        Item row = toggle(label, "", icon::dock_top, widget_shown(id, screen), [&p, id, screen](bool v) {
            set_widget(id, v, screen);
            config().load();
            p.rebuild();
        });
        if (widget_shown(id, screen))
            row.shift_move = [&p, id, screen](int d) {
                move_widget(id, d, screen);
                config().load();
                p.rebuild();
            };
        return row;
    };
    items.push_back(page("Bar widgets", icon::dock_top));
    if (!own.empty())
        items.push_back(action(screen.empty() ? "Arranging: the shared bar" : "Arranging: " + screen + "'s own bar",
                               own.size() == screens.size() ? "Every screen has its own · Enter for the next"
                                                            : "Screens without their own use the shared one · Enter for the next",
                               icon::monitor, theme::blue, [&p, own] {
                                   auto it     = std::find(own.begin(), own.end(), p.bar_screen);
                                   p.bar_screen = p.bar_screen.empty() ? own[0] : it + 1 == own.end() ? "" : *(it + 1);
                                   p.rebuild();
                                   return true;
                               }));
    items.push_back(info("Shift + Up or Down moves the selected widget", "", icon::info));
    const BarSides     sides    = bar_sides(screen);
    const char*        names[3] = {"Bar: left", "Bar: middle", "Bar: right"};
    std::set<std::string> shown;
    for (int s = 0; s < 3; s++) {
        items.push_back(header(names[s]));
        const auto& w = sides.w[s];
        if (w.empty()) items.push_back(info("nothing here", "", nullptr, theme::overlay0));
        for (auto& id : w)
            if (shown.insert(id).second) items.push_back(widget_row(id, label_of(id)));
    }
    items.push_back(header("Not on the bar"));
    for (auto& w : WIDGETS)
        if (!shown.count(w.id)) items.push_back(widget_row(w.id, w.label));
    for (auto& [name, w] : c.customs)
        if (!shown.count("custom." + name)) items.push_back(widget_row("custom." + name, label_of("custom." + name)));

    // ---- more of eclipse.conf, without opening it
    items.push_back(page("Appearance", icon::palette));
    items.push_back(slider("Bar and panels", icon::palette, (int)std::lround(theme::opacity * 100), [](int v) {
        char buf[16];
        snprintf(buf, sizeof buf, "%.2f", std::max(30, v) / 100.0);
        config_set("opacity", buf); // eclipsed applies it as soon as the file changes
    }));
    items.back().subtitle = "how solid";
    {
        // the text's font; the icons always come from the Nerd Font behind it
        const std::string now = c.font.empty() ? "JetBrainsMono Nerd Font" : c.font;
        items.push_back(action("Font: " + now, "Enter for the next (the icons stay the same)", icon::pencil, theme::blue, [cycle, now] {
            return cycle("font", {"JetBrainsMono Nerd Font", "Adwaita Mono", "Adwaita Sans"}, now);
        }));
    }
    items.push_back(action("Text size: " + std::to_string(c.font_size), "Enter for the next size", icon::pencil, theme::blue,
                           [cycle, &c] { return cycle("font_size", {"9", "10", "11", "12", "13", "14"}, std::to_string(c.font_size)); }));
    {
        // icon themes that have app icons (cursor-only themes don't count)
        std::vector<std::string> themes{""};
        std::set<std::string>    seen;
        for (std::string base : {util::home() + "/.local/share/icons", std::string("/usr/share/icons")}) {
            std::error_code ec;
            for (auto& e : fs::directory_iterator(base, ec)) {
                const std::string name = e.path().filename().string();
                auto index = util::read_file(e.path().string() + "/index.theme");
                if (!index || index->find("Directories=") == std::string::npos || name == "hicolor" || !seen.insert(name).second) continue;
                themes.push_back(name);
            }
        }
        std::sort(themes.begin() + 1, themes.end());
        const std::string shown = c.icon_theme.empty() ? "as your system (" + Icons::theme_name() + ")" : c.icon_theme;
        items.push_back(action("App icons: " + shown, "Enter for the next icon theme", icon::app, theme::blue,
                               [cycle, themes, &c] { return cycle("icon_theme", themes, c.icon_theme); }));
    }
    items.push_back(toggle("Colour other apps too", "Hyprland's borders, the terminal, light/dark for GTK and Qt", icon::palette,
                           c.theme_desktop != "off", [&p](bool v) {
                               config_set("theme_desktop", v ? "on" : "off");
                               config().load();
                               p.rebuild();
                           }));
    if (c.theme_desktop != "off")
        items.push_back(toggle("  GTK and Qt apps in these colours too", "Their colour settings are backed up first; off puts them back",
                               icon::palette, c.theme_apps == "on", [&p](bool v) {
                                   config_set("theme_apps", v ? "on" : "off");
                                   config().load();
                                   p.rebuild();
                               }));
    items.push_back(page("More", icon::tune));
    {
        const int t = c.notify_timeout_ms;
        const std::string now = t <= 0 ? "until clicked" : std::to_string(t / 1000) + " seconds";
        items.push_back(action("Popups stay for " + now, "Enter for the next choice", icon::bell, theme::blue,
                               [cycle, t] { return cycle("notify_timeout_ms", {"3000", "5000", "8000", "15000", "0"}, std::to_string(t)); }));
    }
    items.push_back(toggle("Keep notification history after logout", "", icon::bell, c.notify_history != "off", [&p](bool v) {
        config_set("notify_history", v ? "on" : "off");
        config().load();
        p.rebuild();
    }));
    items.push_back(action("Workspaces always shown: " + std::to_string(c.persistent_workspaces), "Enter for the next number", icon::dock_top,
                           theme::blue, [cycle, &c] {
                               return cycle("persistent_workspaces", {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"},
                                            std::to_string(c.persistent_workspaces));
                           }));
    {
        const std::string d    = c.dock.empty() ? "smart" : c.dock;
        const char*       what = d == "smart" ? "up on an empty workspace, else at the touch of the bottom edge"
                               : d == "on"    ? "always there"
                               : d == "autohide" ? "only at the touch of the bottom edge"
                                                 : "no dock";
        items.push_back(action("Dock: " + d, what + std::string(" · Enter for the next"), icon::app, theme::blue,
                               [cycle, d] { return cycle("dock", {"smart", "on", "autohide", "off"}, d); }));
        items.push_back(action("  Its apps: " + c.dock_apps, "Enter to change (names or desktop files, in order)", icon::pencil, theme::blue,
                               [&p, &c] {
                                   Ask a;
                                   a.prompt = "Apps for the dock, e.g. foot firefox spotify";
                                   a.hint   = "In this order; ones not installed are left out";
                                   a.icon   = icon::app;
                                   a.check  = [](const std::string& v, bool& warn) { // which names find no app
                                       static const auto all = load_apps(); // (once, on the first letter typed)
                                       std::istringstream in(v);
                                       std::string        missing;
                                       int                n = 0;
                                       for (std::string w; in >> w; n++)
                                           if (!find_app(all, w)) missing += (missing.empty() ? "" : ", ") + w;
                                       warn = !missing.empty();
                                       if (warn) return "Not installed (left out): " + missing;
                                       return n == 1 ? std::string("Found it") : "All " + std::to_string(n) + " found";
                                   };
                                   a.done   = [&p](const std::string& v) {
                                       config_set("dock_apps", v);
                                       config().load();
                                       p.rebuild();
                                       return true;
                                   };
                                   p.ask_for(std::move(a), c.dock_apps);
                                   return true;
                               }));
    }
    items.push_back(toggle("Keep the launcher ready", "Opens instantly; uses about 7 MB", icon::rocket, c.launcher_standby != "off", [&p](bool v) {
        config_set("launcher_standby", v ? "on" : "off");
        config().load();
        p.rebuild();
    }));

    // ---- which apps things open
    items.push_back(page("Apps", icon::app));
    {
        // a setting holding a command; empty goes back to the default
        auto app_row = [&p](const char* key, const std::string& label, const std::string& now, const std::string& sub,
                            const std::string& prompt, const char* ic) {
            return action(label + ": " + now, sub + " · Enter to change", ic, theme::blue, [&p, key = std::string(key), now, prompt, ic] {
                Ask a;
                a.prompt      = prompt;
                a.hint        = "Enter with nothing typed goes back to the usual one";
                a.icon        = ic;
                a.allow_empty = true;
                a.done        = [&p, key](const std::string& v) {
                    if (v.empty()) config_unset(key);
                    else config_set(key, v);
                    config().load();
                    p.rebuild();
                    return true;
                };
                p.ask_for(std::move(a), now);
                return true;
            });
        };
        std::string installed;
        for (const char* t : {"foot", "kitty", "alacritty", "ghostty", "wezterm", "konsole", "gnome-terminal", "xfce4-terminal"})
            if (util::on_path(t)) installed += (installed.empty() ? "" : ", ") + std::string(t);
        items.push_back(app_row("terminal", "Terminal", c.terminal, installed.empty() ? "for terminal apps" : "installed: " + installed,
                                "A terminal that takes a command after it, e.g. kitty", icon::app));
        items.push_back(app_row("editor", "Text editor", c.editor, "for the settings file and Hyprland's", "e.g. code, or foot nvim",
                                icon::file_edit));
        items.push_back(app_row("system_monitor", "System monitor", c.system_mon, "the CPU and memory widgets' right-click",
                                "e.g. foot --app-id eclipse-float btop", icon::gauge));
        const std::string folder = c.claude_folder.empty() ? "~/Projects" : c.claude_folder;
        items.push_back(app_row("claude_folder", "Claude starts in", folder, "the folder Claude Code opens in", "A folder, e.g. ~/Projects",
                                icon::claude));
        items.push_back(agent_provider_row(p));
    }

    items.push_back(page("Hot corners", icon::mouse));
    {
        static const std::vector<std::string> what = {"off", "launcher", "control", "notifications", "dashboard", "windows", "wallpaper", "power", "settings"};
        auto hot = [&](const char* key, const std::string& name, const std::string& now, const std::string& sub) {
            items.push_back(action(name + ": " + now, sub + " · Enter for the next", icon::mouse, theme::blue,
                                   [cycle, key, now] { return cycle(key, what, now); }));
        };
        hot("corner_top_left", "Top-left corner", c.corner_top_left, "Push the pointer into it");
        hot("corner_top_right", "Top-right corner", c.corner_top_right, "Push the pointer into it");
        hot("corner_bottom_left", "Bottom-left corner", c.corner_bottom_left, "Push the pointer into it");
        hot("corner_bottom_right", "Bottom-right corner", c.corner_bottom_right, "Push the pointer into it");
        if (c.side_drawer != "right") hot("edge_right", "Right edge", c.edge_right, "Its panel slides in along the edge");
        if (c.side_drawer != "left") hot("edge_left", "Left edge", c.edge_left, "Its panel slides in along the edge");
        items.push_back(info("The " + std::string(c.side_drawer == "right" ? "right" : "left") + " edge opens the quick drawer", "Appearance has its switch", icon::info, theme::overlay0));
    }
    items.push_back(page("Help and more", icon::help));
    // in a terminal: it may ask for a password (new packages), and you see what's new
    items.push_back(command("Update Eclipse", "The newest version from GitHub: what's new, then it builds and restarts", icon::restart,
                            theme::lavender,
                            c.terminal + " sh -c " +
                                shell_quote("eclipse-update; echo; printf 'Press Enter to close'; read -r _")));
    items.push_back(action("Keyboard shortcuts", "Every key combination", icon::keyboard, theme::blue,
                           [&p] { p.switch_to(Mode::Keys); return true; }));
    items.push_back(command("Edit the settings file", "Everything above, and the rarer ones (colours, commands...)", icon::file_edit,
                            theme::subtext, c.editor + " " + shell_quote(Config::path())));
    items.push_back(command("Edit keybinds and Hyprland", "~/.config/hypr", icon::pencil, theme::subtext,
                            c.editor + " " + shell_quote(util::home() + "/.config/hypr")));
    return items;
}

// ------------------------------------------------------------------ control centre
Item tile(const std::string& t, const std::string& state, const char* ic, theme::Color c, bool on) {
    Item i;
    i.kind       = Kind::Tile;
    i.title      = t;
    i.subtitle   = state;
    i.icon       = ic;
    i.icon_color = c;
    i.on         = on;
    return i;
}

// "up 4 d 2 h", "up 35 min"
std::string uptime_text() {
    double up = 0;
    if (auto s = util::read_file("/proc/uptime")) up = std::atof(s->c_str());
    const long m = (long)up / 60, h = m / 60, d = h / 24;
    if (d > 0) return "up " + std::to_string(d) + " d " + std::to_string(h % 24) + " h";
    if (h > 0) return "up " + std::to_string(h) + " h " + std::to_string(m % 60) + " min";
    return "up " + std::to_string(m) + " min";
}

// ------------------------------------------------------------------ the desktop's menu
// Right-click on the wallpaper, after Serpantinum's popouts/DesktopMenu.qml: a row of icons
// (a terminal, a screenshot, night light, reload Eclipse), then where to go.
std::vector<Item> desk_menu_items(Panel& p) {
    std::vector<Item> items;
    if (p.widget.rfind("dock:", 0) == 0) { // right-click on an app in the dock
        const std::string name = p.widget.substr(5);
        const auto        all  = load_apps();
        const App*        app  = find_app(all, name);
        const std::string label = app ? app->name : name;
        items.push_back(header(label));
        if (app) {
            const std::string cmd = app->terminal ? config().terminal + " " + app->exec : app->exec;
            items.push_back(action("New window", "", icon::app, theme::lavender, [cmd] { util::spawn(cmd); return false; }));
        }
        items.push_back(action("Remove from dock", "Settings → More → Its apps puts it back", icon::trash, theme::red, [name] {
            std::istringstream in(config().dock_apps);
            std::string        kept;
            bool               gone = false;
            for (std::string w; in >> w;) {
                if (!gone && w == name) { gone = true; continue; } // (just the one, if it's there twice)
                kept += (kept.empty() ? "" : " ") + w;
            }
            config_set("dock_apps", kept); // eclipsed sees the file change and redraws the dock
            return false;
        }));
        items.push_back(action("Dock settings", "", icon::cog, theme::lavender, [&p] {
            p.switch_to(Mode::Settings);
            p.open_page = "More";
            return true;
        }));
        return items;
    }
    if (p.widget.size() > 9 && p.widget.compare(p.widget.size() - 9, 9, "_position") == 0) { // on a card: Remove first
        const std::string key = p.widget.substr(0, p.widget.size() - 9); // desk_weather_position -> desk_weather
        items.push_back(action("Remove this widget", "Settings → On the desktop brings it back", icon::trash, theme::red, [key] {
            config_set(key, "off"); // eclipsed sees the file change and takes the card away
            return false;
        }));
        items.push_back(action("Widget settings", "", icon::cog, theme::lavender, [&p] {
            p.switch_to(Mode::Settings);
            p.open_page = "On the desktop";
            return true;
        }));
    }
    auto icon_tile = [&](const std::string& name, const char* ic, bool on, std::function<bool()> run) {
        Item t      = tile(name, "", ic, theme::lavender, on);
        t.compact   = true;
        t.tile_cols = 4;
        t.run       = std::move(run);
        items.push_back(std::move(t));
    };
    icon_tile("Terminal", "\U000F018D", false, [] { util::spawn(config().terminal); return false; });
    {
        Item& s = (icon_tile("Screenshot", "\U000F019E", false, [] { util::spawn("eclipse-msg screenshot area"); return false; }), items.back());
        s.after_close = true; // (the menu gone first, so it isn't in the picture)
    }
    const bool night = night_light_on();
    icon_tile(night ? "Night light: on" : "Night light", icon::night, night, [] {
        set_night_light(!night_light_on());
        return false;
    });
    icon_tile("Reload Eclipse", icon::restart, false, [] { tell_eclipsed("reload"); return false; });
    items.push_back(action("Wallpaper", "", icon::images, theme::lavender, [&p] { p.switch_to(Mode::Wallpaper); return true; }));
    items.push_back(action("Desktop widgets", "", icon::monitor, theme::lavender, [&p] {
        p.switch_to(Mode::Settings);
        p.open_page = "On the desktop";
        return true;
    }));
    items.push_back(action("Theme", "", icon::palette, theme::lavender, [&p] {
        p.switch_to(Mode::Settings);
        p.open_page = "Look";
        return true;
    }));
    items.push_back(action("Settings", "", icon::cog, theme::lavender, [&p] { p.switch_to(Mode::Settings); return true; }));
    return items;
}

std::vector<Item> control_items(Panel& p) {
    std::vector<Item> items;
    auto&             c = config();

    // you: name, the date, how long the computer has been on; Enter: the power menu
    {
        std::string name = util::env_or("USER", "you");
        if (passwd* pw = getpwuid(getuid()); pw && pw->pw_gecos && *pw->pw_gecos) {
            std::string g = pw->pw_gecos;
            g             = g.substr(0, g.find(','));
            if (!g.empty()) name = g;
        }
        char      date[64];
        time_t    now = time(nullptr);
        struct tm lt;
        localtime_r(&now, &lt);
        strftime(date, sizeof date, "%A %d %B", &lt);
        Item me;
        me.kind       = Kind::Cover;
        me.title      = name;
        me.subtitle   = date;
        me.note       = uptime_text() + " · Enter: power menu";
        me.icon       = icon::power;
        me.icon_color = theme::lavender;
        const std::string face = util::home() + "/.face";
        if (access(face.c_str(), R_OK) == 0) me.cover = face;
        me.run = [&p] { p.switch_to(Mode::Power); return true; };
        items.push_back(std::move(me));
    }

    // the tiles: Enter (or a click) switches or acts; Ctrl + Enter opens the full panel
    const std::string ssid = p.status.network_name();
    Item wifi = tile("Wi-Fi", ssid.empty() ? "not connected" : ssid, ssid.empty() ? icon::wifi_off : icon::wifi[3], theme::blue, !ssid.empty());
    wifi.run  = [&p] { p.switch_to(Mode::Wifi); return true; }; // never switched off from here: it may be the connection in use
    items.push_back(std::move(wifi));

    Status::Bluetooth bt;
    auto              bt_devices = p.status.bluetooth_devices(&bt);
    if (bt.ok) {
        std::string state = bt.powered ? "on" : "off";
        for (auto& d : bt_devices)
            if (d.connected) state = d.name;
        Item t   = tile("Bluetooth", state, bt.powered ? icon::bt_on : icon::bt_off, theme::blue, bt.powered);
        t.toggle = [&p](bool v) {
            p.status.bluetooth_set_power(v);
            p.recheck_ms = 400; // the adapter takes a moment to come up
        };
        t.run_ctrl = [&p] { p.switch_to(Mode::Bluetooth); return true; };
        items.push_back(std::move(t));
    }

    const bool dnd = dnd_on();
    Item       quiet = tile("Do Not Disturb", dnd ? "on" : "off", dnd ? icon::bell_off : icon::bell, theme::peach, dnd);
    quiet.toggle     = [](bool v) { tell_eclipsed(v ? "dnd on" : "dnd off"); };
    quiet.run_ctrl   = [&p] { p.switch_to(Mode::Notifications); return true; };
    items.push_back(std::move(quiet));

    {
        const bool night = night_light_on();
        Item       t     = tile("Night light", night_light_installed() ? (night ? "on" : "off") : "not installed", icon::night, theme::yellow, night);
        t.toggle         = [](bool v) {
            set_night_light(v);
            usleep(100000); // let it start or go before the tile is read again
        };
        t.run_ctrl = [&p] { p.switch_to(Mode::Brightness); return true; };
        items.push_back(std::move(t));
    }

    const bool awake = tell_eclipsed("awake status") == "on"; // (a bare "awake" would toggle it)
    Item       stay  = tile("Stay awake", awake ? "on: no locking" : "off", icon::sleep, theme::green, awake);
    stay.toggle      = [](bool v) { tell_eclipsed(v ? "awake on" : "awake off"); };
    items.push_back(std::move(stay));

    if (const auto profiles = p.status.power_profiles(); profiles.ok) {
        struct P { const char* id; const char* name; const char* ic; };
        static const P modes[] = {{"power-saver", "Power saver", icon::leaf}, {"balanced", "Balanced", icon::balance},
                                  {"performance", "Performance", icon::rocket}};
        std::vector<P> have;
        for (auto& m : modes)
            if (std::find(profiles.available.begin(), profiles.available.end(), m.id) != profiles.available.end()) have.push_back(m);
        size_t at = 0;
        for (size_t i = 0; i < have.size(); i++)
            if (profiles.active == have[i].id) at = i;
        if (!have.empty()) {
            Item t = tile("Power mode", have[at].name, have[at].ic, theme::green, profiles.active != "balanced");
            t.run  = [&p, have, at] { // the next one
                p.status.set_power_profile(have[(at + 1) % have.size()].id);
                p.rebuild();
                return true;
            };
            t.run_ctrl = [&p] { p.switch_to(Mode::Battery); return true; };
            items.push_back(std::move(t));
        }
    }

    const bool dark = c.theme_mode != "light";
    Item       mode = tile("Dark mode", dark ? "on" : "off", icon::palette, theme::mauve, dark);
    mode.toggle     = [](bool v) { config_set("theme_mode", v ? "dark" : "light"); config().load(); };
    items.push_back(std::move(mode));

    Item shot        = tile("Screenshot", "an area", icon::images, theme::teal, false);
    shot.run         = [] { tell_eclipsed("screenshot area"); return false; }; // after the panel has gone
    shot.after_close = true;
    items.push_back(std::move(shot));

    Item more = tile("Settings", "everything else", icon::cog, theme::subtext, false);
    more.run  = [&p] { p.switch_to(Mode::Settings); return true; };
    items.push_back(std::move(more));

    // at a glance: the weather, the processor and memory, each opening its own panel. They
    // keep moving while the panel is open (read again every two seconds; nothing when closed).
    items.push_back(header("At a glance"));
    {
        const auto w   = weather::read();
        const auto key = util::read_file(weather::dir() + "/key").value_or("");
        Item       t   = w.ok && key == weather::cache_key()
                             ? tile(std::to_string(w.temp) + w.unit, weather::describe(w.code), weather::icon(w.code, w.day), theme::yellow, true)
                             : tile("Weather", c.weather_location.empty() ? "set a town" : "not fetched yet", weather::icon(3, true), theme::yellow, false);
        t.run = [&p] { p.switch_to(Mode::Weather); return true; };
        if (c.weather_location.empty()) t.run = [&p] { p.switch_to(Mode::Settings); return true; };
        items.push_back(std::move(t));

        const SysSample s   = sample_system();
        char            buf[64];
        if (s.cpu >= 0) snprintf(buf, sizeof buf, "%.0f%%%s", s.cpu, s.temp > 0 ? (" · " + std::to_string((int)std::lround(s.temp)) + "°C").c_str() : "");
        else snprintf(buf, sizeof buf, "…");
        Item cpu  = tile("Processor", buf, icon::gauge, theme::peach, false);
        cpu.meter = s.cpu >= 0 ? (int)std::lround(s.cpu) : 0;
        cpu.run   = [&p] { p.switch_to(Mode::System); return true; };
        items.push_back(std::move(cpu));

        snprintf(buf, sizeof buf, "%.1f of %.0f GB", s.mem_used, s.mem_total);
        Item mem  = tile("Memory", buf, icon::memory, theme::mauve, false);
        mem.meter = s.mem_total > 0 ? (int)std::lround(100 * s.mem_used / s.mem_total) : 0;
        mem.run   = [&p] { p.switch_to(Mode::System); return true; };
        items.push_back(std::move(mem));
        p.live_ms = s.cpu >= 0 ? 2000 : 400; // the first CPU reading needs a second look
    }

    // volume and brightness
    if (!p.audio.connected()) {
        p.audio.on_change = [&p] { p.audio_changed = true; };
        if (p.audio.connect()) p.audio.wait_ready(400);
    }
    if (p.audio.connected()) {
        const auto out = p.audio.output();
        if (out.ok) {
            items.push_back(slider("Volume", out.muted ? icon::vol_mute : icon::vol_hi, out.percent,
                                   [&p](int v) { p.audio.set_volume(Audio::Kind::Output, v); }));
            if (!out.muted) items.back().done = play_volume_sound;
        }
    }
    if (const auto now = backlight::read(); now.ok)
        items.push_back(slider("Brightness", icon::sun, now.percent, [&p](int v) {
            backlight::set(p.status.system_bus(), std::max(v, 1)); // never all the way to black
            tell_eclipsed("refresh");
        }));

    // what's playing, if anything: Enter plays or pauses
    auto players = p.status.players();
    if (!players.empty()) {
        auto& m = players[0];
        for (auto& x : players)
            if (x.playing) { m = x; break; }
        Item cover;
        cover.kind       = Kind::Cover;
        cover.title      = m.title.empty() ? "Unknown track" : m.title;
        cover.subtitle   = m.artist;
        cover.note       = m.name + (m.playing ? " · playing · Enter pauses" : " · paused · Enter plays");
        cover.icon       = m.playing ? icon::music : icon::music_off;
        cover.icon_color = m.playing ? theme::teal : theme::overlay0;
        cover.cover      = local_art(p, m.art);
        cover.run        = [&p, player = m.player] {
            p.status.media_command(player, "PlayPause");
            usleep(200000);
            p.rebuild();
            return true;
        };
        items.push_back(std::move(cover));
    }

    // and the way out: four small buttons, as the power menu has them
    for (const char* name : {"Lock", "Suspend", "Restart", "Shut down"})
        for (auto& it : power_items())
            if (it.title == name) {
                Item b      = tile(it.title, "", it.icon, it.icon_color, false);
                b.tile_cols = 4;
                b.command   = it.command;
                items.push_back(std::move(b));
            }
    return items;
}

// ------------------------------------------------------------------ side drawer
// What slides out when the pointer touches the screen's edge (eclipse.conf: side_drawer): sound
// and light, the timer, and the way out. It goes again when the pointer leaves it.
std::vector<Item> side_items(Panel& p) {
    std::vector<Item> items;
    if (!p.audio.connected()) {
        p.audio.on_change = [&p] { p.audio_changed = true; };
        if (p.audio.connect()) p.audio.wait_ready(400);
    }
    if (p.audio.connected())
        if (const auto out = p.audio.output(); out.ok) {
            items.push_back(slider("Volume", out.muted ? icon::vol_mute : icon::vol_hi, out.percent,
                                   [&p](int v) { p.audio.set_volume(Audio::Kind::Output, v); }));
            if (!out.muted) items.back().done = play_volume_sound;
        }
    if (const auto now = backlight::read(); now.ok)
        items.push_back(slider("Light", icon::sun, now.percent, [&p](int v) {
            backlight::set(p.status.system_bus(), std::max(v, 1));
            tell_eclipsed("refresh");
        }));

    // the timer: how it stands, and quick starts
    const std::string st = tell_eclipsed("timer status"); // "pomodoro running 24:12 focus"
    std::istringstream in(st);
    std::string        mode, state, left, phase;
    in >> mode >> state >> left >> phase;
    const bool running = state == "running";
    items.push_back(header(mode.empty() ? "Timer" : running ? "Timer · " + mode + " " + left + (phase.empty() ? "" : " · " + phase)
                                                            : "Timer"));
    auto timer_tile = [&p](const std::string& name, const char* ic, const std::string& cmd) {
        Item t      = tile(name, "", ic, theme::peach, false);
        t.tile_cols = 4;
        t.run       = [&p, cmd] {
            tell_eclipsed(cmd.c_str());
            p.rebuild();
            return true;
        };
        return t;
    };
    items.push_back(timer_tile("5 min", icon::clock, "timer start 5"));
    items.push_back(timer_tile("Focus", icon::clock, "timer pomodoro"));
    items.push_back(timer_tile("Watch", icon::clock, "timer stopwatch"));
    items.push_back(running ? timer_tile("Pause", icon::pause, "timer pause") : timer_tile("Reset", icon::restart, "timer reset"));
    if (running) p.live_ms = 1000; // its time, moving while the drawer is out

    items.push_back(header("Session"));
    for (const char* name : {"Lock", "Suspend", "Restart", "Shut down"})
        for (auto& it : power_items())
            if (it.title == name) {
                Item b      = tile(it.title == "Shut down" ? "Off" : it.title, "", it.icon, it.icon_color, false);
                b.tile_cols = 4;
                b.command   = it.command;
                items.push_back(std::move(b));
            }
    return items;
}

// ------------------------------------------------------------------ window switcher (Alt + Tab)
// Every window, most recently used first, so one Alt + Tab goes back to the last one.
std::vector<Item> window_items(Panel& p) {
    std::vector<Item> items;
    if (p.apps.empty()) p.apps = launcher_apps(); // for the icons
    struct W { std::string addr, title, cls, ws; int recent; };
    std::vector<W> wins;
    try {
        for (auto& w : nlohmann::json::parse(hypr_request("j/clients")))
            if (w.value("mapped", true))
                wins.push_back({w.value("address", ""), w.value("title", ""), w.value("class", ""),
                                w.contains("workspace") ? w["workspace"].value("name", "") : "", w.value("focusHistoryID", 999)});
    } catch (...) {
    }
    std::sort(wins.begin(), wins.end(), [](auto& a, auto& b) { return a.recent < b.recent; });
    for (auto& w : wins) {
        const App* owner     = app_of_window(p, w.cls);
        const bool minimised = w.ws == "special:minimized";
        Item it;
        it.title    = w.title.empty() ? w.cls : w.title;
        it.subtitle = (owner ? owner->name : w.cls) + (minimised ? " · minimised" : " · workspace " + w.ws);
        it.app_icon = owner ? owner->icon : w.cls;
        it.icon     = icon::window;
        it.run      = focus_window(w.addr, minimised);
        it.after_close = true;
        items.push_back(std::move(it));
    }
    if (items.empty()) items.push_back(info("No windows open", "", icon::window));
    return items;
}

// ------------------------------------------------------------------ a tray app's menu
// Tray apps describe their right-click menu over D-Bus (com.canonical.dbusmenu) instead of
// drawing it, precisely so that a shell can show it in its own style. Each level is fetched
// when it is opened.
std::vector<Item> tray_menu_items(Panel& p) {
    constexpr const char* MENU = "com.canonical.dbusmenu";
    std::vector<Item>     items;
    sd_bus*               bus = p.status.user_bus();
    if (!bus || p.menu_service.empty() || p.menu_path.empty()) {
        items.push_back(info("No menu", "", icon::info));
        return items;
    }
    const int   parent = p.menu_stack.empty() ? 0 : p.menu_stack.back();
    const char *svc = p.menu_service.c_str(), *path = p.menu_path.c_str();
    {
        dbus::Error err; // lets the app fill the menu in; many only build it now
        sd_bus_call_method(bus, svc, path, MENU, "AboutToShow", &err, nullptr, "i", parent);
    }
    if (!p.menu_stack.empty())
        items.push_back(action("Back", "", icon::left, theme::subtext, [&p] {
            p.menu_stack.pop_back();
            p.rebuild();
            return true;
        }));

    dbus::Error err;
    dbus::Msg   r;
    if (sd_bus_call_method(bus, svc, path, MENU, "GetLayout", &err, &r.m, "iias", parent, 1, 0) < 0) {
        items.push_back(info("The app didn't answer", err.text(), icon::info));
        return items;
    }
    uint32_t revision = 0;
    int32_t  id       = 0;
    sd_bus_message_read(r.m, "u", &revision);
    sd_bus_message_enter_container(r.m, 'r', "ia{sv}av");
    sd_bus_message_read(r.m, "i", &id);
    dbus::Dict root;
    dbus::read_dict(r.m, root);
    if (sd_bus_message_enter_container(r.m, 'a', "v") > 0) {
        while (sd_bus_message_enter_container(r.m, 'v', "(ia{sv}av)") > 0) {
            sd_bus_message_enter_container(r.m, 'r', "ia{sv}av");
            int32_t child = 0;
            sd_bus_message_read(r.m, "i", &child);
            dbus::Dict d;
            dbus::read_dict(r.m, d);
            sd_bus_message_skip(r.m, "av");
            sd_bus_message_exit_container(r.m);
            sd_bus_message_exit_container(r.m);

            if (d.has("visible") && !d.flag("visible")) continue;
            if (d.str("type") == "separator") continue;
            std::string label;
            const std::string raw = d.str("label");
            for (size_t i = 0; i < raw.size(); i++) { // "_Quit" marks Q as the shortcut letter; "__" is a real underscore
                if (raw[i] == '_' && (i + 1 >= raw.size() || raw[i + 1] != '_')) continue;
                if (raw[i] == '_') i++;
                label += raw[i];
            }
            if (label.empty()) continue;
            const bool enabled = !d.has("enabled") || d.flag("enabled");
            const bool submenu = d.str("children-display") == "submenu";
            const bool checked = !d.str("toggle-type").empty() && d.num("toggle-state") == 1;
            if (!enabled) {
                Item it  = info(label, "", nullptr, theme::overlay0);
                it.faded = true;
                items.push_back(it);
            } else if (submenu) {
                items.push_back(action(label, "›", nullptr, theme::subtext, [&p, child] {
                    p.menu_stack.push_back(child);
                    p.rebuild();
                    return true;
                }));
            } else {
                items.push_back(action(label, checked ? "✓" : "", nullptr, theme::subtext, [&p, child, bus] {
                    dbus::Error e;
                    sd_bus_call_method(bus, p.menu_service.c_str(), p.menu_path.c_str(), "com.canonical.dbusmenu", "Event", &e, nullptr, "isvu",
                                       child, "clicked", "i", 0, (uint32_t)time(nullptr));
                    return false;
                }));
            }
        }
    }
    if (items.empty()) items.push_back(info("This app's menu is empty", "", icon::info));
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

std::vector<App> launcher_apps() {
    auto apps = load_apps();
    add_settings_apps(apps);
    return apps;
}

// ------------------------------------------------------------------ modes
const std::vector<ModeInfo>& all_modes() {
    static const std::vector<ModeInfo> m = {
        {Mode::Apps, "", "Search apps, or type ? to ask Claude", "\U000F0349", true, 580},
        {Mode::Power, "--power", "Power", icon::power, false, 360},
        {Mode::Wallpaper, "--wallpaper", "Wallpaper · Enter: every screen · Ctrl+Enter: this one", icon::images, true, 580},
        {Mode::Notifications, "--notifications", "Notifications", icon::bell, false, 460},
        {Mode::Wifi, "--wifi", "Wi-Fi", icon::wifi[3], false, 440},
        {Mode::Bluetooth, "--bluetooth", "Bluetooth", icon::bt, false, 420},
        {Mode::Audio, "--audio", "Sound", icon::vol_hi, false, 460},
        {Mode::Brightness, "--brightness", "Brightness", icon::sun, false, 400},
        {Mode::Battery, "--battery", "Battery", icon::bat_full, false, 420},
        {Mode::Media, "--media", "Now playing", icon::music, false, 460},
        {Mode::Calendar, "--calendar", "Calendar", icon::calendar, false, 420},
        {Mode::Clipboard, "--clipboard", "Clipboard", icon::clipboard, true, 540},
        {Mode::Settings, "--settings", "Search settings", icon::cog, true, 460},
        {Mode::Keys, "--keys", "Keyboard shortcuts", icon::keyboard, true, 620},
        {Mode::TrayMenu, "--tray-menu", "Menu", icon::app, false, 320},
        {Mode::Windows, "--windows", "Windows · release Alt to switch", icon::window, false, 560},
        {Mode::Weather, "--weather", "Weather", weather::icon(2, true), false, 460},
        {Mode::Emoji, "--emoji", "Search emoji · Enter copies it", "\U000F0785", true, 520},
        {Mode::Dmenu, "--dmenu", "Choose", "\U000F0349", true, 580},
        {Mode::System, "--system", "System", icon::gauge, false, 560},
        {Mode::Control, "--control", "Control centre", icon::tune, false, 460},
        {Mode::Side, "--side", "Quick", icon::tune, false, 320},
        {Mode::Dashboard, "--dashboard", "Dashboard", icon::calendar, false, 1360},
        {Mode::DeskMenu, "--desktop-menu", "Desktop", icon::monitor, false, 230},
        {Mode::Agent, "--agent", "Ask Claude to do something · Enter asks", icon::claude, true, 640},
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

// ------------------------------------------------------------------ the Claude panel
// What the agent (bin/eclipse-agent) is doing, read from its folder in $XDG_RUNTIME_DIR:
// `question`, `answer` (written as it streams in), `step` (the tool it is using now) and
// `state`. The panel watches the folder with inotify, so the answer shows as it is written.
namespace {

std::string agent_dir() { return util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-agent"; }
std::string agent_read(const char* name) { return util::read_file(agent_dir() + "/" + name).value_or(""); }

bool agent_working() {
    if (util::trim(agent_read("state")) != "working") return false;
    const int pid = atoi(agent_read("pid").c_str());
    return pid > 0 && kill(pid, 0) == 0;
}

// Text as lines no wider than `px` in the panel's font. Its own line breaks stay; a blank line
// between paragraphs stays one blank line. Markdown's ** and leading "- " are tidied away.
std::vector<std::string> wrap_text(const std::string& text, int px) {
    std::vector<std::string> out;
    std::istringstream       para(text);
    for (std::string l; std::getline(para, l);) {
        l = util::trim(l);
        for (size_t at; (at = l.find("**")) != std::string::npos;) l.erase(at, 2);
        if (l.rfind("- ", 0) == 0 || l.rfind("* ", 0) == 0) l = "•  " + l.substr(2);
        if (l.empty()) {
            if (!out.empty() && !out.back().empty()) out.push_back("");
            continue;
        }
        std::string        cur;
        std::istringstream words(l);
        for (std::string w; words >> w;) {
            const std::string t = cur.empty() ? w : cur + " " + w;
            int tw = 0, th = 0;
            draw::measure(t, {theme::font}, tw, th);
            if (tw > px && !cur.empty()) { out.push_back(cur); cur = w; }
            else cur = t;
        }
        if (!cur.empty()) out.push_back(cur);
    }
    while (!out.empty() && out.back().empty()) out.pop_back();
    return out;
}

Item text_line(const std::string& t, bool faded = false) {
    Item i  = info(t);
    i.line  = true;
    i.faded = faded;
    return i;
}

int count_active_routines() {
    const std::string path = util::env_or("XDG_CONFIG_HOME", util::home() + "/.config") + "/eclipse/agent-routines";
    auto              text = util::read_file(path);
    if (!text) return 0;
    int                n = 0;
    std::istringstream in(*text);
    for (std::string line; std::getline(in, line);) {
        line = util::trim(line);
        if (line.empty() || line[0] == '#') continue;
        // name | schedule | days | enabled | prompt
        size_t p = 0;
        for (int k = 0; k < 3 && p != std::string::npos; ++k) p = line.find('|', p + (k ? 1 : 0));
        if (p == std::string::npos) continue;
        const size_t q = line.find('|', p + 1);
        if (q == std::string::npos) continue;
        const std::string en = util::trim(line.substr(p + 1, q - p - 1));
        if (en == "on" || en == "true" || en == "1") ++n;
    }
    return n;
}

} // namespace

std::vector<Item> agent_items(Panel& p) {
    std::vector<Item> out;
    const std::string dir = agent_dir();
    std::error_code   ec;
    std::filesystem::create_directories(dir, ec);

    const bool        working = agent_working();
    const std::string q       = util::trim(agent_read("question"));
    const std::string answer  = agent_read("answer");
    const std::string step    = util::trim(agent_read("step"));

    // something attached to the next ask (eclipse-agent about selection|screen)
    if (std::filesystem::exists(dir + "/context.txt", ec)) {
        std::string t = util::trim(util::read_file(dir + "/context.txt").value_or(""));
        for (char& c : t) if (c == '\n' || c == '\t') c = ' ';
        if (t.size() > 70) t = t.substr(0, 70) + "…";
        out.push_back(info("About the text you selected", "“" + t + "”", icon::clipboard, theme::lavender));
    }
    if (std::filesystem::exists(dir + "/context.png", ec))
        out.push_back(info("About the part of the screen you picked", "type your question", icon::image, theme::lavender));

    auto memory_row = [] { // its notes about you (eclipse-agent remember)
        return action("What Claude knows about you", "your notes for it, read on every ask · Enter to edit", icon::pencil,
                      theme::lavender, [] {
                          util::spawn("eclipse-agent memory --open");
                          return false;
                      });
    };
    if (q.empty() && !working) { // nothing asked yet
        out.push_back(header("Ask Claude to do something on this computer"));
        for (const char* e : {"“turn the volume down to 30%”", "“make the bar islands and the theme nord”",
                              "“every weekday at 22:00 turn on dnd”", "“what's on my calendar today?”",
                              "“open a coding workspace with foot”"})
            out.push_back(text_line(e, true));
        out.push_back(action("Daily briefing", "weather, today's calendar and system check · Enter to run", icon::sun, theme::yellow, [&p] {
            util::spawn("eclipse-agent briefing");
            p.rebuild();
            return true;
        }));
        const int nr = count_active_routines();
        out.push_back(action("Daily routines",
                             nr ? std::to_string(nr) + (nr == 1 ? " routine on" : " routines on") + " · Enter to edit"
                                : "scheduled prompts (morning, wind-down...) · Enter to edit",
                             icon::clock, theme::teal, [] {
                                 util::spawn("eclipse-agent routine --open");
                                 return false;
                             }));
        out.push_back(agent_provider_row(p));
        out.push_back(memory_row());
        return out;
    }

    out.push_back(header(q));
    // a backup answered (Claude's usage limit): who, and when Claude is back
    if (const std::string who = util::trim(agent_read("provider")); !who.empty() && who != "Claude") {
        std::string back;
        if (const time_t t = claude_back_at()) {
            char hm[16];
            tm   lt{};
            localtime_r(&t, &lt);
            strftime(hm, sizeof hm, "%H:%M", &lt);
            back = std::string("Claude's limit is reached: it is back at ") + hm;
        }
        out.push_back(info("Answered by " + who, back, icon::info, theme::yellow));
    }
    const auto lines = wrap_text(answer, mode_info(Mode::Agent).width - 60);
    if (lines.empty()) {
        if (working) out.push_back(info(step.empty() ? "Thinking…" : step, "", icon::claude, theme::yellow));
    } else {
        for (auto& l : lines) out.push_back(text_line(l));
        if (working && !step.empty()) out.push_back(text_line(step, true));
    }
    if (working) {
        out.push_back(action("Stop", "Esc just closes this: the answer still comes, as a notification", icon::alert, theme::red, [] {
            util::spawn("eclipse-agent stop");
            return true;
        }));
        return out;
    }
    // It tried something that needs your OK: exactly that, to allow or not (eclipse-agent approve | deny)
    if (util::trim(agent_read("state")) == "approval") {
        out.push_back(header("Claude wants to"));
        std::istringstream wants(agent_read("denied"));
        for (std::string w; std::getline(wants, w);)
            for (auto& l : wrap_text(w, mode_info(Mode::Agent).width - 60)) out.push_back(text_line(l));
        out.push_back(action("Allow and carry on", "just this, once: Claude goes on from where it stopped", icon::check, theme::green, [] {
            util::spawn("eclipse-agent approve");
            return true;
        }));
        out.push_back(action("Not now", "nothing is changed", icon::alert, theme::red, [&p] {
            util::spawn("eclipse-agent deny");
            p.rebuild();
            return true;
        }));
        return out;
    }
    const std::string answered = util::trim(agent_read("provider"));
    const bool        claude   = answered.empty() || answered == "Claude";
    out.push_back(action(claude ? "Continue in Claude Code" : "Continue with " + answered, "a full chat in a terminal, which can do more", icon::claude, theme::peach, [] {
        util::spawn("eclipse-agent chat --continue");
        return false;
    }));
    if (!util::trim(answer).empty())
        out.push_back(action("Copy the answer", "", icon::copy, theme::lavender, [answer] {
            util::spawn("printf '%s' " + shell_quote(util::trim(answer)) + " | wl-copy");
            return false;
        }));
    out.push_back(agent_provider_row(p));
    out.push_back(memory_row());
    return out;
}

void agent_watch(Panel& p) {
    if (p.agent_fd >= 0) return;
    const std::string dir = agent_dir();
    std::error_code   ec;
    std::filesystem::create_directories(dir, ec);
    p.agent_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (p.agent_fd >= 0) inotify_add_watch(p.agent_fd, dir.c_str(), IN_CLOSE_WRITE | IN_MODIFY | IN_MOVED_TO | IN_DELETE);
    // we are showing it: eclipse-agent then sends no notification for an answer read here. Once,
    // here: written on every rebuild it would wake the watch above, which rebuilds, without end
    if (FILE* f = fopen((dir + "/viewing").c_str(), "w")) { fprintf(f, "%d\n", (int)getpid()); fclose(f); }
}

bool agent_change_matters(int fd) {
    alignas(inotify_event) char buf[4096];
    bool    matters = false;
    ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        for (char* q = buf; q < buf + n;) {
            auto* ev = reinterpret_cast<inotify_event*>(q);
            if (ev->len) {
                const std::string name = ev->name; // (not `viewing`, ours, nor stream.jsonl: the raw stream)
                if (name == "answer" || name == "question" || name == "step" || name == "state" || name == "denied" ||
                    name == "context.txt" || name == "context.png")
                    matters = true;
            }
            q += sizeof(inotify_event) + ev->len;
        }
    }
    return matters;
}

void agent_panel_left(Panel& p) {
    if (p.agent_fd < 0) return;
    close(p.agent_fd);
    p.agent_fd = -1;
    const std::string viewing = agent_dir() + "/viewing";
    if (atoi(util::read_file(viewing).value_or("0").c_str()) == (int)getpid()) unlink(viewing.c_str());
}

// With something typed: asking it comes first. After an answer it carries on from it
// (Ctrl + Enter: a new conversation instead).
std::vector<Item> agent_results(Panel& p) {
    const std::string typed = util::trim(p.query);
    if (typed.empty()) return p.items;
    std::vector<Item> out;
    if (agent_working()) {
        out.push_back(info("Claude is still working on the last one", "Stop it first, or wait for it", icon::claude, theme::yellow));
    } else {
        const bool answered = !util::trim(agent_read("question")).empty();
        auto       ask      = [&p, typed](bool follow) {
            util::spawn("eclipse-agent ask " + std::string(follow ? "--follow " : "") + shell_quote(typed));
            p.query.clear();
            p.rebuild();
            return true;
        };
        Item it = action(answered ? "Ask: " + typed : "Ask Claude: " + typed,
                         answered ? "Enter: carry on from the answer · Ctrl+Enter: a new question" : "Enter asks",
                         icon::claude, theme::peach, [ask] { return ask(true); });
        if (!answered) it.run = [ask] { return ask(false); };
        it.run_ctrl = [ask] { return ask(false); };
        out.push_back(std::move(it));
    }
    for (auto& it : p.items) out.push_back(it);
    return out;
}

std::vector<Item> build_items(Panel& p) {
    switch (p.mode) {
        case Mode::Apps:
            if (p.apps.empty()) p.apps = launcher_apps();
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
        case Mode::Dashboard: p.live_ms = 15000; return {}; // its clock: redrawn every 15 s while open
        case Mode::DeskMenu: return desk_menu_items(p);
        case Mode::Clipboard: return clipboard_items(p);
        case Mode::Settings: return settings_items(p);
        case Mode::Keys: return keys_items();
        case Mode::TrayMenu: return tray_menu_items(p);
        case Mode::Windows: return window_items(p);
        case Mode::Weather: return weather_items();
        case Mode::Emoji: return {};
        case Mode::Dmenu: return dmenu_items(p);
        case Mode::System: return system_items(p);
        case Mode::Control: return control_items(p);
        case Mode::Side: return side_items(p);
        case Mode::Agent: return agent_items(p);
    }
    return {};
}

std::vector<Item> filter_items(Panel& p) {
    if (p.ask.active()) { // typing one value (Panel::ask_for)
        const bool empty = p.query.empty();
        std::string sub  = empty && !p.ask.allow_empty ? "type, then Enter · Esc goes back"
                         : empty                       ? "Enter leaves it empty · Esc goes back"
                                                       : "Enter to save · Esc goes back";
        if (p.ask.secret && !empty) sub = "Enter to connect · Esc goes back";
        std::string title = p.ask.hint.empty() ? p.ask.prompt : p.ask.hint;
        bool        warn  = false;
        if (p.ask.check && !empty) title = p.ask.check(util::trim(p.query), warn);
        Item it = action(title, sub, warn ? icon::alert : p.ask.icon ? p.ask.icon : icon::pencil,
                         warn ? theme::red : theme::lavender, [&p] {
                             if (p.query.empty() && !p.ask.allow_empty) return true;
                             auto done = std::move(p.ask.done); // may start another question
                             // a password is taken as typed, spaces and all; anything else is trimmed
                             const std::string value = p.ask.secret ? p.query : util::trim(p.query);
                             p.ask = {};
                             p.query.clear();
                             const bool keep = done(value);
                             p.rebuild();
                             return keep;
                         });
        return {it};
    }
    if (p.mode == Mode::Apps) return app_results(p);
    if (p.mode == Mode::Agent) return agent_results(p);
    if (p.mode == Mode::Emoji) return emoji_results(p, p.query);
    if (!mode_info(p.mode).search || p.query.empty()) return p.items;
    std::string       q = lower(util::trim(p.query));
    std::vector<Item> out;
    std::string       page; // Settings: the page a row is on (searched too, and named with what's found)
    for (auto& it : p.items) {
        if (it.page) page = it.title;
        if (it.kind == Kind::Header) continue;
        if (lower(page + " " + it.title + " " + it.subtitle).find(q) == std::string::npos) continue;
        out.push_back(it);
        if (!page.empty()) out.back().subtitle = page + (it.subtitle.empty() ? "" : "  ·  " + it.subtitle);
    }
    return out;
}

// The wallpaper picker's colour groups (panel.hpp)
const char* const  wall_hue_names[WALL_HUES]   = {"Red", "Orange", "Yellow", "Green", "Blue", "Purple", "Pink", "Grey"};
const theme::Color wall_hue_colours[WALL_HUES] = {theme::hex(0xf05050), theme::hex(0xf5a040), theme::hex(0xf0d050), theme::hex(0x60c070),
                                                  theme::hex(0x4f8ff0), theme::hex(0x9a6ff0), theme::hex(0xf07ab8), theme::hex(0x9aa0aa)};
bool wallpaper_carousel() { return config().wallpaper_picker != "grid"; }
