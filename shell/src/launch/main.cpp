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
#include <set>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <future>
#include <map>
#include <sys/stat.h>
#include <filesystem>
#include <vector>

#include "client.hpp"
#include "calendar.hpp"
#include "config.hpp"
#include "draw.hpp"
#include "faces.hpp"
#include "icons.hpp"
#include "icontheme.hpp"
#include "image.hpp"
#include "panel.hpp"
#include "surface.hpp"
#include "util.hpp"
#include "weather.hpp"

namespace {

constexpr int INPUT_H = 52, TITLE_H = 46, ROW_H = 40, HEAD_H = 28, PAD = 8, LINE_H = 22;
constexpr int MAX_LIST_H = 9 * ROW_H;
constexpr int CAL_CELL_W = 42, CAL_CELL_H = 34;
constexpr int APP_ICON   = 26;         // app icons in the launcher, logical px
constexpr int EDGE       = 8;          // room round the panel inside its surface, for its shadow. No more: a panel
                                       // under the bar stops 8 px short of it, and its surface must not cover the bar
// The wallpaper picker's grid of thumbnails
constexpr int G_COLS = 3, G_PAD = 12, G_GAP = 8, G_THUMB_H = 88, G_LABEL_H = 22, G_CELL_H = G_THUMB_H + G_LABEL_H + G_GAP;
constexpr int G_ROWS = MAX_LIST_H / G_CELL_H; // rows on screen at once

std::string pidfile() { return util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-launch.pid"; }

// One panel at a time. Returns true if the same panel was open (so this call just closes it).
bool take_over(const std::string& flag, bool back = false) {
    std::ifstream in(pidfile());
    pid_t         pid = 0;
    std::string   open_flag;
    if (in >> pid) std::getline(in >> std::ws, open_flag);
    if (pid > 0 && pid != getpid()) {
        auto comm = util::read_file("/proc/" + std::to_string(pid) + "/comm");
        // The window switcher is already up and Alt + Tab came again: tell it to move on
        if (comm && util::trim(*comm) == "eclipse-launch" && flag == "--windows" && open_flag == flag) {
            kill(pid, back ? SIGUSR2 : SIGUSR1);
            return true;
        }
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
    printf("\n--standby      load fonts, then wait for arguments on stdin (eclipsed keeps one ready)\n"
           "--at X         drop the panel down from the bar under this x position\n"
           "--output NAME  which monitor (as in `hyprctl monitors`)\n"
           "--prompt TEXT  with --dmenu: what the empty search box says\n"
           "\n--dmenu reads choices from stdin, one per line, and prints the one picked (or what was\n"
           "typed, if nothing matches) on stdout; Escape prints nothing and exits with status 1:\n"
           "  printf 'yes\\nno\\n' | eclipse-launch --dmenu --prompt 'Sure?'\n"
           "In the app search, start with : for emoji (:fire).\n"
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

constexpr int COVER = 72, COVER_H = COVER + 16;
constexpr int PLAYER_H = 200, DISC_R = 72; // the media panel's music card
constexpr int TILE_H = 80, TILE_SMALL_H = 64, TILE_GAP = 8; // control-centre tiles
// The tallest a panel's list gets before it scrolls: the control centre shows all of itself
// The wallpaper picker as a carousel of slanted cards, colour chips above (eclipse.conf: wallpaper_picker)
constexpr int CAR_W = 1100, CAR_CHIPS = 48, CAR_CARD_W = 440, CAR_CARD_H = 280, CAR_SKEW = 30, CAR_CAPTION = 44;
constexpr int CAR_H = CAR_CHIPS + CAR_CARD_H + 16 + CAR_CAPTION;
bool carousel_mode(Mode m) { return m == Mode::Wallpaper && wallpaper_carousel(); }
// The dashboard (after Serpantinum's): drawn at this size, made smaller to fit a small screen
constexpr int DASH_W = 1360, DASH_H = 510;
double        g_dash_k = 1.0;
// Settings as a window (after Serpantinum's): a sidebar of its pages, the page's rows as cards.
// Smaller on a small screen; on a very small one, no sidebar (the plain list)
int g_set_w = 1000, g_set_h = 640;
int set_side() { return g_set_w >= 640 ? 230 : 0; }
// Wi-Fi and Bluetooth as Serpantinum's network popup (network/NetworkPopup.qml): the adapter a
// core in the middle, the networks or devices cards round it. Only on a screen with room for it
constexpr int NET_W = 760, NET_H = 540;
bool          g_net_orbit = false;
bool net_mode(Mode m) { return m == Mode::Wifi || m == Mode::Bluetooth; }
int  panel_w(Mode m) {
    if (m == Mode::Settings) return g_set_w;
    if (net_mode(m) && g_net_orbit) return NET_W;
    return m == Mode::Dashboard ? (int)std::round(DASH_W * g_dash_k) : carousel_mode(m) ? CAR_W : mode_info(m).width;
}
int list_max(Mode m) {
    if (m == Mode::Settings) return g_set_h - INPUT_H - 2 * PAD;
    if (m == Mode::DeskMenu) return 48 + 6 * ROW_H; // its icons, and up to six rows
    if (net_mode(m) && g_net_orbit) return NET_H - INPUT_H - 2 * PAD;
    if (m == Mode::Dashboard) return (int)std::round(DASH_H * g_dash_k) - 2 * PAD;
    if (m == Mode::Audio || m == Mode::Brightness || m == Mode::Battery || m == Mode::System || m == Mode::Weather) return 640; // (their dials and hero cards)
    return m == Mode::Control ? 17 * ROW_H : carousel_mode(m) ? CAR_H : MAX_LIST_H;
}
int surf_h(Mode m) { return (m == Mode::Dashboard || m == Mode::DeskMenu ? 0 : INPUT_H) + PAD + list_max(m) + PAD + 2 * EDGE; } // (no top line)
int row_h(const Item& it) {
    if (it.kind == Kind::Hero) return faces::hero_h(it);
    if (it.kind == Kind::Slider && it.dial) return faces::DIAL_H;
    if (it.line) return LINE_H;
    return it.kind == Kind::Header ? HEAD_H : it.kind == Kind::Cover ? COVER_H : it.kind == Kind::Player ? PLAYER_H : ROW_H;
}
double mono_s() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
// how far through a Player's track now (0..1), its time moving on while it plays
double player_frac(const Item& it) {
    if (it.len_us <= 0 || it.pos_us < 0) return 0;
    const double us = it.pos_us + (it.playing ? (mono_s() - it.at) * 1e6 : 0);
    return std::clamp(us / it.len_us, 0.0, 1.0);
}
std::string mmss(double us) {
    const long s = std::max(0L, (long)(us / 1e6));
    char       b[32];
    snprintf(b, sizeof b, "%ld:%02ld", s / 60, s % 60);
    return b;
}

// Thumbnails of pictures, made once and kept in ~/.cache/eclipse/thumbs (a decoded 4K photo
// is ~30 MB and ~40 ms; its thumbnail, read back, ~40 KB and well under a millisecond).
class Thumbs {
  public:
    Thumbs(int w, int h) : m_w(w), m_h(h) {
        m_dir = util::env_or("XDG_CACHE_HOME", util::home() + "/.cache") + "/eclipse/thumbs";
        std::error_code ec;
        std::filesystem::create_directories(m_dir, ec);
    }
    ~Thumbs() {
        for (auto& [p, s] : m_done)
            if (s) cairo_surface_destroy(s);
    }
    // The thumbnail if it is ready (from memory or disk); otherwise nullptr, and it is made later
    cairo_surface_t* get(const std::string& path) {
        if (auto it = m_done.find(path); it != m_done.end()) return it->second;
        const std::string file = cache_file(path);
        cairo_surface_t*  s    = cairo_image_surface_create_from_png(file.c_str());
        if (cairo_surface_status(s) == CAIRO_STATUS_SUCCESS) return m_done[path] = s;
        cairo_surface_destroy(s);
        if (std::find(m_todo.begin(), m_todo.end(), path) == m_todo.end()) m_todo.push_back(path);
        return nullptr;
    }
    bool pending() const { return !m_todo.empty(); }
    void make_one() { // the slow part: decode, scale, save
        if (m_todo.empty()) return;
        const std::string path = m_todo.front();
        m_todo.erase(m_todo.begin());
        cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_RGB24, m_w, m_h);
        if (cairo_surface_t* img = image::load(path, m_w, m_h)) {
            cairo_t* cr = cairo_create(out);
            image::paint_cover(cr, img, m_w, m_h);
            cairo_destroy(cr);
            cairo_surface_destroy(img);
            cairo_surface_write_to_png(out, cache_file(path).c_str());
        } else {
            cairo_t* cr = cairo_create(out); // unreadable: a plain tile, so we don't try again
            draw::color(cr, theme::surface0);
            cairo_paint(cr);
            cairo_destroy(cr);
        }
        m_done[path] = out;
    }

  private:
    std::string cache_file(const std::string& path) const {
        struct stat st {};
        stat(path.c_str(), &st);
        uint64_t h = 1469598103934665603ull; // a changed picture gets a new name, so it is made again
        for (unsigned char c : path) h = (h ^ c) * 1099511628211ull;
        char name[96];
        snprintf(name, sizeof name, "/%016llx-%lld-%dx%d.png", (unsigned long long)h, (long long)st.st_mtime, m_w, m_h);
        return m_dir + name;
    }
    int                                     m_w, m_h;
    std::string                             m_dir;
    std::map<std::string, cairo_surface_t*> m_done;
    std::vector<std::string>                m_todo;
};

// ECLIPSE_DRAWLOG=file: after each frame, the file lists what that frame drew, a line each (the
// rows' titles, tiles, cards, sidebar pages, the dashboard's parts). For the tests: they check
// things are on screen, not just in the list (2026-11-28: the control centre's tiles were there
// to the keyboard but not drawn). Unset, it costs a branch.
const char*              g_drawlog = getenv("ECLIPSE_DRAWLOG");
std::vector<std::string> g_drawn;
void drew(const std::string& s) {
    if (g_drawlog) g_drawn.push_back(s);
}

// a place on the panel that answers a click (the dashboard's arrows, the Settings sidebar, the network popup)
struct DashHit {
    double x = 0, y = 0, w = 0, h = 0;
    bool   in(double px, double py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};
struct Layout {
    double x = 0, y = 0, w = 0, h = 0; // the panel, in surface coordinates
    double top_h = 0;                  // input line or title
    double list_y = 0;
};

} // namespace

// Standby (`eclipse-launch --standby`, started by eclipsed). Loading fonts is by far the
// slowest part of opening a launcher: about 35 ms for fontconfig to read its caches, in a
// process that then draws its first frame in 6. So eclipsed keeps one launcher waiting with
// that already done, and a tap of SUPER only has to hand it the request. It shows, does
// its job and exits like any other; eclipsed then starts the next one. Nothing is drawn
// and no buffers exist while it waits.
//
// Waits for one line on stdin: the arguments, separated by tabs. False if eclipsed went away.
bool wait_for_request(Client& client, std::vector<std::string>& args) {
    std::string line;
    for (;;) {
        client.before_poll();
        pollfd fds[2] = {{client.fd(), POLLIN, 0}, {STDIN_FILENO, POLLIN, 0}};
        if (poll(fds, 2, -1) < 0 && errno != EINTR) return false;
        client.after_poll(fds[0].revents & POLLIN);
        if (fds[0].revents & (POLLERR | POLLHUP)) return false;
        if (!(fds[1].revents & (POLLIN | POLLHUP))) continue;
        char    buf[512];
        ssize_t n = read(STDIN_FILENO, buf, sizeof buf);
        if (n <= 0) return false;
        line.append(buf, (size_t)n);
        auto nl = line.find('\n');
        if (nl == std::string::npos) continue;
        line.resize(nl);
        args.clear();
        for (size_t a = 0; a <= line.size();) {
            size_t b = line.find('\t', a);
            if (b == std::string::npos) b = line.size();
            if (b > a) args.push_back(line.substr(a, b - a));
            a = b + 1;
        }
        return true;
    }
}

void warm_fonts() {
    int w, h;
    draw::measure("Ag", {theme::font_big}, w, h);
    draw::measure("Ag", {theme::font_bold}, w, h);
    draw::measure("Ag", {theme::font}, w, h);
}

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    Client client;
    bool   connected = false;
    std::vector<App> warm_apps;
    std::string      warm_stamp;
    if (!args.empty() && args[0] == "--standby") {
        util::ensure_path();
        config().load();
        if (!client.connect()) return 1;
        connected = true;
        warm_fonts();
        warm_apps  = launcher_apps(); // reading a couple of hundred .desktop files takes ~10 ms; do it now
        warm_stamp = apps_stamp();
        if (!wait_for_request(client, args)) return 0;
        if (apps_stamp() != warm_stamp) warm_apps.clear(); // something was installed or removed meanwhile
    }

    Mode        mode = Mode::Apps;
    std::string flag, out_name, menu_service, menu_path, prompt, widget, edge_side; // edge_side: --edge left|right
    std::string hover_corner; // --hover top-left|...: opened by a hot corner, so it goes when the pointer moves away
    int         at   = -1, at_y = -1; // --at: under that x (a bar widget); with --at-y: at that point (the desktop menu)
    bool        back = false; // the window switcher, opened with Shift: start from the far end
    for (size_t i = 0; i < args.size(); i++) {
        const std::string& a = args[i];
        if (a == "--help" || a == "-h") { usage(); return 0; }
        else if (a == "--at" && i + 1 < args.size()) at = std::atoi(args[++i].c_str());
        else if (a == "--at-y" && i + 1 < args.size()) at_y = std::atoi(args[++i].c_str());
        else if (a == "--widget" && i + 1 < args.size()) widget = args[++i];
        else if (a == "--edge" && i + 1 < args.size()) edge_side = args[++i];
        else if (a == "--hover" && i + 1 < args.size()) hover_corner = args[++i];
        else if (a == "--output" && i + 1 < args.size()) out_name = args[++i];
        else if (a == "--back") back = true;
        else if (a == "--service" && i + 1 < args.size()) menu_service = args[++i];
        else if (a == "--menu" && i + 1 < args.size()) menu_path = args[++i];
        else if (a == "--prompt" && i + 1 < args.size()) prompt = args[++i];
        else if (mode_from_flag(a, mode)) flag = a;
        else { fprintf(stderr, "eclipse-launch: unknown option %s\n\n", a.c_str()); usage(); return 1; }
    }
    mark("start");
    util::ensure_path();
    if (take_over(flag, back)) return 0;
    config().load();

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGUSR1); // the window switcher: next
    sigaddset(&mask, SIGUSR2); // and previous
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    int sig_fd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);

    mark("config");
    // Build the rows (which runs system commands) while we connect and load fonts
    Panel p;
    p.mode   = mode;
    p.widget = widget;
    if (mode == Mode::Dmenu) { // the choices come on stdin, the answer goes to stdout
        for (std::string line; std::getline(std::cin, line);)
            if (!util::trim(line).empty()) p.dmenu_lines.push_back(line);
        p.dmenu_prompt = prompt;
    }
    p.apps = std::move(warm_apps);
    p.menu_service = menu_service, p.menu_path = menu_path;
    p.output       = out_name;
    auto rows_job = std::async(std::launch::async, [&p] { return build_items(p); });

    if (!connected && !client.connect()) { rows_job.wait(); remove_pidfile(); return 1; }
    mark("wayland connected");
    Output* output = nullptr;
    for (auto& o : client.outputs)
        if (o->name == out_name) output = o.get();

    // Two surfaces. Behind: a full-screen backdrop, so a click anywhere outside closes us
    // (and, for the launcher, the desktop dims a little). It is one flat colour, which costs
    // no pixel buffer at all. In front: the panel itself, only as big as a panel ever gets,
    // so each frame is about a megabyte to draw and hand over instead of the whole screen.
    //
    // Both are requested before anything slow: the compositor's replies are then already
    // waiting by the time the fonts are loaded and the rows are built.
    const auto bar        = bar_geometry();
    const int  BAR_EDGE   = bar.top_room() + bar.bottom_room(); // where a top or bottom bar ends; panels stop short of it so it stays clickable
    const int  BAR_BOTTOM = BAR_EDGE + 8;    // and leave this gap
    const bool from_below = at >= 0 && at_y < 0 && bar.bottom; // a panel rising from a bar at the bottom
    // from a side bar (bar_position = left / right): --at is how far down its widget is, and the
    // panel opens beside the bar, level with it
    const bool beside     = bar.vertical && at >= 0 && at_y < 0 && hover_corner.empty();
    LayerSurface::Config bcfg;
    bcfg.layer  = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
    bcfg.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                  ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    bcfg.exclusive  = -1;
    // Panels from the bar leave the bar uncovered, so clicking another widget switches straight to its panel
    bcfg.margin_top    = at >= 0 && !bar.bottom ? BAR_EDGE : 0;
    bcfg.margin_bottom = from_below ? BAR_EDGE : 0;
    (bar.right ? bcfg.margin_right : bcfg.margin_left) = beside ? bar.outer() : 0;
    bcfg.ns         = "eclipse-launcher-backdrop";
    bcfg.output     = output;
    bcfg.solid      = true;
    // a panel against a screen edge (the side drawer, or a hot edge's: --edge): slid in along it,
    // gone as soon as the pointer leaves it, the screen not dimmed behind it
    const bool edge_panel = mode == Mode::Side || edge_side == "left" || edge_side == "right";
    if (at < 0 && !edge_panel) bcfg.solid_rgba[0] = 0x11 / 255.0, bcfg.solid_rgba[1] = 0x11 / 255.0, bcfg.solid_rgba[2] = 0x1b / 255.0, bcfg.solid_rgba[3] = 0.25;
    LayerSurface backdrop(client, bcfg);

    LayerSurface::Config cfg;
    cfg.layer    = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
    cfg.anchor   = at >= 0 ? (from_below ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT
                          : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    cfg.width    = panel_w(mode) + 2 * EDGE;
    cfg.height   = surf_h(mode);
    cfg.exclusive = -1;
    (from_below ? cfg.margin_bottom : cfg.margin_top) = BAR_BOTTOM - EDGE; // corrected as soon as the backdrop tells us how big the screen is
    cfg.keyboard = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
    cfg.ns       = "eclipse-launcher";
    const bool side_right = mode == Mode::Side ? config().side_drawer == "right" : edge_side == "right";
    bool       edge_entered = false; // the pointer has been on the edge panel (from then on, leaving it closes it)
    if (edge_panel) { // against its screen edge, under the bar (Hyprland slides it in)
        cfg.ns         = "eclipse-side";
        cfg.anchor     = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | (side_right ? ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT : ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
        cfg.margin_top = BAR_BOTTOM - EDGE, cfg.margin_bottom = 0;
    }
    if (edge_panel && side_right == bar.right) (side_right ? cfg.margin_right : cfg.margin_left) = bar.left_room() + bar.right_room(); // clear of a side bar there
    if (beside) cfg.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | (bar.right ? ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT : ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
    const uint32_t hang_anchor = cfg.anchor; // under the widget that opened it
    auto centred_mode = [](Mode m) { return m == Mode::Dashboard || m == Mode::Settings; };
    if (centred_mode(mode)) // centred, whichever widget opened it
        cfg.anchor = from_below ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    uint32_t anchor_now = cfg.anchor;
    cfg.output   = output;
    cfg.paced    = true; // the music card's animation: one frame per screen refresh, none while covered
    LayerSurface surf(client, cfg);
    bool anim_only = false; // the next frame is only the music card moving: repaint just that
    auto full_redraw = [&] { anim_only = false; surf.request_redraw(); };
    // Where the panel goes: under the widget that opened it (kept on screen), or centred a
    // little above the middle. Needs the screen's size, which the backdrop's surface is given.
    int screen_w = 0, screen_h = 0;
    int back_w = 0, back_h = 0; // the backdrop's own size (the screen less the bar's room): where a hot corner is
    auto place = [&](Mode m) {
        if (screen_w <= 0) return;
        if (edge_panel) { // a fifth of the way down, against the edge
            const int top = std::max(BAR_BOTTOM, (int)std::round(screen_h * 0.2)) - EDGE;
            const int side = side_right == bar.right ? bar.left_room() + bar.right_room() : 0;
            surf.set_margins(top, side_right ? side : 0, 0, side_right ? 0 : side); // (anchored to its edge already)
            return;
        }
        // (a panel can turn into another: Settings opened from the control centre, the wallpaper picker from Settings)
        const uint32_t want = centred_mode(m) ? (uint32_t)(from_below ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) : hang_anchor;
        if (want != anchor_now) { surf.set_anchor(want); anchor_now = want; }
        if (m == Mode::Dashboard) {
            if (from_below) surf.set_margins(0, 0, BAR_BOTTOM - EDGE + 6, 0);
            else surf.set_margins(BAR_BOTTOM - EDGE + 6, 0, 0, 0);
            return;
        }
        if (m == Mode::DeskMenu && at_y >= 0) { // at the pointer, kept on the screen
            const int x = std::clamp(at, 8, std::max(8, screen_w - panel_w(m) - 8));
            const int y = std::clamp(at_y, 8, std::max(8, screen_h - (surf_h(m) - 2 * EDGE) - 8)); // (the surface is the panel's tallest)
            surf.set_margins(y - EDGE, 0, 0, x - EDGE);
            return;
        }
        if (m == Mode::Settings) { // the middle of the screen (below the bar)
            const int top = std::max(BAR_BOTTOM + 8, (screen_h - g_set_h) / 2) - EDGE;
            if (from_below) surf.set_margins(0, 0, std::max(BAR_BOTTOM + 8, (screen_h - g_set_h) / 2) - EDGE, 0);
            else surf.set_margins(top, 0, 0, 0);
            return;
        }
        const int w = panel_w(m);
        if (beside && !carousel_mode(m)) { // level with the widget, as far down as the panel's room allows
            const int room = surf_h(m) - 2 * EDGE, y = std::clamp(at - 40, 12, std::max(12, screen_h - room - 12));
            const int x = bar.outer() + 8 - EDGE; // (measured from the screen's edge)
            if (bar.right) surf.set_margins(y - EDGE, x, 0, 0);
            else surf.set_margins(y - EDGE, 0, 0, x);
            return;
        }
        if (at >= 0 && !carousel_mode(m)) { // (the carousel is too wide to hang under a widget: it is centred)
            const int x = std::clamp(at - w / 2, 12, std::max(12, screen_w - w - 12));
            if (from_below) surf.set_margins(0, 0, BAR_BOTTOM - EDGE, x - EDGE);
            else surf.set_margins(BAR_BOTTOM - EDGE, 0, 0, x - EDGE);
        } else {
            surf.set_margins(std::max(bar.bottom ? 8 : BAR_BOTTOM, (int)std::round(screen_h * 0.18)) - EDGE, 0, 0, 0);
        }
    };
    backdrop.on_resize = [&](int w, int h) {
        back_w = w, back_h = h;
        screen_w = w + bcfg.margin_left + bcfg.margin_right, screen_h = h + bcfg.margin_top + bcfg.margin_bottom;
        if (const bool orbit = screen_w >= 820 && screen_h >= 660; orbit != g_net_orbit) { // room for the network popup?
            g_net_orbit = orbit;
            if (net_mode(p.mode)) surf.set_size(panel_w(p.mode) + 2 * EDGE, surf_h(p.mode));
        }
        { // Settings: as big as the screen allows
            const int sw2 = std::clamp(screen_w - 24, 360, 1000), sh2 = std::clamp(screen_h - BAR_BOTTOM - 40, 300, 640);
            if (sw2 != g_set_w || sh2 != g_set_h) {
                g_set_w = sw2, g_set_h = sh2;
                if (p.mode == Mode::Settings) surf.set_size(panel_w(p.mode) + 2 * EDGE, surf_h(p.mode));
            }
        }
        if (p.mode == Mode::Dashboard) { // too big for this screen: drawn smaller
            const double k = std::clamp(std::min((screen_w - 24.0) / DASH_W, (screen_h - BAR_BOTTOM - 24.0) / DASH_H), 0.3, 1.0);
            if (std::abs(k - g_dash_k) > 0.001) {
                g_dash_k = k;
                surf.set_size(panel_w(p.mode) + 2 * EDGE, surf_h(p.mode));
            }
        }
        place(p.mode);
    };
    wl_display_flush(client.display);
    mark("surface requested");

    // App icons at the size this screen needs; found once, then kept in ~/.cache/eclipse/icons
    int icon_scale = output ? output->scale : 1;
    for (auto& o : client.outputs) icon_scale = std::max(icon_scale, o->scale);
    Icons icons(APP_ICON * std::max(1, icon_scale));

    warm_fonts(); // in parallel with the row building, so the first frame is quick (free in a standby)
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
    // Control-centre tiles sit three to a line: tcol[i] is a tile's column (-1: not a tile). Only
    // the first tile of a line takes height in the list, so the row-by-row code still adds up.
    std::vector<int> tcol;
    // Settings as a window: its pages (headers marked `page`) in the sidebar, one shown at a time.
    // Not while searching or typing a value (then the rows are a plain list).
    auto paged = [&] { return p.mode == Mode::Settings && set_side() > 0 && !p.ask.active() && p.query.empty(); };
    auto page_of = [&](int i) { // the page row at or before row i (or -1)
        for (int k = std::min(i, (int)rows.size() - 1); k >= 0; k--)
            if (rows[k].page) return k;
        return -1;
    };
    auto rh = [&](int i) {
        if (rows[i].page && paged()) return 0; // its name is the window's title line instead
        if (p.mode == Mode::Settings && set_side() > 0 && rows[i].kind != Kind::Header) return 58; // a card: the title over what it does
        if (rows[i].notecard) return rows[i].subtitle.empty() ? 66 : 84; // a notification card
        if (rows[i].kind != Kind::Tile) return row_h(rows[i]);
        return tcol[i] == 0 ? (rows[i].compact ? 48 : rows[i].subtitle.empty() ? TILE_SMALL_H : TILE_H) : 0;
    };
    auto refresh = [&] {
        if (p.changed) {
            p.items   = build_items(p);
            p.changed = false;
        }
        rows = filter_items(p);
        tcol.assign(rows.size(), -1);
        for (int i = 0, c = 0; i < (int)rows.size(); i++) {
            if (rows[i].kind != Kind::Tile) { c = 0; continue; }
            if (i > 0 && rows[i - 1].kind == Kind::Tile && rows[i - 1].tile_cols != rows[i].tile_cols) c = 0; // a new set
            tcol[i] = c, c = (c + 1) % std::max(1, rows[i].tile_cols);
        }
        if (selected >= (int)rows.size() || selected < 0 || !rows[selected].selectable()) {
            int s = first_selectable(std::min(selected, (int)rows.size() - 1), -1);
            selected = s >= 0 ? s : std::max(0, first_selectable(0, 1));
        }
        if (scroll > selected) scroll = 0;
    };
    Mode last_mode = p.mode;
    size_t last_depth = 0;
    int ask_selected = -1, ask_scroll = 0; // where the list was when typing a value began
    auto after_change = [&] { // a row may have switched panels or changed the list
        if (p.ask.active() && ask_selected < 0) {
            ask_selected = selected, ask_scroll = scroll;
            selected = 0, scroll = 0;
        } else if (!p.ask.active() && ask_selected >= 0) {
            selected = ask_selected, scroll = ask_scroll;
            ask_selected = -1;
        }
        if (p.menu_stack.size() != last_depth) { // walked into (or back out of) a submenu: start at its first entry
            last_depth = p.menu_stack.size();
            selected   = last_depth ? 1 : 0; // row 0 of a submenu is "Back"
            scroll     = 0;
        }
        if (p.mode != last_mode) {
            if (last_mode == Mode::Agent) agent_panel_left(p);
            selected = 0, scroll = 0, last_mode = p.mode;
            surf.set_size(panel_w(p.mode) + 2 * EDGE, surf_h(p.mode)); // panels differ in size
            place(p.mode);
        }
        refresh();
        if (!p.open_page.empty() && p.mode == Mode::Settings) { // asked for a page (the desktop menu): open on it
            for (int i = 0; i < (int)rows.size(); i++)
                if (rows[i].page && rows[i].title == p.open_page) {
                    scroll = i;
                    if (int s = first_selectable(i, 1); s >= 0) selected = s;
                    break;
                }
            p.open_page.clear();
        }
    };
    mark("panel object");
    refresh(); // rows were built in the background while we connected
    selected = std::max(0, first_selectable(0, 1));
    auto select_current = [&] { // the carousel opens on the picture in use
        for (int i = 0; i < (int)rows.size(); i++)
            if (rows[i].current) { selected = i; break; }
    };
    if (carousel_mode(p.mode)) select_current();
    mark("rows built");

    int  dragging   = -1;    // slider being dragged
    long last_apply = 0;     // ms; dragging applies at most every 40 ms
    bool pending    = false; // a dragged value not applied yet

    // ---------------------------------------------------------------- layout
    auto has_input = [&] { return mode_info(p.mode).search || p.ask.active(); };
    // The calendar panel's coming week, from calendar.NAME feeds (core/calendar)
    std::vector<calendar::Event> cal_events;
    if (p.mode == Mode::Calendar) {
        const time_t now0 = time(nullptr);
        // as many as fit under the month in the tallest a panel gets
        const size_t room = (size_t)std::max(0.0, (MAX_LIST_H - (30.0 + 6 * CAL_CELL_H + 34) - 10) / 26);
        for (auto& e : calendar::between(now0, now0 + 7 * 86400))
            if (cal_events.size() < room) cal_events.push_back(e);
    }
    auto list_height = [&] {
        if (p.mode == Mode::Calendar) return 30.0 + 6 * CAL_CELL_H + 34 + (cal_events.empty() ? 0 : 10 + 26.0 * cal_events.size());
        if (carousel_mode(p.mode)) return (double)CAR_H;
        if (p.mode == Mode::Dashboard || p.mode == Mode::Settings || (net_mode(p.mode) && g_net_orbit)) return (double)list_max(p.mode);
        if (!rows.empty() && !rows[0].picture.empty())
            return (double)std::min(G_ROWS, ((int)rows.size() + G_COLS - 1) / G_COLS) * G_CELL_H;
        if (rows.empty()) return (double)ROW_H;
        double h = 0;
        for (int i = 0; i < (int)rows.size(); i++) h += rh(i);
        return std::min(h, (double)list_max(p.mode));
    };
    Layout Win; // the whole panel (the same as L, except in the Settings window: L is its right-hand side)
    auto layout = [&](int sw, int sh) {
        L.w     = panel_w(p.mode);
        L.top_h = p.mode == Mode::Dashboard || p.mode == Mode::DeskMenu ? 0 : has_input() || p.mode == Mode::Settings ? INPUT_H : TITLE_H;
        L.h     = L.top_h + PAD + list_height() + PAD;
        L.x     = EDGE; // the surface is the panel plus a small edge; where it sits on screen is place()'s job
        L.y     = from_below ? sh - EDGE - L.h : EDGE; // a panel rising from the bar sits at the bottom of its surface
        L.list_y = L.y + L.top_h + PAD;
        Win      = L;
        if (p.mode == Mode::Settings) L.x += set_side(), L.w -= set_side();
    };
    // keep the selected row on screen
    auto ensure_visible = [&] {
        if (carousel_mode(p.mode)) { scroll = 0; return; } // the carousel moves its cards instead
        if (paged()) { // stay on the selected row's page
            const int pg = page_of(selected);
            if (pg >= 0 && page_of(scroll) != pg) scroll = pg;
        }
        if (!rows.empty() && !rows[0].picture.empty()) { // the grid scrolls by rows of pictures
            const int row = selected / G_COLS;
            if (row < scroll) scroll = row;
            if (row >= scroll + G_ROWS) scroll = row - G_ROWS + 1;
            return;
        }
        if (selected < scroll) scroll = selected;
        while (scroll > 0 && tcol[scroll] > 0) scroll--; // a line of tiles starts with its first
        for (;;) {
            double h = 0;
            for (int i = scroll; i <= selected && i < (int)rows.size(); i++) h += rh(i);
            if (h <= list_max(p.mode) || scroll >= selected) break;
            scroll++;
            while (scroll < selected && tcol[scroll] > 0) scroll++;
        }
    };
    // where a tile is: x and width (its line's y comes from the list)
    auto tile_x = [&](int col, int cols, double& x, double& w) {
        cols = std::max(1, cols);
        w    = (L.w - 16 - (cols - 1) * TILE_GAP) / (double)cols;
        x    = L.x + 8 + col * (w + TILE_GAP);
    };
    // which row is at surface (x, y) (or -1)
    auto orbit_on = [&] { return net_mode(p.mode) && g_net_orbit && !p.ask.active(); };
    std::vector<std::pair<DashHit, int>> net_hits; // the orbit: what is where (row index; -1 / -2: the Wi-Fi / Bluetooth tab)
    auto row_at = [&](double x, double y) {
        if (orbit_on()) {
            for (auto it = net_hits.rbegin(); it != net_hits.rend(); ++it) // the top-most first
                if (it->second >= 0 && it->first.in(x, y)) return it->second;
            return -1;
        }
        double ry = L.list_y;
        if (x < L.x) return -1; // (the Settings sidebar)
        for (int i = scroll; i < (int)rows.size(); i++) {
            if (paged() && i > scroll && rows[i].page) break; // the next page isn't shown
            double h = rh(i);
            if (h == 0) continue; // a tile after the first on its line
            if (ry + h > L.list_y + list_max(p.mode) + 0.5) break;
            if (y >= ry && y < ry + h) {
                if (tcol[i] != 0) return i;
                for (int k = i; k < (int)rows.size() && tcol[k] >= 0 && (k == i || tcol[k] > 0); k++) { // the tile under x
                    double tx, tw;
                    tile_x(tcol[k], rows[k].tile_cols, tx, tw);
                    if (x >= tx && x < tx + tw) return k;
                }
                return -1;
            }
            ry += h;
        }
        return -1;
    };
    // ---------------------------------------------------------------- picture grid
    auto grid = [&] { return !rows.empty() && !rows[0].picture.empty(); };
    auto tile_w = [&] { return (L.w - 2 * G_PAD - (G_COLS - 1) * G_GAP) / G_COLS; };
    auto tile_at = [&](double x, double y) { // which picture is at surface (x, y), or -1
        const double gx = x - (L.x + G_PAD), gy = y - L.list_y;
        if (gx < 0 || gy < 0) return -1;
        const int col = (int)(gx / (tile_w() + G_GAP)), row = (int)(gy / G_CELL_H);
        if (col >= G_COLS || row >= G_ROWS) return -1;
        const int i = (scroll + row) * G_COLS + col;
        return i < (int)rows.size() ? i : -1;
    };
    std::unique_ptr<Thumbs> thumbs; // made when the grid is first shown, at the screen's scale
    std::unique_ptr<Thumbs> covers; // album art, square
    std::unique_ptr<Thumbs> discs;  // album art for the music card's disc, larger

    // ---------------------------------------------------------------- the music card
    struct Box { double x = 0, y = 0, w = 0, h = 0; bool in(double px, double py) const { return px >= x && px < x + w && py >= y && py < y + h; } };
    Box    player_rect, player_prev, player_play, player_next, player_bar;
    struct Dial { double cx = 0, cy = 0, r = 0; };
    std::map<int, Dial> dials; // the dials drawn this frame, by row: where the pointer turns them
    int    player_row  = -1;   // which row it is
    double disc_angle  = 0, disc_last = 0;
    double seek_drag   = -1;   // 0..1 while the progress line is being dragged
    auto draw_player = [&](cairo_t* cr, const Item& it, int row, double y) {
        player_row  = row;
        player_rect = {L.x + 6, y, L.w - 12, (double)PLAYER_H};
        const bool sel = row == selected;
        draw::fill_rounded(cr, L.x + 8, y + 4, L.w - 16, PLAYER_H - 8, 16, theme::fade(theme::surface0, sel ? 0.75 : 0.5));
        // the disc: the album art, round, turning while it plays; a hole in the middle
        const double now = mono_s();
        if (it.playing && disc_last > 0) disc_angle = std::fmod(disc_angle + (now - disc_last) * 0.9, 2 * M_PI);
        disc_last = now;
        const double dcx = L.x + 26 + DISC_R, dcy = y + PLAYER_H / 2.0;
        cairo_new_path(cr);
        cairo_arc(cr, dcx, dcy, DISC_R, 0, 2 * M_PI);
        draw::color(cr, theme::crust);
        cairo_fill(cr);
        cairo_save(cr);
        cairo_new_path(cr);
        cairo_arc(cr, dcx, dcy, DISC_R - 5, 0, 2 * M_PI);
        cairo_clip(cr);
        if (!discs) discs = std::make_unique<Thumbs>(2 * DISC_R * icon_scale, 2 * DISC_R * icon_scale);
        cairo_surface_t* art = it.cover.empty() ? nullptr : discs->get(it.cover);
        if (art) {
            cairo_translate(cr, dcx, dcy);
            cairo_rotate(cr, disc_angle);
            cairo_translate(cr, -(DISC_R - 5), -(DISC_R - 5));
            image::paint_cover(cr, art, 2 * (DISC_R - 5), 2 * (DISC_R - 5));
        } else {
            draw::color(cr, theme::surface1);
            cairo_paint(cr);
            int gw, gh;
            draw::measure(icon::music, {theme::font_big}, gw, gh);
            cairo_identity_matrix(cr);
        }
        cairo_restore(cr);
        for (double r : {DISC_R - 5.0 - 10, DISC_R - 5.0 - 22}) { // the grooves, faint
            cairo_new_path(cr);
            cairo_arc(cr, dcx, dcy, r, 0, 2 * M_PI);
            cairo_set_source_rgba(cr, 0, 0, 0, 0.18);
            cairo_set_line_width(cr, 1);
            cairo_stroke(cr);
        }
        cairo_new_path(cr);
        cairo_arc(cr, dcx, dcy, 13, 0, 2 * M_PI);
        draw::color(cr, theme::fade(theme::text, 0.85));
        cairo_fill(cr);
        cairo_new_path(cr);
        cairo_arc(cr, dcx, dcy, 5, 0, 2 * M_PI);
        draw::color(cr, theme::crust);
        cairo_fill(cr);
        // the words: title, "By" the artist, which player
        const double tx = dcx + DISC_R + 24, tw = L.x + L.w - 24 - tx;
        draw::TextOpts big{theme::font_bold, theme::text, (int)tw};
        big.px = 18;
        draw::text_vcenter(cr, tx, y + 30, it.title, big);
        draw::text_vcenter(cr, tx, y + 54, it.subtitle.empty() ? std::string("Unknown artist") : "By " + it.subtitle,
                           {theme::font, theme::subtext, (int)tw});
        int cw, ch;
        draw::measure(it.note, {theme::font}, cw, ch);
        draw::fill_rounded(cr, tx, y + 68, cw + 20, 22, 11, theme::fade(theme::lavender, 0.18));
        draw::text_vcenter(cr, tx + 10, y + 79, it.note, {theme::font, theme::lavender});
        // the progress: a wave where it has played (moving while it plays), flat ahead
        player_bar = {tx, y + 104, tw, 24};
        const double f = seek_drag >= 0 ? seek_drag : player_frac(it), by = y + 116, px = tx + f * tw;
        if (it.len_us > 0) {
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            cairo_set_line_width(cr, 3.5);
            cairo_new_path(cr);
            cairo_move_to(cr, px, by);
            cairo_line_to(cr, tx + tw, by);
            draw::color(cr, theme::surface1);
            cairo_stroke(cr);
            cairo_new_path(cr);
            const double phase = it.playing ? now * 5.0 : 0;
            for (double x = tx; x <= px; x += 1.5) cairo_line_to(cr, x, by + 3.5 * std::sin((x - tx) / 16.0 * 2 * M_PI - phase));
            draw::color(cr, theme::lavender);
            cairo_stroke(cr);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
            cairo_new_path(cr);
            cairo_arc(cr, px, by, seek_drag >= 0 ? 8 : 6.5, 0, 2 * M_PI);
            draw::color(cr, theme::text);
            cairo_fill(cr);
            const std::string a = mmss(f * it.len_us), b = mmss(it.len_us);
            int bw, bh;
            draw::measure(b, {theme::font}, bw, bh);
            draw::text_vcenter(cr, tx, by + 18, a, {theme::font, theme::overlay0});
            draw::text_vcenter(cr, tx + tw - bw, by + 18, b, {theme::font, theme::overlay0});
        }
        // the buttons: previous, play / pause (the big one), next
        const double bcy = y + PLAYER_H - 32, mid = tx + tw / 2;
        auto round_button = [&](Box& box, double cx, double r, const char* glyph, bool filled) {
            box = {cx - r, bcy - r, 2 * r, 2 * r};
            cairo_new_path(cr);
            cairo_arc(cr, cx, bcy, r, 0, 2 * M_PI);
            draw::color(cr, filled ? theme::lavender : theme::fade(theme::surface1, 0.7));
            cairo_fill(cr);
            int gw, gh;
            draw::measure(glyph, {theme::font_big}, gw, gh);
            draw::text_vcenter(cr, std::round(cx - gw / 2.0), bcy, glyph, {theme::font_big, filled ? theme::crust : theme::text});
        };
        round_button(player_prev, mid - 54, 16, icon::prev, false);
        round_button(player_play, mid, 22, it.playing ? icon::pause : icon::play, true);
        round_button(player_next, mid + 54, 16, icon::next, false);
        if (it.playing) { // keep moving (the disc, and the wave if the length is known): the next frame repaints just this card.
                          // (It used to wait for a length too, so a player that gives none got a disc that jumped once a second.)
            anim_only = true;
            surf.another_frame();
        }
    };

    // ---------------------------------------------------------------- the carousel
    struct Hit { int index; double x, y, w, h; };
    std::vector<Hit> car_chips, car_cards; // where the last frame put them, for the pointer
    auto set_hue = [&](int h) { // a colour chip: only pictures of that colour (-1: all)
        p.wall_hue = h;
        p.rebuild();
        refresh();
        selected = 0;
        select_current();
        full_redraw();
    };
    auto parallelogram = [](cairo_t* cr, double x, double y, double w, double h, double s) {
        cairo_new_path(cr);
        cairo_move_to(cr, x + s, y);
        cairo_line_to(cr, x + w, y);
        cairo_line_to(cr, x + w - s, y + h);
        cairo_line_to(cr, x, y + h);
        cairo_close_path(cr);
    };
    std::function<void(cairo_t*)> draw_carousel = [&](cairo_t* cr) {
        car_chips.clear();
        car_cards.clear();
        // the chips: All, then a dot per colour; the chosen one ringed
        const double chip_y = L.list_y + 6, chip_h = 28;
        double       x      = L.x + (L.w - (56 + WALL_HUES * 34.0)) / 2;
        draw::fill_rounded(cr, x, chip_y, 48, chip_h, chip_h / 2, p.wall_hue < 0 ? theme::lavender : theme::surface0);
        int aw, ah;
        draw::measure("All", {theme::font_bold}, aw, ah);
        draw::text_vcenter(cr, x + (48 - aw) / 2.0, chip_y + chip_h / 2, "All", {theme::font_bold, p.wall_hue < 0 ? theme::crust : theme::subtext});
        car_chips.push_back({-1, x, chip_y, 48, chip_h});
        x += 56;
        for (int i = 0; i < WALL_HUES; i++, x += 34) {
            const double cx = x + 13, cy = chip_y + chip_h / 2;
            cairo_new_path(cr);
            cairo_arc(cr, cx, cy, 10, 0, 2 * M_PI);
            draw::color(cr, wall_hue_colours[i]);
            cairo_fill(cr);
            if (p.wall_hue == i) {
                cairo_new_path(cr);
                cairo_arc(cr, cx, cy, 13.5, 0, 2 * M_PI);
                draw::color(cr, theme::text);
                cairo_set_line_width(cr, 2);
                cairo_stroke(cr);
            }
            car_chips.push_back({i, x, chip_y, 26, chip_h});
        }
        const double top = L.list_y + CAR_CHIPS, mid_y = top + CAR_CARD_H / 2.0;
        if (!grid()) { // nothing in this colour (or no pictures at all)
            if (!rows.empty()) {
                int tw, th, sw, sh;
                draw::measure(rows[0].title, {theme::font_bold}, tw, th);
                draw::measure(rows[0].subtitle, {theme::font}, sw, sh);
                draw::text_vcenter(cr, L.x + (L.w - tw) / 2, mid_y - 10, rows[0].title, {theme::font_bold, theme::text});
                draw::text_vcenter(cr, L.x + (L.w - sw) / 2, mid_y + 14, rows[0].subtitle, {theme::font, theme::overlay0});
            }
            return;
        }
        if (!thumbs) thumbs = std::make_unique<Thumbs>(CAR_CARD_W * icon_scale, CAR_CARD_H * icon_scale);
        // a card per picture: the chosen one large in the middle, the rest narrowing away from it
        auto size_of = [](int d, double& w, double& h) {
            w = d == 0 ? CAR_CARD_W : std::max(56.0, 180.0 - 34.0 * (d - 1));
            h = d == 0 ? CAR_CARD_H : std::max(150.0, 246.0 - 20.0 * (d - 1));
        };
        struct Card { int i; double x, y, w, h; int d; };
        std::vector<Card> cards;
        const double cx0 = L.x + (L.w - CAR_CARD_W) / 2.0;
        cards.push_back({selected, cx0, top, (double)CAR_CARD_W, (double)CAR_CARD_H, 0});
        for (int dir : {1, -1}) {
            double edge = dir > 0 ? cx0 + CAR_CARD_W + 10 : cx0 - 10;
            for (int d = 1;; d++) {
                const int i = selected + dir * d;
                if (i < 0 || i >= (int)rows.size()) break;
                double w, h;
                size_of(d, w, h);
                const double cx = dir > 0 ? edge : edge - w;
                if (cx > L.x + L.w || cx + w < L.x) break;
                cards.push_back({i, cx, mid_y - h / 2, w, h, d});
                edge = dir > 0 ? cx + w + 10 : cx - 10;
            }
        }
        std::sort(cards.begin(), cards.end(), [](const Card& a, const Card& b) { return a.d > b.d; }); // the middle one last, on top
        cairo_save(cr);
        cairo_rectangle(cr, L.x + 2, top - 4, L.w - 4, CAR_CARD_H + 8);
        cairo_clip(cr);
        for (auto& c : cards) {
            const double skew = CAR_SKEW * c.h / CAR_CARD_H;
            cairo_save(cr);
            parallelogram(cr, c.x, c.y, c.w, c.h, skew);
            cairo_clip(cr);
            if (cairo_surface_t* t = thumbs->get(rows[c.i].picture)) {
                cairo_translate(cr, c.x, c.y);
                image::paint_cover(cr, t, c.w, c.h);
            } else {
                draw::color(cr, theme::surface0); // still being made
                cairo_paint(cr);
            }
            if (c.d > 0) { // the ones aside, dimmed the further they are
                cairo_identity_matrix(cr);
                cairo_set_source_rgba(cr, 0, 0, 0, std::min(0.62, 0.30 + 0.08 * c.d));
                cairo_paint(cr);
            }
            cairo_restore(cr);
            parallelogram(cr, c.x + 0.5, c.y + 0.5, c.w - 1, c.h - 1, skew);
            draw::color(cr, c.d == 0 ? theme::lavender : theme::fade(theme::surface1, 0.8));
            cairo_set_line_width(cr, c.d == 0 ? 2.5 : 1);
            cairo_stroke(cr);
            car_cards.push_back({c.i, c.x, c.y, c.w, c.h});
        }
        cairo_restore(cr);
        // under the middle card: its name, a tick if it is the one in use, how to use it
        const Item& it = rows[selected];
        std::string name = it.title + (it.current ? "  ·  in use" : "");
        int nw, nh, hw, hh;
        draw::measure(name, {theme::font_bold}, nw, nh);
        const std::string hint = "Left / Right · Up / Down: colour · Enter: every screen · Ctrl + Enter: this one";
        draw::measure(hint, {theme::font}, hw, hh);
        const double cap = top + CAR_CARD_H + 16;
        draw::text_vcenter(cr, L.x + (L.w - nw) / 2, cap + 10, name, {theme::font_bold, it.current ? theme::green : theme::text});
        draw::text_vcenter(cr, L.x + (L.w - hw) / 2, cap + 32, hint, {theme::font, theme::overlay0});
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
        // Days of the shown month that have something on (from calendar.NAME feeds), for the dots
        std::set<int> busy_days;
        {
            time_t now0 = time(nullptr);
            tm     m{};
            localtime_r(&now0, &m);
            m.tm_mday = 1, m.tm_hour = 0, m.tm_min = 0, m.tm_sec = 0, m.tm_mon += p.cal_offset, m.tm_isdst = -1;
            const time_t a = mktime(&m);
            m.tm_mon += 1;
            const time_t b = mktime(&m);
            for (auto& e : calendar::between(a, b)) {
                tm lt;
                localtime_r(&e.start, &lt);
                busy_days.insert(lt.tm_mday);
            }
        }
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
            if (busy_days.count(d)) { // something on that day
                cairo_arc(cr, cx + CAL_CELL_W / 2.0, cy + CAL_CELL_H - 6, 2, 0, 2 * M_PI);
                draw::color(cr, is_today ? theme::crust : theme::teal);
                cairo_fill(cr);
            }
        }
        char buf[64];
        strftime(buf, sizeof buf, "Today: %A %d %B", &t);
        draw::text_vcenter(cr, L.x + 18, L.list_y + 30 + 6 * CAL_CELL_H + 17, buf, {theme::font, theme::subtext});
        // What's coming up
        double ey = L.list_y + 30 + 6 * CAL_CELL_H + 34 + 10;
        for (auto& e : cal_events) {
            tm lt;
            localtime_r(&e.start, &lt);
            char when[32];
            strftime(when, sizeof when, e.all_day ? "%a %d" : "%a %d  %H:%M", &lt);
            const int ww = draw::text_vcenter(cr, L.x + 18, ey + 13, when, {theme::font, e.start <= time(nullptr) ? theme::teal : theme::subtext});
            const std::string what = e.title + (e.location.empty() ? "" : "  ·  " + e.location);
            draw::text_vcenter(cr, L.x + 18 + std::max(ww, 118) + 10, ey + 13, what,
                               {theme::font, theme::text, (int)(L.w - 36 - std::max(ww, 118) - 10)});
            ey += 26;
        }
    };

    // ---------------------------------------------------------------- the dashboard
    // Translated from Serpantinum's calendar/CalendarPopup.qml (AGPL-3.0-or-later, Copyright (C)
    // 2026 Illia Miroshnichenko): its sizes, layout, motion and colours, drawn with cairo. Left,
    // the month; in the middle the clock, inside a dashed orbit that carries the day's weather
    // every three hours, the nearest hour in front and largest; right, the day's weather.
    // Left / Right step the month and the weather's day together, as in Serpantinum. Its ambient
    // glows and giant weather glyph (1-1.5 % opacity) and its endless sway are left out: they
    // would draw frames all the time the dashboard is open, for next to nothing to see.
    DashHit         dash_cal_prev, dash_cal_next, dash_wx_prev, dash_wx_next;
    weather::Report dash_wx;
    double          dash_wx_read = -1e9, dash_t0 = -1;
    // The hour cards, each drawn once into a small image at the largest size it is shown, then
    // scaled into place: their text is laid out at one size only (drawn at eight scales, cairo
    // would make glyphs for each: ~50 ms on the first frame). Freed with the panel.
    struct CardImage {
        cairo_surface_t* s = nullptr;
        ~CardImage() { if (s) cairo_surface_destroy(s); }
    };
    std::vector<std::unique_ptr<CardImage>> dash_cards;
    std::string                             dash_cards_key;
    auto dash_day = [&](int d) {
        p.dash_day = std::clamp(p.dash_day + d, 0, std::max(0, (int)dash_wx.days.size() - 1));
    };
    auto draw_dashboard = [&](cairo_t* cr) {
        const double now_s = mono_s();
        if (dash_t0 < 0) dash_t0 = now_s;
        if (now_s - dash_wx_read > 60) { dash_wx = weather::read(true); dash_wx_read = now_s; } // eclipsed fetches it; read it again now and then
        // the intro: each part fades and rises in turn (Serpantinum's timings)
        const double T  = now_s - dash_t0;
        auto stage = [&](double delay, double len, int ease) {
            const double x = std::clamp((T - delay) / len, 0.0, 1.0);
            if (ease == 0) return 1 - std::pow(1 - x, 5);                    // out-quint
            const double c = 1.15 + 1, y = x - 1;                            // out-back, overshoot 1.15
            return 1 + c * y * y * y + 1.15 * y * y;
        };
        const double in_clock = stage(0.25, 0.9, 1), in_cal = stage(0.35, 0.85, 0), in_wx = stage(0.40, 0.85, 0);
        if (T < 1.3) surf.another_frame();

        const double k = g_dash_k;
        cairo_save(cr);
        cairo_translate(cr, L.x, L.y);
        cairo_scale(cr, k, k);
        auto to_surface = [&](double x, double y, double w, double h) { return DashHit{L.x + x * k, L.y + y * k, w * k, h * k}; };
        // (five text sizes in all: 10, 12, 14, 68, 84. Each size is a font loaded on the first frame)
        auto txt = [](double px, theme::Color c, bool bold = true) {
            draw::TextOpts o{bold ? theme::font_bold : theme::font, c};
            o.px = px;
            return o;
        };
        auto size_of = [](const std::string& s, const draw::TextOpts& o, int& w, int& h) { draw::measure(s.empty() ? " " : s, o, w, h); };
        auto centred = [&](double cx, double cy, const std::string& s, const draw::TextOpts& o) {
            int w, h;
            size_of(s, o, w, h);
            draw::text_vcenter(cr, cx - w / 2.0, cy, s, o);
        };
        // What follows fades and slides in with its stage: drawn into a layer while it does,
        // straight onto the panel once it has, not at all while it can't be seen yet (the
        // first frame is then just the panel, quick; its text is laid out in the frames after)
        auto group = [&](double alpha, double dy) {
            if (alpha < 0.999) cairo_push_group(cr);
            else cairo_save(cr);
            cairo_translate(cr, 0, dy);
            return alpha;
        };
        auto end_group = [&](double alpha) {
            if (alpha >= 0.999) { cairo_restore(cr); return; }
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, std::clamp(alpha, 0.0, 1.0));
        };
        auto arrow_button = [&](double x, double y, const char* glyph, DashHit& hit) {
            draw::fill_rounded(cr, x, y, 28, 28, 8, theme::fade(theme::surface0, 0.7));
            centred(x + 14, y + 14, glyph, {theme::font, theme::subtext});
            hit = to_surface(x, y, 28, 28);
        };
        const theme::Color accent = theme::lavender;
        time_t now = time(nullptr);
        tm     t;
        localtime_r(&now, &t);

        // ---- the month
        if (in_cal > 0.001) {
            const double a = group(in_cal, 20 * (1 - in_cal));
            const double X = 40, Y = (DASH_H - 350) / 2.0, W = 310, H = 350;
            draw::fill_rounded(cr, X, Y, W, H, 14, theme::fade(theme::surface0, 0.2));
            draw::rounded_rect(cr, X + 0.5, Y + 0.5, W - 1, H - 1, 14);
            draw::color(cr, theme::fade(theme::surface1, 0.4));
            cairo_set_line_width(cr, 1);
            cairo_stroke(cr);
            const double ix = X + 16, iw = W - 32;
            double       y = Y + 12;
            tm first{};
            first.tm_year = t.tm_year, first.tm_mon = t.tm_mon + p.cal_offset, first.tm_mday = 1, first.tm_isdst = -1;
            mktime(&first);
            tm last = first;
            last.tm_mon += 1, last.tm_mday = 0;
            mktime(&last);
            char name[64];
            strftime(name, sizeof name, "%B %Y", &first);
            std::string up = name;
            for (auto& ch : up) ch = (char)toupper((unsigned char)ch);
            arrow_button(ix, y, icon::left, dash_cal_prev);
            arrow_button(ix + iw - 28, y, icon::right, dash_cal_next);
            centred(ix + iw / 2, y + 14, up, txt(14, theme::text));
            drew("month:" + up);
            y += 28 + 14;
            const double cw = (iw - 6 * 3) / 7.0;
            const char*  wd[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
            for (int i = 0; i < 7; i++) centred(ix + i * (cw + 3) + cw / 2, y + 8, wd[i], txt(12, theme::overlay0));
            y += 16 + 4;
            const double ch = (Y + H - 12 - y - 5 * 2) / 6.0;
            std::set<int> busy; // days with something on (calendar.NAME feeds): a dot
            {
                tm m = first;
                m.tm_hour = m.tm_min = m.tm_sec = 0;
                const time_t from = mktime(&m);
                m.tm_mon += 1;
                for (auto& e : calendar::between(from, mktime(&m))) {
                    tm lt;
                    localtime_r(&e.start, &lt);
                    busy.insert(lt.tm_mday);
                }
            }
            const int start = (first.tm_wday + 6) % 7, days = last.tm_mday;
            tm prev_last = first;
            prev_last.tm_mday = 0;
            mktime(&prev_last);
            for (int cell = 0; cell < 42; cell++) {
                const int    col = cell % 7, row = cell / 7, d = cell - start + 1;
                const bool   in_month = d >= 1 && d <= days;
                const int    shown = in_month ? d : d < 1 ? prev_last.tm_mday + d : d - days;
                const bool   today = in_month && d == t.tm_mday && first.tm_mon == t.tm_mon && first.tm_year == t.tm_year;
                const double cx = ix + col * (cw + 3), cy = y + row * (ch + 2);
                if (today) draw::fill_rounded(cr, cx, cy, cw, ch, 5, accent);
                centred(cx + cw / 2, cy + ch / 2, std::to_string(shown),
                        txt(12, today ? theme::base : in_month ? theme::text : theme::fade(theme::overlay0, 0.45)));
                if (in_month && busy.count(d)) {
                    cairo_arc(cr, cx + cw / 2, cy + ch - 5, 1.8, 0, 2 * M_PI);
                    draw::color(cr, today ? theme::base : accent);
                    cairo_fill(cr);
                }
            }
            end_group(a);
        }

        // ---- the weather: the day chosen (today first)
        const bool has_wx = dash_wx.ok && !dash_wx.days.empty();
        const int  view   = has_wx ? std::clamp(p.dash_day, 0, (int)dash_wx.days.size() - 1) : 0;
        if (in_wx > 0.001) {
            const double a = group(in_wx, 20 * (1 - in_wx));
            const double X = DASH_W - 40 - 320, W = 320, Y = (DASH_H - 430) / 2.0, cx = X + W / 2;
            double       y = Y + 10;
            std::string  day = "WEATHER";
            if (has_wx) {
                tm d{};
                if (sscanf(dash_wx.days[view].date.c_str(), "%d-%d-%d", &d.tm_year, &d.tm_mon, &d.tm_mday) == 3) {
                    d.tm_year -= 1900, d.tm_mon -= 1, d.tm_hour = 12, d.tm_isdst = -1;
                    mktime(&d);
                    char b[32];
                    strftime(b, sizeof b, view == 0 ? "Today, %A" : "%A", &d);
                    day = b;
                    for (auto& ch : day) ch = (char)toupper((unsigned char)ch);
                }
            }
            arrow_button(X, y, icon::left, dash_wx_prev);
            arrow_button(X + W - 28, y, icon::right, dash_wx_next);
            centred(cx, y + 14, day, txt(14, theme::text));
            drew("day:" + day);
            y += 28 + 26;
            if (!has_wx) {
                centred(cx, y + 40, "No weather yet", txt(14, theme::overlay0));
                centred(cx, y + 66, "Set a town in Settings → Weather", txt(12, theme::overlay0, false));
            } else {
                const auto& w = dash_wx;
                const auto& d = w.days[view];
                const std::string temp = view == 0 ? std::to_string(w.temp) + w.unit : std::to_string(d.hi) + "°/" + std::to_string(d.lo) + "°";
                int tw, th;
                size_of(temp, txt(68, theme::text), tw, th);
                centred(cx, y + th / 2.0, temp, txt(68, theme::text));
                y += th;
                centred(cx, y + 10, w.place, txt(14, theme::text));
                y += 24;
                centred(cx, y + 10, weather::describe(view == 0 ? w.code : d.code), txt(14, accent, false));
                // four tiles at the bottom: wind, humidity, rain, feels like
                const int   wind = view == 0 ? w.wind : d.wind, hum = view == 0 ? w.humidity : d.humidity;
                const std::string vals[4] = {wind >= 0 ? std::to_string(wind) + " " + w.wind_unit : "--", hum >= 0 ? std::to_string(hum) + "%" : "--",
                                             d.rain >= 0 ? std::to_string(d.rain) + "%" : "--", std::to_string(view == 0 ? w.feels : d.feels) + "°"};
                const char* names[4] = {"Wind", "Humidity", "Rain", "Feels like"};
                const char* glyphs[4] = {"\U000F059D", "\U000F058E", "\U000F054A", "\U000F050F"}; // windy, water-percent, umbrella, thermometer
                const double gx = cx - (2 * 118 + 8) / 2.0, gy = Y + 430 - (2 * 42 + 8);
                for (int i = 0; i < 4; i++) {
                    const double tx = gx + (i % 2) * (118 + 8), ty = gy + (i / 2) * (42 + 8);
                    draw::fill_rounded(cr, tx, ty, 118, 42, 9, theme::fade(theme::surface0, 0.8));
                    draw::text_vcenter(cr, tx + 10, ty + 21, glyphs[i], {theme::font_big, accent});
                    draw::text(cr, tx + 36, ty + 6, vals[i], txt(12, theme::text));
                    drew(std::string("weather-tile:") + names[i] + " " + vals[i]);
                    draw::text(cr, tx + 36, ty + 22, names[i], txt(10, theme::overlay0, false));
                }
            }
            end_group(a);
        }

        // ---- the middle: the orbit, the hours on it, the clock
        if (in_clock > 0.001) {
            const double a  = group(in_clock, 25 * (1 - in_clock));
            const double cx = DASH_W / 2.0, cy = DASH_H / 2.0, rx = 268, ry = 124;
            // (Serpantinum also zooms it in from 85 %: left out, as a new size each frame means
            // new glyphs for the big clock each frame)
            // the dashed orbit
            cairo_new_path(cr); // (no line in from wherever the last text ended)
            cairo_save(cr);
            cairo_translate(cr, cx, cy);
            cairo_scale(cr, rx, ry);
            cairo_arc(cr, 0, 0, 1, 0, 2 * M_PI);
            cairo_restore(cr);
            const double dash[2] = {4, 12};
            cairo_set_dash(cr, dash, 2, 0);
            cairo_set_line_width(cr, 2);
            draw::color(cr, theme::fade(accent, 0.45 * 0.35));
            cairo_stroke(cr);
            cairo_set_dash(cr, nullptr, 0, 0);
            // the hours: every three hours of the day shown; today, the one nearest now in front
            struct Card { double ang; bool hi; const weather::Hour* h; };
            std::vector<Card> cards;
            if (has_wx) {
                const std::string date = dash_wx.days[view].date;
                std::vector<const weather::Hour*> hs;
                for (auto& h : dash_wx.hours)
                    if (h.time.rfind(date, 0) == 0 && h.time.size() >= 13 && std::atoi(h.time.c_str() + 11) % 3 == 0) hs.push_back(&h);
                if (hs.size() > 8) hs.resize(8);
                int active = -1, best = 99;
                if (view == 0)
                    for (int i = 0; i < (int)hs.size(); i++) {
                        const int diff = std::abs(std::atoi(hs[i]->time.c_str() + 11) - t.tm_hour);
                        if (diff < best) best = diff, active = i;
                    }
                for (int i = 0; i < (int)hs.size(); i++)
                    cards.push_back({view == 0 ? 65.0 + (i - active) * 30.0 : i * 360.0 / hs.size(), i == active, hs[i]});
            }
            auto depth = [](const Card& c) { return std::sin(c.ang * M_PI / 180) * 100 + (c.hi ? 10 : 0); };
            std::sort(cards.begin(), cards.end(), [&](const Card& a, const Card& b) { return depth(a) < depth(b); });
            const double F = 1.35 * std::max(1, icon_scale) * k; // the largest a card gets, in device pixels per unit
            {
                std::string key = std::to_string(view) + "|" + std::to_string(F) + "|" + std::to_string(dash_wx.fetched);
                for (auto& c : cards) key += c.hi ? "*" : ".";
                if (key != dash_cards_key) { // new day, new forecast, other screen: draw them again
                    dash_cards_key = key;
                    dash_cards.clear();
                    for (auto& c : cards) {
                        auto img = std::make_unique<CardImage>();
                        img->s   = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)std::ceil(52 * F), (int)std::ceil(86 * F));
                        cairo_t* g = cairo_create(img->s);
                        cairo_scale(g, F, F);
                        cairo_translate(g, 26, 43);
                        std::swap(cr, g); // the helpers draw on `cr`
                        draw::fill_rounded(cr, -26, -43, 52, 86, 24, c.hi ? accent : theme::surface0);
                        draw::rounded_rect(cr, -25.5, -42.5, 51, 85, 24);
                        draw::color(cr, c.hi ? accent : theme::fade(theme::surface1, 0.6));
                        cairo_set_line_width(cr, 1);
                        cairo_stroke(cr);
                        const theme::Color fg = c.hi ? theme::base : theme::subtext;
                        centred(0, -22, c.h->time.substr(11, 5), txt(12, fg));
                        centred(0, 1, weather::icon(c.h->code, c.h->day), {theme::font_big, c.hi ? theme::base : theme::text});
                        centred(0, 23, std::to_string(c.h->temp) + "°", txt(12, c.hi ? theme::base : theme::text));
                        std::swap(cr, g);
                        cairo_destroy(g);
                        dash_cards.push_back(std::move(img));
                    }
                }
            }
            auto draw_card = [&](const Card& c) {
                const double rad = c.ang * M_PI / 180, df = (std::sin(rad) + 1) / 2;
                const double s = c.hi ? 0.80 + 0.55 * df : 0.68 + 0.42 * df, op = c.hi ? 0.75 + 0.25 * df : 0.55 + 0.45 * df;
                cairo_surface_t* img = dash_cards[&c - cards.data()]->s;
                drew(std::string(c.hi ? "hour*:" : "hour:") + c.h->time.substr(11, 5) + " " + std::to_string(c.h->temp) + "°");
                cairo_save(cr);
                cairo_translate(cr, cx + std::cos(rad) * rx, cy + std::sin(rad) * ry);
                cairo_scale(cr, s / F, s / F);
                cairo_set_source_surface(cr, img, -26 * F, -43 * F);
                cairo_paint_with_alpha(cr, op);
                cairo_restore(cr);
            };
            for (auto& c : cards) // behind the clock first (the top half of the orbit)
                if (std::sin(c.ang * M_PI / 180) < 0) draw_card(c);
            char hm[16], date[64];
            strftime(hm, sizeof hm, config().clock_format.find("%H") != std::string::npos || config().clock_format.find("%R") != std::string::npos ? "%H:%M" : "%l:%M", &t);
            strftime(date, sizeof date, "%A, %d %B", &t);
            std::string clock = hm;
            clock.erase(0, clock.find_first_not_of(' '));
            int chh, cww, dh, dw;
            size_of(clock, txt(84, theme::text), cww, chh);
            size_of(date, txt(14, theme::subtext), dw, dh);
            const double top = cy - (chh + dh) / 2.0;
            centred(cx, top + chh / 2.0, clock, txt(84, theme::text));
            drew("clock:" + clock);
            centred(cx, top + chh + dh / 2.0, date, txt(14, theme::fade(theme::subtext, 0.9)));
            for (auto& c : cards) // in front of it (the bottom half)
                if (std::sin(c.ang * M_PI / 180) >= 0) draw_card(c);
            end_group(a);
        }
        cairo_restore(cr);
    };

    // ---------------------------------------------------------------- the network popup
    // Translated from Serpantinum's network/NetworkPopup.qml and NetworkCardLayer.qml (AGPL-3.0-or-
    // later, Copyright (C) 2026 Illia Miroshnichenko): tabs at the top; the adapter as a round
    // core (a click switches it on or off); the networks or devices as 150 x 52 pill cards on
    // two rings round it (260 x 160, the second 32 further out), the connected one filled with
    // the accent; the panel's other rows as pills along the foot. The cards fly out from the
    // core when it opens. Serpantinum keeps them circling for as long as it is open: here they
    // stay put, so nothing is drawn while nothing changes.
    double net_t0 = -1;
    Mode   net_t0_mode = Mode::Apps;
    auto draw_orbit = [&](cairo_t* cr) {
        net_hits.clear();
        const double now_s = mono_s();
        if (net_t0 < 0 || net_t0_mode != p.mode) net_t0 = now_s, net_t0_mode = p.mode;
        const double T = now_s - net_t0;
        auto px_text = [](double px, theme::Color c, bool bold = true, int w = -1) {
            draw::TextOpts o{bold ? theme::font_bold : theme::font, c, w};
            o.px = px;
            return o;
        };
        auto centred = [&](double x, double y, const std::string& s, const draw::TextOpts& o) {
            int w, h;
            draw::measure(s.empty() ? " " : s, o, w, h);
            draw::text_vcenter(cr, x - w / 2.0, y, s, o);
        };
        const bool         wifi = p.mode == Mode::Wifi;
        const theme::Color acc  = theme::lavender;
        // what goes where
        int toggle_row = -1;
        std::vector<int> cards, others;
        std::string caption;
        for (int i = 0; i < (int)rows.size(); i++) {
            const Item& it = rows[i];
            if (it.kind == Kind::Toggle && toggle_row < 0) toggle_row = i;
            else if (it.card) cards.push_back(i);
            else if (it.kind == Kind::Header) { if (caption.empty()) caption = it.title; }
            else others.push_back(i);
        }
        const bool   power = toggle_row >= 0 && rows[toggle_row].on;
        const double foot  = others.empty() ? 0 : 50;
        const double cx = L.x + L.w / 2, cy = L.y + 60 + (L.h - 60 - foot) / 2;
        // rings behind it all (Serpantinum's: 220, 350 and 480 across)
        for (int r = 0; r < 3; r++) {
            cairo_new_path(cr);
            cairo_arc(cr, cx, cy, (220 + 130 * r) / 2.0, 0, 2 * M_PI);
            draw::color(cr, theme::fade(theme::surface1, power ? 0.35 - 0.08 * r : 0.18));
            cairo_set_line_width(cr, 1);
            cairo_stroke(cr);
        }
        // the cards, flying out from the core
        const size_t n = std::min<size_t>(cards.size(), 16);
        for (size_t k = 0; k < n; k++) {
            const int    i   = cards[k];
            const Item&  it  = rows[i];
            const double e   = std::clamp((T - 0.04 * k) / 0.5, 0.0, 1.0);
            const double c3 = 2.0, y3 = e - 1, out = 1 + c3 * y3 * y3 * y3 + 1.0 * y3 * y3; // out-back
            const int    ring = (int)(k % 2);
            const double ang = -M_PI / 2 + (double)k / n * 2 * M_PI;
            const double x = cx + std::cos(ang) * (260 + 32 * ring) * out, y = cy + std::sin(ang) * (160 + 32 * ring) * out;
            const double w = 150, h = 52, x0 = x - w / 2, y0 = y - h / 2;
            const bool   sel = i == selected;
            net_hits.push_back({DashHit{x0, y0, w, h}, i});
            if (e <= 0) continue; // not out yet (the first frame: just the core, quick)
            drew(std::string(it.current ? "card*:" : "card:") + it.title);
            cairo_push_group(cr);
            draw::fill_rounded(cr, x0, y0, w, h, h / 2, it.current ? acc : sel ? theme::surface1 : theme::surface0);
            if (sel) {
                draw::rounded_rect(cr, x0 + 0.75, y0 + 0.75, w - 1.5, h - 1.5, h / 2);
                draw::color(cr, it.current ? theme::text : acc);
                cairo_set_line_width(cr, 1.5);
                cairo_stroke(cr);
            }
            const theme::Color fg = it.current ? theme::crust : theme::text;
            draw::text_vcenter(cr, x0 + 18, y, it.icon ? it.icon : icon::app, {theme::font_big, it.current ? theme::crust : it.icon_color});
            draw::text_vcenter(cr, x0 + 44, y - (it.subtitle.empty() ? 0 : 7), it.title, px_text(12, fg, true, (int)w - 58));
            if (!it.subtitle.empty()) draw::text_vcenter(cr, x0 + 44, y + 9, it.subtitle, px_text(10, it.current ? theme::fade(theme::crust, 0.75) : theme::overlay0, false, (int)w - 58));
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, std::min(1.0, e * 1.6));
        }
        // the core
        {
            const double r = 58, e = std::clamp(T / 0.35, 0.0, 1.0), rr = r * (0.85 + 0.15 * e);
            cairo_new_path(cr);
            cairo_arc(cr, cx, cy, rr, 0, 2 * M_PI);
            draw::color(cr, power ? theme::fade(acc, 0.18) : theme::fade(theme::surface0, 0.9));
            cairo_fill_preserve(cr);
            draw::color(cr, power ? acc : theme::surface1);
            cairo_set_line_width(cr, toggle_row == selected ? 3 : 2);
            cairo_stroke(cr);
            std::string state = power ? "On" : "Off";
            for (int i : cards)
                if (rows[i].current) { state = rows[i].title; break; }
            if (toggle_row < 0 && !rows.empty()) state = rows[0].title; // (no adapter: what the panel says)
            const draw::TextOpts big{theme::font_big, power ? acc : theme::overlay0, -1, 1, false, 30};
            drew("core:" + state);
            centred(cx, cy - 12, wifi ? icon::wifi[power ? 3 : 0] : icon::bt, big);
            centred(cx, cy + 22, state, {theme::font_bold, power ? theme::text : theme::subtext, (int)(2 * r - 20)});
            if (toggle_row >= 0) net_hits.push_back({DashHit{cx - r, cy - r, 2 * r, 2 * r}, toggle_row});
            if (n == 0 && !caption.empty() && power) centred(cx, cy + r + 30, caption, px_text(12, theme::overlay0, false));
            if (cards.size() > n) centred(cx, cy + r + 30, "+" + std::to_string(cards.size() - n) + " more", px_text(12, theme::overlay0, false));
        }
        // the panel's other rows, as pills along the foot
        if (!others.empty()) {
            std::vector<double> ws;
            double total = 0;
            for (int i : others) {
                int tw, th;
                draw::measure(rows[i].title, {theme::font}, tw, th);
                ws.push_back(std::min(260, tw) + 44);
                total += ws.back() + 8;
            }
            double x = cx - (total - 8) / 2;
            const double y = L.y + L.h - 14 - 32;
            for (size_t k = 0; k < others.size(); k++) {
                const int  i = others[k];
                const bool sel = i == selected && rows[i].selectable();
                draw::fill_rounded(cr, x, y, ws[k], 32, 16, sel ? theme::surface1 : theme::fade(theme::surface0, 0.7));
                if (rows[i].icon) draw::text_vcenter(cr, x + 14, y + 16, rows[i].icon, {theme::font, rows[i].icon_color});
                draw::text_vcenter(cr, x + 34, y + 16, rows[i].title, {theme::font, rows[i].selectable() ? theme::text : theme::subtext, (int)ws[k] - 44});
                if (rows[i].selectable()) net_hits.push_back({DashHit{x, y, ws[k], 32}, i});
                drew("pill:" + rows[i].title);
                x += ws[k] + 8;
            }
        }
        // the tabs, on top of the rings
        {
            const double tw = 128, th = 32, ty = L.y + 14, tx0 = L.x + L.w / 2 - tw - 4;
            const char*  names[2] = {"Wi-Fi", "Bluetooth"};
            const char*  glyph[2] = {icon::wifi[3], icon::bt};
            for (int k = 0; k < 2; k++) {
                const double x = tx0 + k * (tw + 8);
                const bool   on = (k == 0) == wifi;
                draw::fill_rounded(cr, x, ty, tw, th, th / 2, on ? acc : theme::fade(theme::surface0, 0.7));
                int gw, gh, nw, nh;
                draw::measure(glyph[k], {theme::font_big}, gw, gh);
                draw::measure(names[k], {theme::font_bold}, nw, nh);
                const double cx0 = x + (tw - gw - 8 - nw) / 2;
                draw::text_vcenter(cr, cx0, ty + th / 2, glyph[k], {theme::font_big, on ? theme::crust : theme::subtext});
                draw::text_vcenter(cr, cx0 + gw + 8, ty + th / 2, names[k], {theme::font_bold, on ? theme::crust : theme::text});
                net_hits.push_back({DashHit{x, ty, tw, th}, -1 - k});
                drew(std::string(on ? "tab*:" : "tab:") + names[k]);
            }
        }
        if (T < 0.5 + 0.04 * 16) surf.another_frame();
    };

