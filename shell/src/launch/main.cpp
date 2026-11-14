// eclipse-launch: app launcher, "ask Claude" box and power menu.
// It only runs while it's open. Running it again while it's open closes it.

#include <linux/input-event-codes.h>
#include <poll.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>

#include "apps.hpp"
#include "client.hpp"
#include "config.hpp"
#include "draw.hpp"
#include "surface.hpp"
#include "util.hpp"

namespace {

constexpr int WIDTH = 580, INPUT_H = 52, ROW_H = 40, ROWS = 8, PAD = 10;

struct Item {
    std::string title, subtitle, command, history_id;
    const char* icon = nullptr; // Nerd Font glyph, optional
    theme::Color icon_color = theme::subtext;
    std::string wallpaper;      // wallpaper picker: the file to switch to
};

enum class Mode { Apps, Power, Wallpaper, Notifications };

std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out + "'";
}

// Only one launcher at a time: if one is open, close it and exit (so the key toggles).
bool toggle_existing() {
    std::string path = util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-launch.pid";
    std::ifstream in(path);
    pid_t         pid = 0;
    if (in >> pid && pid > 0 && pid != getpid()) {
        auto comm = util::read_file("/proc/" + std::to_string(pid) + "/comm");
        if (comm && util::trim(*comm) == "eclipse-launch" && kill(pid, SIGTERM) == 0) return true;
    }
    std::ofstream(path, std::ios::trunc) << getpid();
    return false;
}

