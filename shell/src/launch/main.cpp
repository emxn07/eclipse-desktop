// eclipse-launch: the app launcher and every panel the bar opens.
// It only runs while something is open, so it costs nothing the rest of the time.
//
//   eclipse-launch                      app launcher (type ? to ask Claude)
//   eclipse-launch --audio --at 1500    a panel, dropped down under x = 1500 on the bar
//   eclipse-launch --help               every panel
//
// Opening the same panel again closes it; opening a different one swaps over.

#include <linux/input-event-codes.h>
#include <poll.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <future>

#include "client.hpp"
#include "config.hpp"
#include "draw.hpp"
#include "icons.hpp"
#include "panel.hpp"
#include "surface.hpp"
#include "util.hpp"

namespace {

constexpr int INPUT_H = 52, TITLE_H = 46, ROW_H = 40, HEAD_H = 28, PAD = 8;
constexpr int MAX_LIST_H = 9 * ROW_H;
constexpr int BAR_BOTTOM = 8 + 34 + 8; // bar margin + height + gap
constexpr int BAR_EDGE   = 8 + 34;     // where the bar ends; panels start below it so it stays clickable
constexpr int CAL_CELL_W = 42, CAL_CELL_H = 34;

std::string pidfile() { return util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-launch.pid"; }

// One panel at a time. Returns true if the same panel was open (so this call just closes it).
bool take_over(const std::string& flag) {
    std::ifstream in(pidfile());
    pid_t         pid = 0;
    std::string   open_flag;
    if (in >> pid) std::getline(in >> std::ws, open_flag);
    if (pid > 0 && pid != getpid()) {
        auto comm = util::read_file("/proc/" + std::to_string(pid) + "/comm");
        if (comm && util::trim(*comm) == "eclipse-launch" && kill(pid, SIGTERM) == 0) {
            if (open_flag == flag) return true;
            for (int i = 0; i < 50 && kill(pid, 0) == 0; i++) usleep(10000); // let it go first
        }
    }
    std::ofstream(pidfile(), std::ios::trunc) << getpid() << ' ' << flag << '\n';
    return false;
}

void remove_pidfile() {
    std::ifstream in(pidfile());
    pid_t         pid = 0;
    if (in >> pid && pid == getpid()) unlink(pidfile().c_str());
}

void usage() {
    printf("eclipse-launch [panel] [--at X] [--output NAME]\n\n"
           "Panels:\n"
           "  (none)           app launcher; type ? to ask Claude\n");
    for (auto& m : all_modes())
        if (*m.flag) printf("  %-16s %s\n", m.flag, m.title);
    printf("\n--at X         drop the panel down from the bar under this x position\n"
           "--output NAME  which monitor (as in `hyprctl monitors`)\n"
           "Run the same panel again to close it.\n");
}

// ECLIPSE_TIMING=1 eclipse-launch ... prints how long each startup step takes
void mark(const char* what) {
    static const bool on = getenv("ECLIPSE_TIMING");
    static timespec   t0;
    if (!on) return;
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (!t0.tv_sec) t0 = t;
    fprintf(stderr, "%6.1f ms  %s\n", (t.tv_sec - t0.tv_sec) * 1e3 + (t.tv_nsec - t0.tv_nsec) / 1e6, what);
}

int row_h(const Item& it) { return it.kind == Kind::Header ? HEAD_H : ROW_H; }

struct Layout {
    double x = 0, y = 0, w = 0, h = 0; // the panel, in surface coordinates
    double top_h = 0;                  // input line or title
    double list_y = 0;
};

} // namespace

int main(int argc, char** argv) {
    Mode        mode = Mode::Apps;
    std::string flag, out_name;
    int         at   = -1;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--help" || a == "-h") { usage(); return 0; }
        else if (a == "--at" && i + 1 < argc) at = std::atoi(argv[++i]);
        else if (a == "--output" && i + 1 < argc) out_name = argv[++i];
        else if (mode_from_flag(a, mode)) flag = a;
        else { fprintf(stderr, "eclipse-launch: unknown option %s\n\n", a.c_str()); usage(); return 1; }
    }
    mark("start");
    util::ensure_path();
    if (take_over(flag)) return 0;
    config().load();

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    int sig_fd = signalfd(-1, &mask, SFD_CLOEXEC);