    // ---------------------------------------------------------------- the Settings sidebar
    // After Serpantinum's settings window (guide/GuideSidebar.qml): the title, then a line per
    // page, the one shown filled with the accent. Clicking one goes there.
    std::vector<std::pair<DashHit, int>> side_hits;
    auto draw_sidebar = [&](cairo_t* cr) {
        side_hits.clear();
        const double sx = Win.x, sy = Win.y, sw = set_side(), sh = Win.h;
        cairo_save(cr); // a slightly darker strip down the left, inside the window's rounded corner
        draw::rounded_rect(cr, Win.x, Win.y, Win.w, Win.h, 14);
        cairo_clip(cr);
        cairo_rectangle(cr, sx, sy, sw, sh);
        draw::color(cr, theme::fade(theme::mantle, 0.55));
        cairo_fill(cr);
        cairo_rectangle(cr, sx + sw - 1, sy, 1, sh);
        draw::color(cr, theme::fade(theme::surface0, 0.8));
        cairo_fill(cr);
        cairo_restore(cr);
        draw::text_vcenter(cr, sx + 22, sy + INPUT_H / 2.0 + 2, "Settings", {theme::font_big, theme::text});
        // the search: start typing (Escape ends it)
        const bool   searching = !p.query.empty() && !p.ask.active();
        const double qy = sy + INPUT_H + 2, qh = 34;
        draw::fill_rounded(cr, sx + 10, qy, sw - 20, qh, 10, searching ? theme::surface0 : theme::fade(theme::surface0, 0.5));
        if (searching) {
            draw::rounded_rect(cr, sx + 10.75, qy + 0.75, sw - 21.5, qh - 1.5, 10);
            draw::color(cr, theme::fade(theme::lavender, 0.8));
            cairo_set_line_width(cr, 1.5);
            cairo_stroke(cr);
        }
        draw::text_vcenter(cr, sx + 22, qy + qh / 2, icon::search, {theme::font, searching ? theme::lavender : theme::overlay0});
        if (searching) {
            draw::TextOpts qo{theme::font, theme::text, (int)sw - 64};
            qo.keep_end = true;
            const int tw = draw::text_vcenter(cr, sx + 44, qy + qh / 2, p.query, qo);
            draw::fill_rounded(cr, sx + 44 + tw + 2, qy + qh / 2 - 8, 2, 16, 1, theme::lavender); // caret
        } else {
            draw::text_vcenter(cr, sx + 44, qy + qh / 2, "Type to search", {theme::font, theme::overlay0, (int)sw - 64});
        }
        // the pages (from the whole list, also while a search shows only what matches)
        std::vector<std::pair<std::string, const char*>> pages;
        for (auto& it : p.items)
            if (it.page) pages.push_back({it.title, it.icon});
        const double top = qy + qh + 8, room = sy + sh - 8 - top;
        const double eh  = pages.empty() ? 36.0 : std::min(36.0, room / pages.size());
        const int    cur = paged() ? page_of(std::max(scroll, 0)) : -1;
        for (size_t k = 0; k < pages.size(); k++) {
            const double ey = top + k * eh, ecy = ey + eh / 2;
            const bool   on = cur >= 0 && rows[cur].title == pages[k].first;
            if (on) draw::fill_rounded(cr, sx + 10, ey + 2, sw - 20, eh - 4, 10, theme::lavender);
            draw::text_vcenter(cr, sx + 22, ecy, pages[k].second ? pages[k].second : icon::cog, {theme::font_big, on ? theme::crust : theme::subtext});
            draw::text_vcenter(cr, sx + 50, ecy, pages[k].first, {on ? theme::font_bold : theme::font, on ? theme::crust : theme::text, (int)sw - 64});
            side_hits.push_back({DashHit{sx + 10, ey, sw - 20, eh}, (int)k});
            drew(std::string(on ? "page*:" : "page:") + pages[k].first);
        }
    };