void remove_pidfile() { unlink((util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-launch.pid").c_str()); }

std::vector<Item> power_items() {
    return {
        {"Lock", "Lock the screen", "loginctl lock-session", "", "\U000F033E", theme::lavender},
        {"Log out", "End the Hyprland session", "hyprctl dispatch 'hl.dsp.exit()'", "", "\U000F0343", theme::blue},
        {"Suspend", "Sleep, keeping your work open", "systemctl suspend", "", "\U000F04B2", theme::teal},
        {"Reboot", "Restart the computer", "systemctl reboot", "", "\U000F0709", theme::peach},
        {"Shut down", "Turn the computer off", "systemctl poweroff", "", "\U000F0425", theme::red},
    };
}

std::string short_home(const std::string& p) {
    std::string h = util::home();
    return p.rfind(h, 0) == 0 ? "~" + p.substr(h.size()) : p;
}

// Images in the wallpaper folder (eclipse.conf: wallpaper_dir) and Eclipse's own.
std::vector<Item> wallpaper_items() {
    namespace fs = std::filesystem;
    std::vector<Item> items;
    std::string       current = expand_home(config().wallpaper);
    for (std::string dir : {expand_home(config().wallpaper_dir), util::home() + "/.config/hypr/wallpapers"}) {
        std::error_code         ec;
        std::vector<fs::path>   files;
        for (auto& e : fs::directory_iterator(dir, ec)) {
            std::string ext = lower(e.path().extension().string());
            if (e.is_regular_file(ec) && (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp" || ext == ".bmp"))
                files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());
        for (auto& f : files) {
            fs::path canon = fs::weakly_canonical(f, ec);
            bool     now   = canon == fs::weakly_canonical(current, ec);
            Item     it;
            it.title      = f.filename().string();
            it.subtitle   = now ? "current" : short_home(f.parent_path().string());
            it.wallpaper  = canon.string();
            it.icon       = now ? "\U000F012C" : "\U000F02E9"; // check / image
            it.icon_color = now ? theme::green : theme::blue;
            if (std::none_of(items.begin(), items.end(), [&](auto& x) { return x.wallpaper == it.wallpaper; }))
                items.push_back(std::move(it));
        }
    }
    return items;
}

// What eclipsed has shown, newest first (it keeps the last 50 while you're logged in).
std::vector<Item> notification_items() {
    std::vector<Item> items;
    std::ifstream     f(util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-notifications");
    std::string       line;
    auto unescape = [](const std::string& s) {
        std::string o;
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                char n = s[++i];
                o += n == 't' ? '\t' : n == 'n' ? '\n' : n;
            } else {
                o += s[i];
            }
        }
        return o;
    };
    long now = time(nullptr);
    while (std::getline(f, line)) {
        std::vector<std::string> col;
        size_t start = 0, tab;
        while ((tab = line.find('\t', start)) != std::string::npos) {
            col.push_back(line.substr(start, tab - start));
            start = tab + 1;
        }
        col.push_back(line.substr(start));
        if (col.size() < 4) continue;
        long        ago = now - std::atol(col[0].c_str());
        std::string when = ago < 60 ? "now" : ago < 3600 ? std::to_string(ago / 60) + "m" : ago < 86400 ? std::to_string(ago / 3600) + "h" : std::to_string(ago / 86400) + "d";
        std::string app = unescape(col[1]), summary = unescape(col[2]), body = unescape(col[3]);
        std::string flat_body = body;
        std::replace(flat_body.begin(), flat_body.end(), '\n', ' ');
        Item it;
        it.title      = summary.empty() ? app : summary;
        it.subtitle   = (app.empty() ? "" : app + " · ") + when + (flat_body.empty() ? "" : " · " + flat_body);
        it.command    = "printf '%s' " + shell_quote(summary + (body.empty() ? "" : "\n" + body)) + " | wl-copy";
        it.icon       = "\U000F009A";
        it.icon_color = theme::peach;
        items.push_back(std::move(it));
    }
    return items;
}

} // namespace

int main(int argc, char** argv) {
    Mode mode = Mode::Apps;
    if (argc > 1) {
        if (!strcmp(argv[1], "--power")) mode = Mode::Power;
        else if (!strcmp(argv[1], "--wallpaper")) mode = Mode::Wallpaper;
        else if (!strcmp(argv[1], "--notifications")) mode = Mode::Notifications;
        else {
            printf("eclipse-launch                  open the app launcher (type ? to ask Claude)\n"
                   "eclipse-launch --power          open the power menu\n"
                   "eclipse-launch --wallpaper      pick a wallpaper (from wallpaper_dir in eclipse.conf)\n"
                   "eclipse-launch --notifications  recent notifications; Enter copies one\n"
                   "Run it again while it's open to close it.\n");
            return strcmp(argv[1], "--help") && strcmp(argv[1], "-h") ? 1 : 0;
        }
    }
    const bool power = mode == Mode::Power;
    if (toggle_existing()) return 0;
    config().load();

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    int sig_fd = signalfd(-1, &mask, SFD_CLOEXEC);

    Client client;
    if (!client.connect()) { remove_pidfile(); return 1; }

    History           history;
    std::vector<App>  apps;
    std::vector<Item> fixed; // power, wallpaper and notification lists
    if (mode == Mode::Apps) {
        apps = load_apps();
        // Settings live in plain files; these open them in your editor.
        apps.push_back({"eclipse-settings", "Eclipse settings", "", "Bar widgets, wallpaper, clock and commands",
                        "settings config preferences bar widgets", config().editor + " " + shell_quote(Config::path()), false});
        apps.push_back({"hyprland-settings", "Hyprland settings", "", "Keybinds, window rules, look and autostart",
                        "settings config keybinds binds", config().editor + " " + shell_quote(util::home() + "/.config/hypr"), false});
    } else if (mode == Mode::Power) fixed = power_items();
    else if (mode == Mode::Wallpaper) fixed = wallpaper_items();
    else fixed = notification_items();

    std::vector<Item> results;
    std::string       query;
    int               selected = 0, scroll = 0;
    bool              running  = true;

    auto refilter = [&] {
        results.clear();
        if (mode != Mode::Apps) {
            std::string q = lower(util::trim(query));
            for (auto& it : fixed)
                if (lower(it.title + " " + it.subtitle).find(q) != std::string::npos) results.push_back(it);
        } else if (!query.empty() && query[0] == '?') {
            std::string prompt = util::trim(query.substr(1));
            results.push_back({"Ask Claude", prompt.empty() ? "Type what you want done, e.g. ? download the Arch ISO"
                                                            : prompt,
                               prompt.empty() ? "" : config().claude + " " + shell_quote(prompt), "",
                               "\U000F0674", theme::peach});
        } else {
            std::string q = lower(util::trim(query));
            std::vector<std::pair<int, const App*>> scored;
            for (auto& a : apps)
                if (int s = score(a, q)) scored.push_back({s + history.count(a.id) * 25, &a});
            std::stable_sort(scored.begin(), scored.end(), [](auto& x, auto& y) {
                if (x.first != y.first) return x.first > y.first;
                return lower(x.second->name) < lower(y.second->name);
            });
            for (auto& [s, a] : scored) {
                std::string cmd = a->terminal ? config().terminal + " " + a->exec : a->exec;
                results.push_back({a->name, a->comment.empty() ? a->generic : a->comment, cmd, a->id});
            }
            if (!q.empty()) // always offer Claude as the last option
                results.push_back({"Ask Claude", util::trim(query), config().claude + " " + shell_quote(util::trim(query)),
                                   "", "\U000F0674", theme::peach});
        }
        selected = 0;
        scroll   = 0;
    };
    refilter();

    auto launch = [&](const Item& it) {
        if (!it.wallpaper.empty()) { // eclipsed sees eclipse.conf change and redraws
            if (!config_set("wallpaper", it.wallpaper)) fprintf(stderr, "eclipse: couldn't write %s\n", Config::path().c_str());
            util::spawn("pkill -USR2 -x eclipsed");
            running = false;
            return;
        }
        if (it.command.empty()) return;
        if (!it.history_id.empty()) history.bump(it.history_id);
        util::spawn(it.command);
        running = false;
    };

    LayerSurface::Config cfg;
    cfg.layer    = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
    cfg.anchor   = 0; // centred
    cfg.width    = WIDTH;
    cfg.height   = INPUT_H + PAD + (power ? 5 : ROWS) * ROW_H + PAD;
    cfg.keyboard = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
    cfg.ns       = "eclipse-launcher";
    LayerSurface surf(client, cfg);
    const int    visible = power ? 5 : ROWS;

    surf.on_draw = [&](cairo_t* cr, int w, int h) {
        draw::fill_rounded(cr, 0, 0, w, h, 14, theme::hex(0x1e1e2e, 0.97));
        draw::rounded_rect(cr, 0.5, 0.5, w - 1, h - 1, 14);
        draw::color(cr, theme::lavender);
        cairo_set_line_width(cr, 1.5);
        cairo_stroke(cr);

        // input line
        const double icy = INPUT_H / 2.0 + 4;
        draw::text_vcenter(cr, 20, icy, mode == Mode::Power ? "\U000F0425" : mode == Mode::Wallpaper ? "\U000F02F9" : mode == Mode::Notifications ? "\U000F009A" : "", {theme::font_big, theme::lavender});
        if (query.empty()) {
            const char* placeholder = mode == Mode::Power ? "Power"
                                    : mode == Mode::Wallpaper ? "Pick a wallpaper"
                                    : mode == Mode::Notifications ? "Notifications (Enter copies one)"
                                    : "Search apps, or type ? to ask Claude";
            draw::text_vcenter(cr, 48, icy, placeholder, {theme::font_big, theme::overlay0});
        } else {
            int tw = draw::text_vcenter(cr, 48, icy, query, {theme::font_big, theme::text, w - 70});
            draw::fill_rounded(cr, 48 + tw + 2, icy - 9, 2, 18, 1, theme::lavender); // caret
        }
        cairo_rectangle(cr, 14, INPUT_H + 2, w - 28, 1);
        draw::color(cr, theme::surface0);
        cairo_fill(cr);

        if (results.empty()) {
            const char* msg = !query.empty() ? "Nothing matches."
                            : mode == Mode::Notifications ? "No notifications yet."
                            : mode == Mode::Wallpaper ? "No images found. Set wallpaper_dir in eclipse.conf."
                            : "Nothing matches.";
            draw::text(cr, 22, INPUT_H + PAD + 12, msg, {theme::font, theme::overlay0});
            return;
        }
        for (int i = 0; i < visible && scroll + i < (int)results.size(); i++) {
            const Item& it  = results[scroll + i];
            double      y   = INPUT_H + PAD + i * ROW_H;
            bool        sel = scroll + i == selected;
            if (sel) draw::fill_rounded(cr, 8, y + 2, w - 16, ROW_H - 4, 9, theme::surface0);
            double x = 22;
            if (it.icon) {
                draw::text_vcenter(cr, x, y + ROW_H / 2.0, it.icon, {theme::font_big, it.icon_color});
                x += 28;
            }
            int nw = draw::text_vcenter(cr, x, y + ROW_H / 2.0, it.title,
                                        {sel ? theme::font_bold : theme::font, sel ? theme::text : theme::subtext, 240});
            if (!it.subtitle.empty())
                draw::text_vcenter(cr, x + nw + 14, y + ROW_H / 2.0, it.subtitle,
                                   {theme::font, theme::overlay0, (int)(w - x - nw - 40)});
        }
    };

    auto move = [&](int d) {
        if (results.empty()) return;
        selected = std::clamp(selected + d, 0, (int)results.size() - 1);
        if (selected < scroll) scroll = selected;
        if (selected >= scroll + visible) scroll = selected - visible + 1;
        surf.request_redraw();
    };

    surf.on_key = [&](xkb_keysym_t sym, const std::string& utf8, bool ctrl) {
        switch (sym) {
            case XKB_KEY_Escape: running = false; return;
            case XKB_KEY_Return:
            case XKB_KEY_KP_Enter:
                if (!results.empty()) launch(results[selected]);
                return;
            case XKB_KEY_Up:
            case XKB_KEY_ISO_Left_Tab: move(-1); return;
            case XKB_KEY_Down:
            case XKB_KEY_Tab: move(1); return;
            case XKB_KEY_Page_Up: move(-visible); return;
            case XKB_KEY_Page_Down: move(visible); return;
            case XKB_KEY_BackSpace:
                if (ctrl) query.clear();
                else {
                    while (!query.empty() && (query.back() & 0xC0) == 0x80) query.pop_back(); // UTF-8 tail bytes
                    if (!query.empty()) query.pop_back();
                }
                break;
            default:
                if (ctrl && (sym == XKB_KEY_u || sym == XKB_KEY_U)) query.clear();
                else if (ctrl && (sym == XKB_KEY_n || sym == XKB_KEY_j)) { move(1); return; }
                else if (ctrl && (sym == XKB_KEY_p || sym == XKB_KEY_k)) { move(-1); return; }
                else if (!ctrl && !utf8.empty() && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f) query += utf8;
                else return;
        }
        refilter();
        surf.request_redraw();
    };
    surf.on_motion = [&](double, double y) {
        int row = (int)((y - INPUT_H - PAD) / ROW_H);
        if (y > INPUT_H + PAD && row >= 0 && row < visible && scroll + row < (int)results.size() && scroll + row != selected) {
            selected = scroll + row;
            surf.request_redraw();
        }
    };
    surf.on_click = [&](uint32_t button, double, double y) {
        int row = (int)((y - INPUT_H - PAD) / ROW_H);
        if (button == BTN_LEFT && y > INPUT_H + PAD && row >= 0 && scroll + row < (int)results.size())
            launch(results[scroll + row]);
    };
    surf.on_scroll         = [&](int dir, double, double) { move(dir); };
    surf.on_keyboard_leave = [&] { running = false; }; // clicked elsewhere
    surf.on_closed         = [&] { running = false; };

    while (running) {
        client.before_poll();
        pollfd fds[3] = {{client.fd(), POLLIN, 0}, {client.repeat_fd(), POLLIN, 0}, {sig_fd, POLLIN, 0}};
        if (poll(fds, 3, -1) < 0 && errno != EINTR) break;
        client.after_poll(fds[0].revents & POLLIN);
        if (fds[0].revents & (POLLERR | POLLHUP)) break;
        if (fds[1].revents & POLLIN) client.on_repeat_timer();
        if (fds[2].revents & POLLIN) running = false;
    }
    remove_pidfile();
    return 0;
}
