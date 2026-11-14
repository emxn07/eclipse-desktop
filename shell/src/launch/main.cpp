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
};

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

} // namespace

int main(int argc, char** argv) {
    bool power = argc > 1 && !strcmp(argv[1], "--power");
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        printf("eclipse-launch          open the app launcher (type ? to ask Claude)\n"
               "eclipse-launch --power  open the power menu\n"
               "Run it again while it's open to close it.\n");
        return 0;
    }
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
    std::vector<App>  apps = power ? std::vector<App>{} : load_apps();
    std::vector<Item> results;
    std::string       query;
    int               selected = 0, scroll = 0;
    bool              running  = true;

    auto refilter = [&] {
        results.clear();
        if (power) {
            for (auto& it : power_items())
                if (lower(it.title).find(lower(query)) != std::string::npos) results.push_back(it);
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
        draw::text_vcenter(cr, 20, icy, power ? "\U000F0425" : "", {theme::font_big, theme::lavender});
        if (query.empty()) {
            draw::text_vcenter(cr, 48, icy, power ? "Power" : "Search apps, or type ? to ask Claude",
                               {theme::font_big, theme::overlay0});
        } else {
            int tw = draw::text_vcenter(cr, 48, icy, query, {theme::font_big, theme::text, w - 70});
            draw::fill_rounded(cr, 48 + tw + 2, icy - 9, 2, 18, 1, theme::lavender); // caret
        }
        cairo_rectangle(cr, 14, INPUT_H + 2, w - 28, 1);
        draw::color(cr, theme::surface0);
        cairo_fill(cr);

        if (results.empty()) {
            draw::text(cr, 22, INPUT_H + PAD + 12, "Nothing matches.", {theme::font, theme::overlay0});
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