    mark("config");
    // Build the rows (which runs system commands) while we connect and load fonts
    Panel p;
    p.mode = mode;
    auto rows_job = std::async(std::launch::async, [&p] { return build_items(p); });

    Client client;
    if (!client.connect()) { rows_job.wait(); remove_pidfile(); return 1; }
    mark("wayland connected");
    Output* output = nullptr;
    for (auto& o : client.outputs)
        if (o->name == out_name) output = o.get();

    { // load fonts now, in parallel with the row building, so the first frame is quick
        int w, h;
        draw::measure("Ag", {theme::font_big}, w, h);
        draw::measure("Ag", {theme::font_bold}, w, h);
        draw::measure("Ag", {theme::font}, w, h);
    }
    mark("fonts loaded");
    p.items   = rows_job.get();
    p.changed = false;
    std::vector<Item> rows;
    int               selected = 0, scroll = 0;
    Layout            L;

    auto first_selectable = [&](int from, int dir) {
        for (int i = from; i >= 0 && i < (int)rows.size(); i += dir)
            if (rows[i].selectable()) return i;
        return -1;
    };
    auto refresh = [&] {
        if (p.changed) {
            p.items   = build_items(p);
            p.changed = false;
        }
        rows = filter_items(p);
        if (selected >= (int)rows.size() || selected < 0 || !rows[selected].selectable()) {
            int s = first_selectable(std::min(selected, (int)rows.size() - 1), -1);
            selected = s >= 0 ? s : std::max(0, first_selectable(0, 1));
        }
        if (scroll > selected) scroll = 0;
    };
    Mode last_mode = p.mode;
    auto after_change = [&] { // a row may have switched panels or changed the list
        if (p.mode != last_mode) { selected = 0; scroll = 0; last_mode = p.mode; }
        refresh();
    };
    mark("panel object");
    refresh(); // rows were built in the background while we connected
    selected = std::max(0, first_selectable(0, 1));
    mark("rows built");

    LayerSurface::Config cfg;
    cfg.layer     = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
    cfg.anchor    = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    cfg.exclusive = -1; // the whole screen, so a click anywhere outside the panel closes it
    // Panels from the bar leave the bar uncovered, so clicking another widget switches straight to its panel
    cfg.margin_top = at >= 0 ? BAR_EDGE : 0;
    cfg.keyboard  = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
    cfg.ns        = "eclipse-launcher";
    cfg.output    = output;
    LayerSurface surf(client, cfg);
    int  dragging   = -1;    // slider being dragged
    long last_apply = 0;     // ms; dragging applies at most every 40 ms
    bool pending    = false; // a dragged value not applied yet

    // ---------------------------------------------------------------- layout
    auto has_input = [&] { return mode_info(p.mode).search || !p.pw_ssid.empty(); };
    auto list_height = [&] {
        if (p.mode == Mode::Calendar) return 30.0 + 6 * CAL_CELL_H + 34;
        if (rows.empty()) return (double)ROW_H;
        double h = 0;
        for (auto& r : rows) h += row_h(r);
        return std::min(h, (double)MAX_LIST_H);
    };
    auto layout = [&](int sw, int sh) {
        const auto& info = mode_info(p.mode);
        L.w     = info.width;
        L.top_h = has_input() ? INPUT_H : TITLE_H;
        L.h     = L.top_h + PAD + list_height() + PAD;
        if (at >= 0) {
            L.x = std::clamp((double)at - L.w / 2, 12.0, std::max(12.0, sw - L.w - 12));
            L.y = BAR_BOTTOM - BAR_EDGE; // the surface already starts below the bar
        } else {
            L.x = std::round((sw - L.w) / 2);
            L.y = std::max((double)BAR_BOTTOM, std::round(sh * 0.18));
        }
        L.list_y = L.y + L.top_h + PAD;
    };
    // keep the selected row on screen
    auto ensure_visible = [&] {
        if (selected < scroll) scroll = selected;
        for (;;) {
            double h = 0;
            for (int i = scroll; i <= selected && i < (int)rows.size(); i++) h += row_h(rows[i]);
            if (h <= MAX_LIST_H || scroll >= selected) break;
            scroll++;
        }
    };
    // which row is at surface y (or -1)
    auto row_at = [&](double y) {
        double ry = L.list_y;
        for (int i = scroll; i < (int)rows.size(); i++) {
            double h = row_h(rows[i]);
            if (ry + h > L.list_y + MAX_LIST_H + 0.5) break;
            if (y >= ry && y < ry + h) return i;
            ry += h;
        }
        return -1;
    };
    auto slider_track = [&](double& tx, double& tw) {
        tx = L.x + 150;
        tw = L.w - 150 - 64;
    };