    // Only the panel changes between frames, so only it is redrawn and sent
    surf.damage_hint = [&](int sw, int sh, double& x, double& y, double& w, double& h) {
        layout(sw, sh);
        if (anim_only && player_rect.w > 0) { // just the music card moving
            x = player_rect.x, y = player_rect.y, w = player_rect.w, h = player_rect.h;
            return true;
        }
        x = Win.x - 4, y = Win.y - 4, w = Win.w + 8, h = Win.h + 8;
        return true;
    };

    surf.on_draw = [&](cairo_t* cr, int sw, int sh) {
        struct FlushLog {
            ~FlushLog() {
                if (!g_drawlog) return;
                const std::string tmp = std::string(g_drawlog) + ".part";
                if (FILE* f = fopen(tmp.c_str(), "w")) {
                    for (auto& s : g_drawn) fprintf(f, "%s\n", s.c_str());
                    fclose(f);
                    rename(tmp.c_str(), g_drawlog);
                }
                g_drawn.clear();
            }
        } flush_log;
        drew("mode:" + std::string(mode_info(p.mode).flag));
        static bool first = true;
        if (first) mark("first draw starts");
        layout(sw, sh);
        ensure_visible();
        // a soft shadow round the panel, a little lower than it, outside it only (the panel is
        // slightly see-through): a few widening outlines, fading out
        cairo_save(cr);
        cairo_rectangle(cr, 0, 0, sw, sh);
        draw::rounded_rect(cr, Win.x, Win.y, Win.w, Win.h, 14);
        cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
        cairo_clip(cr);
        cairo_set_line_width(cr, 2);
        for (int k = 1; k < EDGE; k += 2) {
            draw::rounded_rect(cr, Win.x - k + 1, Win.y - k + 3, Win.w + 2 * k - 2, Win.h + 2 * k - 2, 14 + k);
            cairo_set_source_rgba(cr, 0, 0, 0, 0.16 * (1.0 - (double)k / EDGE));
            cairo_stroke(cr);
        }
        cairo_restore(cr);
        draw::fill_rounded(cr, Win.x, Win.y, Win.w, Win.h, 14, theme::fade(theme::base, std::min(1.0, theme::opacity + 0.03)));
        draw::rounded_rect(cr, Win.x + 0.5, Win.y + 0.5, Win.w - 1, Win.h - 1, 14);
        draw::color(cr, at < 0 ? theme::lavender : theme::surface1);
        cairo_set_line_width(cr, at < 0 ? 1.5 : 1);
        cairo_stroke(cr);

        if (p.mode == Mode::Dashboard) { draw_dashboard(cr); if (first) mark("first draw done"); first = false; return; }
        if (p.mode == Mode::Settings && set_side() > 0) draw_sidebar(cr);
        if (orbit_on()) { draw_orbit(cr); if (first) mark("first draw done"); first = false; return; }
        // top line: search box, or the panel's title (none in the desktop menu)
        if (p.mode != Mode::DeskMenu) {
        const auto& info = mode_info(p.mode);
        const double icy = L.y + L.top_h / 2.0 + 2;
        const bool   set_win = p.mode == Mode::Settings && set_side() > 0;
        if (has_input() && !(set_win && !p.ask.active())) {
            draw::text_vcenter(cr, L.x + 20, icy, p.ask.active() && p.ask.icon ? p.ask.icon : info.icon, {theme::font_big, theme::lavender});
            if (p.query.empty()) {
                std::string ph = p.ask.active() ? p.ask.prompt : !p.dmenu_prompt.empty() ? p.dmenu_prompt : info.title;
                draw::text_vcenter(cr, L.x + 48, icy, ph, {theme::font_big, theme::overlay0, (int)L.w - 70});
            } else {
                std::string shown = p.query;
                if (p.ask.active() && p.ask.secret) { // never draw the password itself
                    shown.clear();
                    for (unsigned char c : p.query)
                        if ((c & 0xC0) != 0x80) shown += "•";
                }
                draw::TextOpts to{theme::font_big, theme::text, (int)L.w - 70};
                to.keep_end = true; // what you are typing stays in view
                int tw = draw::text_vcenter(cr, L.x + 48, icy, shown, to);
                draw::fill_rounded(cr, L.x + 48 + tw + 2, icy - 9, 2, 18, 1, theme::lavender); // caret
            }
        } else {
            std::string title = info.title;
            const char* title_icon = info.icon;
            if (paged()) // the page's own name and icon
                if (int pg = page_of(std::max(scroll, 0)); pg >= 0) title = rows[pg].title, title_icon = rows[pg].icon ? rows[pg].icon : info.icon;
            if (set_win && !p.query.empty()) { // searching
                title      = rows.empty() ? "Nothing matches" : std::to_string(rows.size()) + (rows.size() == 1 ? " setting found" : " settings found");
                title_icon = icon::search;
            }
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
            drew("title:" + title);
            draw::text_vcenter(cr, L.x + 18, icy, title_icon, {theme::font_big, theme::lavender});
            draw::text_vcenter(cr, L.x + 46, icy, title, {theme::font_bold, theme::text});
        }
        cairo_rectangle(cr, L.x + 14, L.y + L.top_h + 1, L.w - 28, 1);
        draw::color(cr, theme::surface0);
        cairo_fill(cr);
        } // (top line)

        if (p.mode == Mode::Calendar) { draw_calendar(cr); if (first) mark("first draw done"); first = false; return; }
        if (rows.empty()) {
            draw::text_vcenter(cr, L.x + 22, L.list_y + ROW_H / 2.0, p.query.empty() ? "Nothing here yet." : "Nothing matches.",
                               {theme::font, theme::overlay0});
            return;
        }

        if (carousel_mode(p.mode)) {
            draw_carousel(cr);
            if (first) mark("first draw done");
            first = false;
            return;
        }
        if (grid()) {
            const int tw = (int)tile_w();
            if (!thumbs) thumbs = std::make_unique<Thumbs>(tw * icon_scale, G_THUMB_H * icon_scale);
            for (int i = scroll * G_COLS; i < (int)rows.size() && i < (scroll + G_ROWS) * G_COLS; i++) {
                const int    r = i / G_COLS - scroll, c = i % G_COLS;
                const double x = L.x + G_PAD + c * (tw + G_GAP), y = L.list_y + r * G_CELL_H;
                cairo_save(cr);
                draw::rounded_rect(cr, x, y, tw, G_THUMB_H, 8);
                cairo_clip(cr);
                if (cairo_surface_t* t = thumbs->get(rows[i].picture)) {
                    cairo_translate(cr, x, y);
                    cairo_scale(cr, 1.0 / icon_scale, 1.0 / icon_scale);
                    cairo_set_source_surface(cr, t, 0, 0);
                    cairo_paint(cr);
                } else {
                    draw::color(cr, theme::surface0); // still being made
                    cairo_paint(cr);
                }
                cairo_restore(cr);
                if (i == selected) {
                    draw::rounded_rect(cr, x - 2, y - 2, tw + 4, G_THUMB_H + 4, 10);
                    draw::color(cr, theme::lavender);
                    cairo_set_line_width(cr, 2.5);
                    cairo_stroke(cr);
                }
                if (rows[i].current) { // in use: a tick in the corner
                    draw::fill_rounded(cr, x + tw - 26, y + 6, 20, 20, 10, theme::green);
                    int gw, gh;
                    draw::measure(icon::check, {theme::font}, gw, gh);
                    draw::text_vcenter(cr, x + tw - 16 - gw / 2.0, y + 16, icon::check, {theme::font, theme::crust});
                }
                int lw, lh;
                draw::TextOpts lo{i == selected ? theme::font_bold : theme::font, i == selected ? theme::text : theme::subtext, tw};
                draw::measure(rows[i].title, lo, lw, lh);
                draw::text_vcenter(cr, x + (tw - lw) / 2.0, y + G_THUMB_H + G_LABEL_H / 2.0 + 1, rows[i].title, lo);
            }
            if (first) mark("first draw done");
            first = false;
            return;
        }

        cairo_save(cr);
        cairo_rectangle(cr, L.x, L.list_y, L.w, list_max(p.mode));
        cairo_clip(cr);
        player_row = -1, player_rect = {}; // (set again if this frame draws the music card)
        dials.clear();
        double y = L.list_y, line_y = y;
        for (int i = scroll; i < (int)rows.size() && (tcol[i] > 0 || y < L.list_y + list_max(p.mode)); i++) {
            if (paged() && i > scroll && rows[i].page) break; // the next page has its own place in the sidebar
            const Item& it  = rows[i];
            const int   h   = rh(i);
            if (h == 0 && tcol[i] < 0) continue; // a Settings page's own header (its name is the title line). Not a tile: the 2nd and 3rd
                                                 // tiles of a line take no height of their own, and must still be drawn
            drew((it.kind == Kind::Tile ? "tile:" : it.kind == Kind::Header ? "header:" : "row:") + it.title + (it.subtitle.empty() ? "" : " | " + it.subtitle));
            const double cy = y + h / 2.0;
            if (it.line) { // a line of the Claude panel's answer: the whole width, regular text
                draw::text_vcenter(cr, L.x + 20, cy, it.title, {theme::font, it.faded ? theme::overlay0 : theme::text, (int)L.w - 40});
                drew("line:" + it.title);
                y += h;
                continue;
            }
            if (it.kind == Kind::Player) {
                draw_player(cr, it, i, y);
                y += h;
                continue;
            }
            if (it.kind == Kind::Hero) {
                static const char* kinds[] = {"", "battery", "system", "weather"};
                drew(std::string("hero:") + kinds[std::clamp(it.hero ? it.hero->kind : 0, 0, 3)] + " " + it.title);
                faces::draw_hero(cr, it, L.x + 8, y, L.w - 16, h);
                y += h;
                continue;
            }
            if (it.kind == Kind::Slider && it.dial) {
                Dial d;
                faces::draw_dial(cr, it, L.x, y, L.w, h, i == selected, d.cx, d.cy, d.r);
                dials[i] = d;
                drew("dial:" + it.title + " " + std::to_string(it.value));
                y += h;
                continue;
            }
            if (it.kind == Kind::Tile) { // a square button, lit while on
                if (tcol[i] == 0) line_y = y;
                double tx, tw;
                tile_x(tcol[i], it.tile_cols, tx, tw);
                const bool   small = it.subtitle.empty();
                const double ty = line_y + 4, th = (it.compact ? 48 : small ? TILE_SMALL_H : TILE_H) - 8;
                const bool   sel = i == selected;
                draw::fill_rounded(cr, tx, ty, tw, th, 12, it.on ? theme::fade(it.icon_color, 0.22) : sel ? theme::surface0 : theme::fade(theme::surface0, 0.55));
                if (sel) {
                    draw::rounded_rect(cr, tx + 0.75, ty + 0.75, tw - 1.5, th - 1.5, 12);
                    draw::color(cr, theme::lavender);
                    cairo_set_line_width(cr, 1.5);
                    cairo_stroke(cr);
                }
                if (it.compact) { // just the icon (the desktop menu's top row)
                    int iw, ih;
                    draw::measure(it.icon ? it.icon : icon::app, {theme::font_big}, iw, ih);
                    draw::text_vcenter(cr, std::round(tx + (tw - iw) / 2), ty + th / 2, it.icon ? it.icon : icon::app,
                                       {theme::font_big, it.on ? it.icon_color : sel ? theme::text : theme::subtext});
                } else if (small) { // its icon over its name, centred
                    int iw, ih, nw, nh;
                    draw::measure(it.icon ? it.icon : icon::app, {theme::font_big}, iw, ih);
                    draw::measure(it.title, {theme::font}, nw, nh);
                    draw::text_vcenter(cr, std::round(tx + (tw - iw) / 2), ty + th / 2 - 9, it.icon ? it.icon : icon::app, {theme::font_big, it.icon_color});
                    draw::text_vcenter(cr, std::round(tx + (tw - std::min(nw, (int)tw - 8)) / 2), ty + th - 13, it.title,
                                       {theme::font, sel ? theme::text : theme::subtext, (int)tw - 8});
                } else { // icon above, then the name and its state
                    const double up = it.meter >= 0 ? 5 : 0; // room for the level bar underneath
                    draw::text_vcenter(cr, tx + 12, ty + 18, it.icon ? it.icon : icon::app, {theme::font_big, it.on ? it.icon_color : theme::subtext});
                    draw::text_vcenter(cr, tx + 12, ty + th - 30 - up, it.title, {theme::font_bold, theme::text, (int)tw - 20});
                    draw::text_vcenter(cr, tx + 12, ty + th - 13 - up, it.subtitle, {theme::font, theme::subtext, (int)tw - 20});
                }
                if (it.meter >= 0) { // a level along its foot
                    const double mw = tw - 24, mx = tx + 12, my = ty + th - 8;
                    draw::fill_rounded(cr, mx, my, mw, 3, 1.5, theme::surface1);
                    draw::fill_rounded(cr, mx, my, std::max(3.0, mw * std::clamp(it.meter, 0, 100) / 100.0), 3, 1.5,
                                       it.meter >= 85 ? theme::red : it.icon_color);
                }
                y += h;
                continue;
            }
            if (it.kind == Kind::Header) {
                draw::text_vcenter(cr, L.x + 18, cy + 3, it.title, {theme::font_bold, theme::overlay0});
                y += h;
                continue;
            }
            bool sel = i == selected && it.selectable();
            if (p.mode == Mode::Settings && set_side() > 0) { // each setting a card (Serpantinum's rows)
                draw::fill_rounded(cr, L.x + 8, y + 2, L.w - 16, h - 4, 12, sel ? theme::surface0 : theme::fade(theme::surface0, 0.4));
                if (sel) {
                    draw::rounded_rect(cr, L.x + 8.75, y + 2.75, L.w - 17.5, h - 5.5, 12);
                    draw::color(cr, theme::fade(theme::lavender, 0.8));
                    cairo_set_line_width(cr, 1.5);
                    cairo_stroke(cr);
                }
            } else if (sel) draw::fill_rounded(cr, L.x + 8, y + 2, L.w - 16, h - 4, 9, theme::surface0);
            if (it.kind == Kind::Cover) {
                if (!covers) covers = std::make_unique<Thumbs>(COVER * icon_scale, COVER * icon_scale);
                const double ax = L.x + 16, ay = y + (h - COVER) / 2.0;
                cairo_save(cr);
                draw::rounded_rect(cr, ax, ay, COVER, COVER, 10);
                cairo_clip(cr);
                cairo_surface_t* art = it.cover.empty() ? nullptr : covers->get(it.cover);
                if (art) {
                    cairo_translate(cr, ax, ay);
                    cairo_scale(cr, 1.0 / icon_scale, 1.0 / icon_scale);
                    cairo_set_source_surface(cr, art, 0, 0);
                    cairo_paint(cr);
                } else {
                    draw::color(cr, theme::surface1);
                    cairo_paint(cr);
                }
                cairo_restore(cr);
                if (!art) { // no picture (yet): the note glyph
                    int gw, gh;
                    draw::measure(it.icon ? it.icon : icon::music, {theme::font_big}, gw, gh);
                    draw::text_vcenter(cr, ax + (COVER - gw) / 2.0, ay + COVER / 2.0, it.icon ? it.icon : icon::music, {theme::font_big, it.icon_color});
                }
                const double tx = ax + COVER + 14, tw = L.x + L.w - 20 - tx;
                draw::text_vcenter(cr, tx, y + h / 2.0 - 18, it.title, {theme::font_bold, theme::text, (int)tw});
                draw::text_vcenter(cr, tx, y + h / 2.0, it.subtitle, {theme::font, theme::subtext, (int)tw});
                draw::text_vcenter(cr, tx, y + h / 2.0 + 18, it.note, {theme::font, it.icon_color, (int)tw});
                y += h;
                continue;
            }
            if (it.notecard) { // a past notification as a card, like the popups: the app's icon in a raised box,
                               // the title and when, the message under it; the × to take it away
                const double cx = L.x + 8, cw = L.w - 16, cyy = y + 3, ch = h - 6;
                draw::fill_rounded(cr, cx, cyy + 1.5, cw, ch, 14, theme::Color{0, 0, 0, 0.12});
                draw::fill_rounded(cr, cx, cyy, cw, ch, 14, sel ? theme::surface0 : theme::fade(theme::surface0, 0.55));
                const double bx = cx + 12, by = std::round(cyy + (ch - 40) / 2);
                draw::fill_rounded(cr, bx, by + 1.5, 40, 40, 10, theme::Color{0, 0, 0, 0.12});
                draw::fill_rounded(cr, bx, by, 40, 40, 10, theme::surface1);
                cairo_surface_t* pic = it.app_icon.empty() ? nullptr : icons.get(it.app_icon);
                if (pic) {
                    cairo_save(cr);
                    cairo_translate(cr, bx + 6, by + 6);
                    cairo_scale(cr, 28.0 / icons.px(), 28.0 / icons.px());
                    cairo_set_source_surface(cr, pic, 0, 0);
                    cairo_paint(cr);
                    cairo_restore(cr);
                } else {
                    int gw, gh;
                    draw::measure(icon::bell, {theme::font_big}, gw, gh);
                    draw::text_vcenter(cr, bx + (40 - gw) / 2.0, by + 20, icon::bell, {theme::font_big, theme::lavender});
                }
                const double tx = bx + 40 + 12, right = sel ? 44 : 16;
                int ww, wh;
                draw::TextOpts wo{theme::font, theme::overlay0};
                wo.px = 11;
                draw::measure(it.note, wo, ww, wh);
                const int tw = (int)(cx + cw - right - tx - ww - 10);
                draw::TextOpts to{theme::font_bold, theme::text, tw};
                to.px = 13;
                const double ty = it.subtitle.empty() ? cyy + ch / 2 - 9 : cyy + 12;
                draw::text(cr, tx, ty, it.title, to);
                draw::text(cr, cx + cw - right - ww, ty + 2, it.note, wo);
                if (!it.subtitle.empty()) {
                    draw::TextOpts bo{theme::font, theme::subtext, (int)(cx + cw - 16 - tx), 2};
                    bo.px = 12;
                    draw::text(cr, tx, ty + 20, it.subtitle, bo);
                }
                if (sel) { // the ×
                    cairo_new_path(cr);
                    cairo_arc(cr, cx + cw - 22, cyy + 20, 11, 0, 2 * M_PI);
                    draw::color(cr, theme::surface1);
                    cairo_fill(cr);
                    int gw, gh;
                    draw::measure("\U000F0156", {theme::font}, gw, gh);
                    draw::text_vcenter(cr, cx + cw - 22 - gw / 2.0, cyy + 20, "\U000F0156", {theme::font, theme::text});
                }
                y += h;
                continue;
            }
            double x = L.x + 20;
            if (p.mode == Mode::Apps || p.mode == Mode::Windows) { // the app's own icon, or a plain glyph when it has none
                cairo_surface_t* pic = it.app_icon.empty() ? nullptr : icons.get(it.app_icon);
                if (pic) {
                    cairo_save(cr);
                    cairo_translate(cr, x - 2, std::round(cy - APP_ICON / 2.0));
                    cairo_scale(cr, (double)APP_ICON / icons.px(), (double)APP_ICON / icons.px());
                    cairo_set_source_surface(cr, pic, 0, 0);
                    cairo_paint(cr);
                    cairo_restore(cr);
                } else {
                    draw::text_vcenter(cr, x + 1, cy, it.icon ? it.icon : icon::app,
                                       {theme::font_big, it.icon ? it.icon_color : theme::overlay0});
                }
                x += APP_ICON + 10;
            } else if (it.icon) {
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
                draw::text_vcenter(cr, tx + tw + 14, cy, it.note.empty() ? std::to_string(it.value) + "%" : it.note, {theme::font, theme::subtext});
                y += h;
                continue;
            }
            int right = it.kind == Kind::Toggle ? 60 : it.kind == Kind::Graph ? 196 : 16; // room for the switch or the graph
            if (it.kind == Kind::Graph) { // the box the last minute is drawn in
                draw::fill_rounded(cr, L.x + L.w - 18 - 170 - 4, y + 6, 178, h - 12, 6, theme::fade(theme::surface0, 0.6));
            }
            if (it.kind == Kind::Graph && it.graph.size() > 1) { // the last minute, newest on the right
                const double gw = 170, gh = h - 20, gx = L.x + L.w - 18 - gw, gy = y + 10;
                const size_t n  = 60;
                const double step = gw / (n - 1);
                const double x0   = gx + gw - step * (it.graph.size() - 1);
                cairo_move_to(cr, x0, gy + gh);
                for (size_t k = 0; k < it.graph.size(); k++)
                    cairo_line_to(cr, x0 + k * step, gy + gh - gh * std::clamp(it.graph[k], 0.0f, 1.0f));
                cairo_line_to(cr, gx + gw, gy + gh);
                cairo_close_path(cr);
                draw::color(cr, theme::fade(it.icon_color, 0.25));
                cairo_fill_preserve(cr);
                cairo_new_path(cr);
                for (size_t k = 0; k < it.graph.size(); k++)
                    cairo_line_to(cr, x0 + k * step, gy + gh - gh * std::clamp(it.graph[k], 0.0f, 1.0f));
                draw::color(cr, it.icon_color);
                cairo_set_line_width(cr, 1.5);
                cairo_stroke(cr);
            }
            if (p.mode == Mode::Settings && set_side() > 0) { // a card: the title, what it does under it
                const int room = (int)(L.x + L.w - right - x - 8);
                const bool two = !it.subtitle.empty();
                draw::text_vcenter(cr, x, two ? cy - 9 : cy, it.title, {theme::font_bold, it.faded ? theme::overlay0 : theme::text, room});
                if (two) draw::text_vcenter(cr, x, cy + 10, it.subtitle, {theme::font, theme::overlay0, room});
                if (it.kind == Kind::Toggle) draw_switch(cr, L.x + L.w - 54, cy, it.on);
                y += h;
                continue;
            }
            int nw = draw::text_vcenter(cr, x, cy, it.title,
                                        {it.faded ? theme::font : sel || it.kind == Kind::Info || it.kind == Kind::Graph ? theme::font_bold : theme::font,
                                         it.faded ? theme::overlay0 : sel || it.kind == Kind::Info || it.kind == Kind::Graph ? theme::text : theme::subtext,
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
    std::function<bool()> on_close; // to run once our surfaces are gone
    auto activate = [&](int i) {
        if (i < 0 || i >= (int)rows.size()) return;
        Item it = rows[i]; // copy: the row list may be rebuilt underneath us
        if (it.kind == Kind::Toggle || (it.kind == Kind::Tile && it.toggle)) {
            if (it.toggle) it.toggle(!it.on);
            p.rebuild();
        } else if (it.kind == Kind::Action || it.kind == Kind::Cover || it.kind == Kind::Tile || it.kind == Kind::Player) {
            if (it.run && it.after_close) {
                on_close  = it.run;
                p.running = false;
            } else if (it.run) {
                if (!it.run()) p.running = false;
            } else if (!it.command.empty()) {
                if (!it.history_id.empty()) p.history.bump(it.history_id);
                util::spawn(it.command);
                p.running = false;
            }
        }
        if (p.running) after_change();
        full_redraw();
    };
    auto nudge = [&](int i, int delta) { // sliders
        if (i < 0 || i >= (int)rows.size() || rows[i].kind != Kind::Slider) return false;
        rows[i].value = std::clamp(rows[i].value + delta, 0, 100);
        if (rows[i].set) rows[i].set(rows[i].value);
        if (rows[i].done) rows[i].done();
        full_redraw();
        return true;
    };
    auto move = [&](int d) {
        if (rows.empty()) return;
        int s = first_selectable(std::clamp(selected + d, 0, (int)rows.size() - 1), d > 0 ? 1 : -1);
        if (s < 0) s = first_selectable(std::clamp(selected + d, 0, (int)rows.size() - 1), d > 0 ? -1 : 1);
        if (s >= 0) selected = s;
        full_redraw();
    };
    // Up / Down: a line of tiles at a time; past the first or last line, out of the tiles
    auto vmove = [&](int d) {
        if (selected >= (int)rows.size() || tcol[selected] < 0) return move(d);
        int first = selected, last = selected; // this set of tiles
        while (first > 0 && tcol[first - 1] >= 0 && rows[first - 1].tile_cols == rows[selected].tile_cols) first--;
        while (last + 1 < (int)rows.size() && tcol[last + 1] >= 0 && rows[last + 1].tile_cols == rows[selected].tile_cols) last++;
        const int cols = std::max(1, rows[selected].tile_cols);
        const int line = (selected - first) / cols, lines = (last - first) / cols + 1;
        if (line + d >= 0 && line + d < lines) { // the tile above or below, or the last one on a short last line
            selected = std::min(selected + cols * d, last);
            full_redraw();
            return;
        }
        const int s = first_selectable(std::clamp(d > 0 ? last + 1 : first - 1, 0, (int)rows.size() - 1), d);
        if (s >= 0) selected = s; // the row past them (or the first of the next set of tiles)
        full_redraw();
    };
    auto month = [&](int d) { p.cal_offset += d; full_redraw(); };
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
        // Shift + an arrow on a row that can move (a bar widget in Settings): move it, and keep
        // it selected in its new place
        if ((sym == XKB_KEY_Up || sym == XKB_KEY_Down || sym == XKB_KEY_Left || sym == XKB_KEY_Right) && client.shift_held() &&
            selected < (int)rows.size() && rows[selected].shift_move) {
            const std::string title = rows[selected].title;
            rows[selected].shift_move(sym == XKB_KEY_Up || sym == XKB_KEY_Left ? -1 : 1);
            refresh();
            for (int i = 0; i < (int)rows.size(); i++)
                if (rows[i].title == title && rows[i].selectable()) { selected = i; break; }
            full_redraw();
            return;
        }
        switch (sym) {
            case XKB_KEY_Escape:
                if (p.ask.active()) { // back to the list, where you were
                    p.ask = {};
                    p.query.clear();
                    after_change();
                    full_redraw();
                    return;
                }
                if (p.mode == Mode::Settings && !p.query.empty()) { // a search: Escape ends it first
                    p.query.clear();
                    after_change();
                    full_redraw();
                    return;
                }
                p.running = false;
                return;
            case XKB_KEY_Return:
            case XKB_KEY_KP_Enter:
                if (p.mode == Mode::Dmenu && rows.empty() && !p.query.empty()) { // nothing matches: what was typed is the answer
                    p.dmenu_choice = p.query;
                    p.dmenu_chosen = true;
                    p.running      = false;
                    return;
                }
                if (ctrl && selected < (int)rows.size() && rows[selected].run_ctrl) { // the other way: e.g. just this screen
                    if (!rows[selected].run_ctrl()) p.running = false;
                    if (p.running) after_change();
                    full_redraw();
                    return;
                }
                activate(selected);
                return;
            case XKB_KEY_Up:
                if (carousel_mode(p.mode)) { set_hue(p.wall_hue <= -1 ? WALL_HUES - 1 : p.wall_hue - 1); return; }
                grid() ? move(-G_COLS) : vmove(-1);
                return;
            case XKB_KEY_ISO_Left_Tab: move(-1); return;
            case XKB_KEY_Down:
                if (carousel_mode(p.mode)) { set_hue(p.wall_hue >= WALL_HUES - 1 ? -1 : p.wall_hue + 1); return; }
                grid() ? move(G_COLS) : vmove(1);
                return;
            case XKB_KEY_Tab: move(1); return;
            case XKB_KEY_Page_Up: move(-8); return;
            case XKB_KEY_Page_Down: move(8); return;
            case XKB_KEY_Left:
            case XKB_KEY_Right: {
                int d = sym == XKB_KEY_Left ? -1 : 1;
                if (p.mode == Mode::Calendar) month(d);
                else if (p.mode == Mode::Dashboard) { dash_day(d); month(d); } // both, as in Serpantinum
                else if (selected < (int)rows.size() && rows[selected].kind == Kind::Player) { // 5 % of the track
                    if (rows[selected].seek_to) rows[selected].seek_to(player_frac(rows[selected]) + 0.05 * d);
                    refresh();
                    full_redraw();
                }
                else if (grid() || (selected < (int)rows.size() && tcol[selected] >= 0)) move(d); // pictures, tiles: the next one
                else nudge(selected, 5 * d);
                return;
            }
            case XKB_KEY_Home:
                if (p.mode == Mode::Calendar || p.mode == Mode::Dashboard) { p.cal_offset = 0; p.dash_day = 0; full_redraw(); }
                return;
            case XKB_KEY_Delete:
                if (selected < (int)rows.size() && rows[selected].remove) { rows[selected].remove(); after_change(); full_redraw(); }
                return;
            case XKB_KEY_space:
                if (!typing || (p.mode == Mode::Settings && !p.ask.active() && p.query.empty())) { activate(selected); return; } // (Settings: a search starts with a letter)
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
                if (ctrl && (sym == XKB_KEY_d || sym == XKB_KEY_D) && selected < (int)rows.size() && rows[selected].context) { // the right-click action
                    rows[selected].context();
                    after_change();
                    full_redraw();
                    return;
                }
                if (ctrl && (sym == XKB_KEY_p || sym == XKB_KEY_k)) { move(-1); return; }
                if (ctrl && (sym == XKB_KEY_u || sym == XKB_KEY_U) && typing) { p.query.clear(); break; }
                if (!typing && !ctrl && (sym == XKB_KEY_n || sym == XKB_KEY_p) && player_row >= 0 && player_row < (int)rows.size()) {
                    const Item& it = rows[player_row]; // N: the next track, P: the one before
                    if (sym == XKB_KEY_n && it.next) it.next();
                    if (sym == XKB_KEY_p && it.prev) it.prev();
                    p.rebuild();
                    refresh();
                    full_redraw();
                    return;
                }
                if (ctrl && (sym == XKB_KEY_v || sym == XKB_KEY_V) && typing) { // paste: the clipboard's first line
                    // (a calendar address is pasted, not typed); limited in case the app holding it hangs
                    if (auto t = util::capture("timeout 1 wl-paste -n --type text/plain 2>/dev/null")) {
                        std::string line = t->substr(0, t->find('\n'));
                        if (!line.empty() && line.back() == '\r') line.pop_back();
                        p.query += line;
                    }
                    break;
                }
                if (typing && !ctrl && !utf8.empty() && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f) { p.query += utf8; break; }
                return;
        }
        selected = 0;
        scroll   = 0;
        refresh();
        full_redraw();
    };

    surf.on_motion = [&](double x, double y) {
        if (!hover_corner.empty()) edge_entered = true; // (a hot corner's panel: the pointer has been on it)
        // the side drawer: off the panel is away from it (the screen edge it hangs on doesn't count:
        // the pointer that opened it is still resting there)
        if (edge_panel) {
            const bool on = !(y < L.y - 6 || y > L.y + L.h + 6 || (side_right ? x < L.x - 6 : x > L.x + L.w + 6));
            if (on) edge_entered = true;
            // off it after being on it: gone. Not on it yet (it may be shorter than where the pointer
            // touched the edge): gone only once the pointer moves away from the edge
            const double from_edge = side_right ? Win.x + Win.w + EDGE - x : x - (Win.x - EDGE);
            if (!on && (edge_entered || from_edge > 60)) {
                p.running = false;
                return;
            }
        }
        if (seek_drag >= 0) { // dragging along the music card's progress line
            seek_drag = std::clamp((x - player_bar.x) / player_bar.w, 0.0, 1.0);
            full_redraw();
            return;
        }
        if (dragging >= 0) { // follow the pointer along the slider (or round the dial)
            int v = value_at(x);
            if (rows[dragging].dial && dials.count(dragging)) {
                const Dial& d = dials[dragging];
                v = std::max(0, faces::dial_value(d.cx, d.cy, d.r, x, y));
            }
            if (v != rows[dragging].value) {
                rows[dragging].value = v;
                apply_drag(false);
                full_redraw();
            }
            return;
        }
        if (x < L.x || x >= L.x + L.w) return;
        if (carousel_mode(p.mode)) return; // the cards move under the pointer: choosing is by click
        int i = grid() ? tile_at(x, y) : row_at(x, y);
        if (i >= 0 && rows[i].selectable() && i != selected) {
            selected = i;
            full_redraw();
        }
    };
    surf.on_click = [&](uint32_t button, double x, double y) {
        if (orbit_on() && button == BTN_LEFT)
            for (auto& [hit, k] : net_hits)
                if (k < 0 && hit.in(x, y)) { // a tab: the other panel
                    const Mode to = k == -1 ? Mode::Wifi : Mode::Bluetooth;
                    if (to != p.mode) { p.switch_to(to); after_change(); full_redraw(); }
                    return;
                }
        if (p.mode == Mode::Settings && x >= Win.x && x < L.x && y >= Win.y && y < Win.y + Win.h) { // the sidebar: go to that page
            for (auto& [hit, k] : side_hits)
                if (hit.in(x, y)) {
                    if (!p.query.empty() && !p.ask.active()) { p.query.clear(); refresh(); } // a search ends there
                    int n = -1, pg = -1;
                    for (int i = 0; i < (int)rows.size() && pg < 0; i++)
                        if (rows[i].page && ++n == k) pg = i;
                    if (pg < 0) break;
                    scroll = pg;
                    const int s = first_selectable(pg, 1);
                    if (s >= 0 && page_of(s) == pg) selected = s;
                    full_redraw();
                    break;
                }
            return;
        }
        if (x < L.x || x >= L.x + L.w || y < L.y || y >= L.y + L.h) { p.running = false; return; } // clicked outside
        if (button == BTN_RIGHT) { // a row's second action (an app: into the dock, or out of it)
            const int i = grid() ? tile_at(x, y) : row_at(x, y);
            if (i >= 0 && i < (int)rows.size() && rows[i].context) {
                selected = i;
                rows[i].context();
                after_change();
                full_redraw();
            }
            return;
        }
        if (button != BTN_LEFT) return;
        if (carousel_mode(p.mode)) {
            for (auto& c : car_chips)
                if (x >= c.x && x < c.x + c.w && y >= c.y && y < c.y + c.h) { set_hue(c.index); return; }
            for (auto it = car_cards.rbegin(); it != car_cards.rend(); ++it) // the top-most (the middle one) first
                if (x >= it->x && x < it->x + it->w && y >= it->y && y < it->y + it->h) {
                    if (it->index == selected) activate(selected);
                    else { selected = it->index; full_redraw(); }
                    return;
                }
            return;
        }
        if (player_row >= 0 && player_row < (int)rows.size() && player_rect.in(x, y)) {
            const Item& it = rows[player_row];
            selected = player_row;
            if (player_prev.in(x, y) && it.prev) { it.prev(); p.rebuild(); refresh(); }
            else if (player_next.in(x, y) && it.next) { it.next(); p.rebuild(); refresh(); }
            else if (player_play.in(x, y)) activate(player_row);
            else if (player_bar.in(x, y) && it.seek_to) seek_drag = std::clamp((x - player_bar.x) / player_bar.w, 0.0, 1.0);
            full_redraw();
            return;
        }
        if (p.mode == Mode::Dashboard) {
            if (dash_cal_prev.in(x, y)) month(-1);
            else if (dash_cal_next.in(x, y)) month(1);
            else if (dash_wx_prev.in(x, y)) { dash_day(-1); full_redraw(); }
            else if (dash_wx_next.in(x, y)) { dash_day(1); full_redraw(); }
            return;
        }
        if (p.mode == Mode::Calendar) {
            if (y < L.y + L.top_h) {
                if (x >= L.x + L.w - 70 && x < L.x + L.w - 42) month(-1);
                else if (x >= L.x + L.w - 42) month(1);
                else { p.cal_offset = 0; full_redraw(); }
            }
            return;
        }
        int i = grid() ? tile_at(x, y) : row_at(x, y);
        if (i < 0 || !rows[i].selectable()) return;
        if (rows[i].notecard && rows[i].remove && x >= L.x + L.w - 46) { // the card's ×
            rows[i].remove();
            after_change();
            full_redraw();
            return;
        }
        selected = i;
        if (rows[i].kind == Kind::Slider && rows[i].dial && dials.count(i)) { // round the dial; its middle: its tap
            const Dial& d = dials[i];
            const int   v = faces::dial_value(d.cx, d.cy, d.r, x, y);
            if (v < 0) {
                if (rows[i].tap) rows[i].tap();
                after_change();
                full_redraw();
                return;
            }
            dragging      = i;
            rows[i].value = v;
            apply_drag(true);
            full_redraw();
            return;
        }
        if (rows[i].kind == Kind::Slider) { // click anywhere on the row and drag
            dragging       = i;
            rows[i].value  = value_at(x);
            apply_drag(true);
            full_redraw();
            return;
        }
        activate(i);
    };
    surf.on_release = [&](uint32_t, double, double) {
        if (seek_drag >= 0) { // let go on the progress line: go there
            if (player_row >= 0 && player_row < (int)rows.size() && rows[player_row].seek_to) rows[player_row].seek_to(seek_drag);
            seek_drag = -1;
            refresh();
            full_redraw();
            return;
        }
        if (dragging < 0) return;
        if (pending) apply_drag(true); // make sure the final position sticks
        if (dragging < (int)rows.size() && rows[dragging].done) rows[dragging].done();
        dragging = -1;
    };
    surf.on_scroll = [&](int dir, double x, double y) {
        if (x < L.x || x >= L.x + L.w || y < L.y || y >= L.y + L.h) return;
        if (p.mode == Mode::Calendar) { month(dir); return; }
        if (carousel_mode(p.mode)) { if (grid()) move(dir); return; }
        if (grid()) { // a row of pictures at a time
            const int last_row = std::max(0, ((int)rows.size() + G_COLS - 1) / G_COLS - G_ROWS);
            scroll             = std::clamp(scroll + dir, 0, last_row);
            if (selected / G_COLS < scroll || selected / G_COLS >= scroll + G_ROWS) selected = scroll * G_COLS;
            full_redraw();
            return;
        }
        int i = row_at(x, y);
        if (i >= 0 && rows[i].kind == Kind::Slider) { nudge(i, dir > 0 ? -5 : 5); return; }
        // the wheel scrolls the list
        int last = (int)rows.size() - 1;
        int first_row = 0;
        if (paged()) { // within the page shown
            first_row = std::max(0, page_of(scroll));
            for (int k = first_row + 1; k < (int)rows.size(); k++)
                if (rows[k].page) { last = k - 1; break; }
        }
        scroll   = std::clamp(scroll + dir, first_row, std::max(first_row, last));
        double h = 0;
        while (scroll > 0 && tcol[scroll] > 0) scroll--; // to the start of a line of tiles
        for (int k = scroll; k <= last; k++) h += rh(k);
        while (scroll > first_row && h < list_max(p.mode)) h += rh(--scroll); // don't scroll past the end
        while (scroll > 0 && tcol[scroll] > 0) scroll--;
        if (selected < scroll) selected = std::max(0, first_selectable(scroll, 1));
        full_redraw();
    };
    backdrop.on_click      = [&](uint32_t, double, double) { p.running = false; }; // clicked outside
    // The pointer off the panel (over the screen behind it): a hot edge's or corner's panel goes once
    // the pointer has been on it, or (a corner's) once it is well away from the corner that opened it
    backdrop.on_motion = [&](double x, double y) {
        if (!edge_panel && hover_corner.empty()) return;
        if (edge_entered) { p.running = false; return; }
        if (hover_corner.empty()) { // never on it (the edge was touched above or below it): gone once away from the edge
            if ((side_right ? back_w - x : x) > 60) p.running = false;
            return;
        }
        const double cx = hover_corner.find("right") != std::string::npos ? back_w : 0;
        const double cy = hover_corner.find("bottom") != std::string::npos ? back_h : 0;
        if (std::hypot(x - cx, y - cy) > 150) p.running = false;
    };
    surf.on_keyboard_leave = [&] { p.running = false; };
    // the side drawer goes as soon as the pointer leaves it (onto the desktop, or off the panel)
    surf.on_leave = [&] {
        if (edge_panel && edge_entered) p.running = false;
    };
    // Alt + Tab: letting go of Alt picks the highlighted window. Started with Alt already up
    // (a very quick tap), it goes straight back to the previous window.
    surf.on_modifiers = [&](bool alt) {
        if (p.mode != Mode::Windows || alt || rows.empty() || !p.running) return;
        activate(selected);
        p.running = false;
    };
    if (p.mode == Mode::Windows && rows.size() > 1) selected = back ? (int)rows.size() - 1 : 1; // the previous window
    surf.on_closed         = [&] { p.running = false; };

    // Icons for the rows on screen are fetched as they're drawn. The rest are prepared one at
    // a time whenever there is nothing else to do, so scrolling or searching never has to
    // wait for an icon to be found and drawn the first time it is ever shown.
    size_t warm = 0;
    int    rechecks = 0;

    while (p.running) {
        if (p.mode == Mode::Agent && p.agent_fd < 0) agent_watch(p);
        client.before_poll();
        const bool idle_work = (p.mode == Mode::Apps && warm < p.apps.size()) || (thumbs && thumbs->pending()) || (covers && covers->pending()) || (discs && discs->pending());
        pollfd fds[5] = {{client.fd(), POLLIN, 0}, {client.repeat_fd(), POLLIN, 0}, {sig_fd, POLLIN, 0}, {p.audio.fd(), POLLIN, 0},
                         {p.agent_fd, POLLIN, 0}}; // (-1, ignored, until the Claude panel is used)
        int wait = p.recheck_ms > 0 && rechecks < 20 ? p.recheck_ms : -1;
        if (p.live_ms > 0 && (wait < 0 || p.live_ms < wait)) wait = p.live_ms;
        int n = poll(fds, 5, idle_work ? 0 : wait);
        if (n < 0 && errno != EINTR) break;
        client.after_poll(fds[0].revents & POLLIN);
        if (fds[0].revents & (POLLERR | POLLHUP)) break;
        if (fds[1].revents & POLLIN) client.on_repeat_timer();
        if (fds[2].revents & POLLIN) {
            signalfd_siginfo si;
            while (read(sig_fd, &si, sizeof si) == sizeof si) {
                if (si.ssi_signo == SIGUSR1) move(1);
                else if (si.ssi_signo == SIGUSR2) move(-1);
                else p.running = false;
            }
        }
        if (fds[3].revents) p.audio.dispatch();
        if (fds[4].revents & POLLIN) { // the agent wrote more of its answer (or finished)
            if (agent_change_matters(p.agent_fd) && p.mode == Mode::Agent) { p.rebuild(); refresh(); full_redraw(); }
        }
        if (p.audio_changed && dragging < 0) { // something else changed the volume or the devices
            p.audio_changed = false;
            if (p.mode == Mode::Audio) { p.rebuild(); refresh(); full_redraw(); }
        }
        if (n == 0 && !idle_work && p.live_ms > 0 && p.recheck_ms <= 0 && dragging < 0) { // live readings: the next one (not mid-drag)
            p.rebuild();
            refresh();
            full_redraw();
        }
        if (n == 0 && !idle_work && p.recheck_ms > 0) { // rows were waiting on something: see if it has arrived
            p.recheck_ms = 0;
            rechecks++;
            p.rebuild();
            refresh();
            full_redraw();
        }
        if (n == 0 && thumbs && thumbs->pending()) {
            thumbs->make_one();
            full_redraw();
        } else if (n == 0 && discs && discs->pending()) {
            discs->make_one();
            full_redraw();
        } else if (n == 0 && covers && covers->pending()) {
            covers->make_one();
            full_redraw();
        } else if (n == 0 && idle_work) {
            bool known = false;
            const std::string& name = p.apps[warm++].icon;
            icons.peek(name, known);
            if (!known) icons.get(name);
        }
    }
    if (on_close) { // gone from the screen first, and Hyprland has heard, then act
        surf.close();
        backdrop.close();
        wl_display_roundtrip(client.display);
        on_close();
    }
    remove_pidfile();
    agent_panel_left(p);
    if (p.mode == Mode::Dmenu) {
        if (!p.dmenu_chosen) return 1;
        printf("%s\n", p.dmenu_choice.c_str());
    }
    return 0;
}