    // ---------------------------------------------------------------- drawing
    auto draw_switch = [](cairo_t* cr, double x, double cy, bool on) {
        draw::fill_rounded(cr, x, cy - 10, 36, 20, 10, on ? theme::lavender : theme::surface1);
        cairo_arc(cr, on ? x + 26 : x + 10, cy, 7, 0, 2 * M_PI);
        draw::color(cr, on ? theme::crust : theme::overlay0);
        cairo_fill(cr);
    };

    auto draw_calendar = [&](cairo_t* cr) {
        time_t now = time(nullptr);
        tm     t;
        localtime_r(&now, &t);
        int today_d = t.tm_mday, today_m = t.tm_mon, today_y = t.tm_year;
        tm  first{};
        first.tm_year  = t.tm_year;
        first.tm_mon   = t.tm_mon + p.cal_offset;
        first.tm_mday  = 1;
        first.tm_isdst = -1;
        mktime(&first); // normalises month/year and fills in the weekday
        tm last = first;
        last.tm_mon += 1;
        last.tm_mday = 0;
        mktime(&last);
        int days = last.tm_mday, start = (first.tm_wday + 6) % 7; // Monday first

        double gx = L.x + (L.w - 7 * CAL_CELL_W) / 2, y = L.list_y;
        const char* wd[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
        for (int i = 0; i < 7; i++) {
            int tw, th;
            draw::measure(wd[i], {theme::font, theme::overlay0}, tw, th);
            draw::text_vcenter(cr, gx + i * CAL_CELL_W + (CAL_CELL_W - tw) / 2.0, y + 14, wd[i], {theme::font, i >= 5 ? theme::peach : theme::overlay0});
        }
        y += 30;
        for (int d = 1; d <= days; d++) {
            int    cell = start + d - 1, col = cell % 7, row = cell / 7;
            double cx = gx + col * CAL_CELL_W, cy = y + row * CAL_CELL_H;
            bool   is_today = d == today_d && first.tm_mon == today_m && first.tm_year == today_y;
            std::string s = std::to_string(d);
            int    tw, th;
            draw::measure(s, {is_today ? theme::font_bold : theme::font}, tw, th);
            if (is_today) draw::fill_rounded(cr, cx + 4, cy + 3, CAL_CELL_W - 8, CAL_CELL_H - 6, 8, theme::lavender);
            draw::text_vcenter(cr, cx + (CAL_CELL_W - tw) / 2.0, cy + CAL_CELL_H / 2.0, s,
                               {is_today ? theme::font_bold : theme::font, is_today ? theme::crust : col >= 5 ? theme::peach : theme::text});
        }
        char buf[64];
        strftime(buf, sizeof buf, "Today: %A %d %B", &t);
        draw::text_vcenter(cr, L.x + 18, L.list_y + 30 + 6 * CAL_CELL_H + 17, buf, {theme::font, theme::subtext});
    };

    // Only the panel changes between frames, so only it is redrawn and sent
    surf.damage_hint = [&](int sw, int sh, double& x, double& y, double& w, double& h) {
        layout(sw, sh);
        x = L.x - 4, y = L.y - 4, w = L.w + 8, h = L.h + 8;
        return true;
    };

    surf.on_draw = [&](cairo_t* cr, int sw, int sh) {
        static bool first = true;
        if (first) mark("first draw starts");
        layout(sw, sh);
        ensure_visible();
        if (at < 0) { // the launcher dims what's behind it a little
            draw::color(cr, theme::hex(0x11111b, 0.25));
            cairo_paint(cr);
        }
        draw::fill_rounded(cr, L.x, L.y, L.w, L.h, 14, theme::hex(0x1e1e2e, 0.97));
        draw::rounded_rect(cr, L.x + 0.5, L.y + 0.5, L.w - 1, L.h - 1, 14);
        draw::color(cr, at < 0 ? theme::lavender : theme::surface1);
        cairo_set_line_width(cr, at < 0 ? 1.5 : 1);
        cairo_stroke(cr);

        // top line: search box, or the panel's title
        const auto& info = mode_info(p.mode);
        const double icy = L.y + L.top_h / 2.0 + 2;
        if (has_input()) {
            draw::text_vcenter(cr, L.x + 20, icy, p.pw_ssid.empty() ? info.icon : icon::lock, {theme::font_big, theme::lavender});
            if (p.query.empty()) {
                std::string ph = !p.pw_ssid.empty() ? "Password for " + p.pw_ssid : info.title;
                draw::text_vcenter(cr, L.x + 48, icy, ph, {theme::font_big, theme::overlay0, (int)L.w - 70});
            } else {
                std::string shown = p.query;
                if (!p.pw_ssid.empty()) { // never draw the password itself
                    shown.clear();
                    for (unsigned char c : p.query)
                        if ((c & 0xC0) != 0x80) shown += "•";
                }
                int tw = draw::text_vcenter(cr, L.x + 48, icy, shown, {theme::font_big, theme::text, (int)L.w - 70});
                draw::fill_rounded(cr, L.x + 48 + tw + 2, icy - 9, 2, 18, 1, theme::lavender); // caret
            }
        } else {
            std::string title = info.title;
            if (p.mode == Mode::Calendar) {
                time_t now = time(nullptr);
                tm     m;
                localtime_r(&now, &m);
                m.tm_mday = 1;
                m.tm_mon += p.cal_offset;
                m.tm_isdst = -1;
                mktime(&m);
                char buf[64];
                strftime(buf, sizeof buf, "%B %Y", &m);
                title = buf;
                // month arrows on the right
                draw::text_vcenter(cr, L.x + L.w - 64, icy, icon::left, {theme::font_big, theme::subtext});
                draw::text_vcenter(cr, L.x + L.w - 34, icy, icon::right, {theme::font_big, theme::subtext});
            }
            draw::text_vcenter(cr, L.x + 18, icy, info.icon, {theme::font_big, theme::lavender});
            draw::text_vcenter(cr, L.x + 46, icy, title, {theme::font_bold, theme::text});
        }
        cairo_rectangle(cr, L.x + 14, L.y + L.top_h + 1, L.w - 28, 1);
        draw::color(cr, theme::surface0);
        cairo_fill(cr);

        if (p.mode == Mode::Calendar) { draw_calendar(cr); if (first) mark("first draw done"); first = false; return; }
        if (rows.empty()) {
            draw::text_vcenter(cr, L.x + 22, L.list_y + ROW_H / 2.0, p.query.empty() ? "Nothing here yet." : "Nothing matches.",
                               {theme::font, theme::overlay0});
            return;
        }

        cairo_save(cr);
        cairo_rectangle(cr, L.x, L.list_y, L.w, MAX_LIST_H);
        cairo_clip(cr);
        double y = L.list_y;
        for (int i = scroll; i < (int)rows.size() && y < L.list_y + MAX_LIST_H; i++) {
            const Item& it  = rows[i];
            const int   h   = row_h(it);
            const double cy = y + h / 2.0;
            if (it.kind == Kind::Header) {
                draw::text_vcenter(cr, L.x + 18, cy + 3, it.title, {theme::font_bold, theme::overlay0});
                y += h;
                continue;
            }
            bool sel = i == selected && it.selectable();
            if (sel) draw::fill_rounded(cr, L.x + 8, y + 2, L.w - 16, h - 4, 9, theme::surface0);
            double x = L.x + 20;
            if (it.icon) {
                draw::text_vcenter(cr, x, cy, it.icon, {theme::font_big, it.icon_color});
                x += 30;
            }
            if (it.kind == Kind::Slider) {
                draw::text_vcenter(cr, x, cy, it.title, {sel ? theme::font_bold : theme::font, theme::text, 100});
                double tx, tw;
                slider_track(tx, tw);
                double fill = tw * it.value / 100.0;
                draw::fill_rounded(cr, tx, cy - 3, tw, 6, 3, theme::surface1);
                draw::fill_rounded(cr, tx, cy - 3, std::max(6.0, fill), 6, 3, theme::lavender);
                cairo_arc(cr, tx + fill, cy, sel ? 8 : 7, 0, 2 * M_PI);
                draw::color(cr, theme::text);
                cairo_fill(cr);
                draw::text_vcenter(cr, tx + tw + 14, cy, std::to_string(it.value) + "%", {theme::font, theme::subtext});
                y += h;
                continue;
            }
            int right = it.kind == Kind::Toggle ? 60 : 16; // room for the switch
            int nw = draw::text_vcenter(cr, x, cy, it.title,
                                        {sel || it.kind == Kind::Info ? theme::font_bold : theme::font,
                                         sel || it.kind == Kind::Info ? theme::text : theme::subtext,
                                         std::min(280, (int)(L.x + L.w - right - x))});
            if (!it.subtitle.empty()) {
                int room = (int)(L.x + L.w - right - (x + nw + 12));
                if (room > 30) draw::text_vcenter(cr, x + nw + 12, cy, it.subtitle, {theme::font, theme::overlay0, room});
            }
            if (it.kind == Kind::Toggle) draw_switch(cr, L.x + L.w - 54, cy, it.on);
            y += h;
        }
        cairo_restore(cr);
        if (first) mark("first draw done");
        first = false;
    };

    // ---------------------------------------------------------------- actions
    auto activate = [&](int i) {
        if (i < 0 || i >= (int)rows.size()) return;
        Item it = rows[i]; // copy: the row list may be rebuilt underneath us
        if (it.kind == Kind::Toggle) {
            if (it.toggle) it.toggle(!it.on);
            p.rebuild();
        } else if (it.kind == Kind::Action) {
            if (it.run) {
                if (!it.run()) p.running = false;
            } else if (!it.command.empty()) {
                if (!it.history_id.empty()) p.history.bump(it.history_id);
                util::spawn(it.command);
                p.running = false;
            }
        }
        if (p.running) after_change();
        surf.request_redraw();
    };
    auto nudge = [&](int i, int delta) { // sliders
        if (i < 0 || i >= (int)rows.size() || rows[i].kind != Kind::Slider) return false;
        rows[i].value = std::clamp(rows[i].value + delta, 0, 100);
        if (rows[i].set) rows[i].set(rows[i].value);
        if (rows[i].done) rows[i].done();
        surf.request_redraw();
        return true;
    };
    auto move = [&](int d) {
        if (rows.empty()) return;
        int s = first_selectable(std::clamp(selected + d, 0, (int)rows.size() - 1), d > 0 ? 1 : -1);
        if (s < 0) s = first_selectable(std::clamp(selected + d, 0, (int)rows.size() - 1), d > 0 ? -1 : 1);
        if (s >= 0) selected = s;
        surf.request_redraw();
    };
    auto month = [&](int d) { p.cal_offset += d; surf.request_redraw(); };
    auto now_ms = [] {
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
    };
    auto value_at = [&](double x) {
        double tx, tw;
        slider_track(tx, tw);
        return (int)std::lround(std::clamp((x - tx) / tw, 0.0, 1.0) * 100);
    };
    auto apply_drag = [&](bool force) {
        if (dragging < 0 || dragging >= (int)rows.size()) return;
        long t = now_ms();
        if (force || t - last_apply >= 40) {
            if (rows[dragging].set) rows[dragging].set(rows[dragging].value);
            last_apply = t;
            pending    = false;
        } else {
            pending = true;
        }
    };

    surf.on_key = [&](xkb_keysym_t sym, const std::string& utf8, bool ctrl) {
        const bool typing = has_input();
        switch (sym) {
            case XKB_KEY_Escape:
                if (!p.pw_ssid.empty()) { p.pw_ssid.clear(); p.query.clear(); break; }
                p.running = false;
                return;
            case XKB_KEY_Return:
            case XKB_KEY_KP_Enter: activate(selected); return;
            case XKB_KEY_Up:
            case XKB_KEY_ISO_Left_Tab: move(-1); return;
            case XKB_KEY_Down:
            case XKB_KEY_Tab: move(1); return;
            case XKB_KEY_Page_Up: move(-8); return;
            case XKB_KEY_Page_Down: move(8); return;
            case XKB_KEY_Left:
            case XKB_KEY_Right: {
                int d = sym == XKB_KEY_Left ? -1 : 1;
                if (p.mode == Mode::Calendar) month(d);
                else nudge(selected, 5 * d);
                return;
            }
            case XKB_KEY_Home:
                if (p.mode == Mode::Calendar) { p.cal_offset = 0; surf.request_redraw(); }
                return;
            case XKB_KEY_Delete:
                if (selected < (int)rows.size() && rows[selected].remove) { rows[selected].remove(); after_change(); surf.request_redraw(); }
                return;
            case XKB_KEY_space:
                if (!typing) { activate(selected); return; }
                p.query += " ";
                break;
            case XKB_KEY_BackSpace:
                if (!typing) return;
                if (ctrl) p.query.clear();
                else {
                    while (!p.query.empty() && (p.query.back() & 0xC0) == 0x80) p.query.pop_back(); // UTF-8 tail bytes
                    if (!p.query.empty()) p.query.pop_back();
                }
                break;
            default:
                if (ctrl && (sym == XKB_KEY_n || sym == XKB_KEY_j)) { move(1); return; }
                if (ctrl && (sym == XKB_KEY_p || sym == XKB_KEY_k)) { move(-1); return; }
                if (ctrl && (sym == XKB_KEY_u || sym == XKB_KEY_U) && typing) { p.query.clear(); break; }
                if (typing && !ctrl && !utf8.empty() && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f) { p.query += utf8; break; }
                return;
        }
        selected = 0;
        scroll   = 0;
        refresh();
        surf.request_redraw();
    };

    surf.on_motion = [&](double x, double y) {
        if (dragging >= 0) { // follow the pointer along the slider
            int v = value_at(x);
            if (v != rows[dragging].value) {
                rows[dragging].value = v;
                apply_drag(false);
                surf.request_redraw();
            }
            return;
        }
        if (x < L.x || x >= L.x + L.w) return;
        int i = row_at(y);
        if (i >= 0 && rows[i].selectable() && i != selected) {
            selected = i;
            surf.request_redraw();
        }
    };
    surf.on_click = [&](uint32_t button, double x, double y) {
        if (x < L.x || x >= L.x + L.w || y < L.y || y >= L.y + L.h) { p.running = false; return; } // clicked outside
        if (button != BTN_LEFT) return;
        if (p.mode == Mode::Calendar) {
            if (y < L.y + L.top_h) {
                if (x >= L.x + L.w - 70 && x < L.x + L.w - 42) month(-1);
                else if (x >= L.x + L.w - 42) month(1);
                else { p.cal_offset = 0; surf.request_redraw(); }
            }
            return;
        }
        int i = row_at(y);
        if (i < 0 || !rows[i].selectable()) return;
        selected = i;
        if (rows[i].kind == Kind::Slider) { // click anywhere on the row and drag
            dragging       = i;
            rows[i].value  = value_at(x);
            apply_drag(true);
            surf.request_redraw();
            return;
        }
        activate(i);
    };
    surf.on_release = [&](uint32_t, double, double) {
        if (dragging < 0) return;
        if (pending) apply_drag(true); // make sure the final position sticks
        if (dragging < (int)rows.size() && rows[dragging].done) rows[dragging].done();
        dragging = -1;
    };
    surf.on_scroll = [&](int dir, double x, double y) {
        if (x < L.x || x >= L.x + L.w || y < L.y || y >= L.y + L.h) return;
        if (p.mode == Mode::Calendar) { month(dir); return; }
        int i = row_at(y);
        if (i >= 0 && rows[i].kind == Kind::Slider) { nudge(i, dir > 0 ? -5 : 5); return; }
        // the wheel scrolls the list
        int last = (int)rows.size() - 1;
        scroll   = std::clamp(scroll + dir, 0, std::max(0, last));
        double h = 0;
        for (int k = scroll; k <= last; k++) h += row_h(rows[k]);
        while (scroll > 0 && h < MAX_LIST_H) h += row_h(rows[--scroll]); // don't scroll past the end
        if (selected < scroll) selected = std::max(0, first_selectable(scroll, 1));
        surf.request_redraw();
    };
    surf.on_keyboard_leave = [&] { p.running = false; };
    surf.on_closed         = [&] { p.running = false; };

    while (p.running) {
        client.before_poll();
        pollfd fds[3] = {{client.fd(), POLLIN, 0}, {client.repeat_fd(), POLLIN, 0}, {sig_fd, POLLIN, 0}};
        if (poll(fds, 3, -1) < 0 && errno != EINTR) break;
        client.after_poll(fds[0].revents & POLLIN);
        if (fds[0].revents & (POLLERR | POLLHUP)) break;
        if (fds[1].revents & POLLIN) client.on_repeat_timer();
        if (fds[2].revents & POLLIN) p.running = false;
    }
    remove_pidfile();
    return 0;
}
