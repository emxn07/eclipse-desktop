// eclipsed: a small Wayland shell for Hyprland.
// One process draws the bar, the wallpaper and its clock on every monitor, and shows
// notifications. It sleeps in poll() and wakes only when something happens: the compositor,
// PipeWire, D-Bus or a keybind has news, or a clock is about to show a different minute.

#include <linux/input-event-codes.h>
#include <poll.h>
#include <signal.h>
#include <sys/inotify.h>
#include <set>
#include <malloc.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <memory>
#include <sstream>
#include <vector>

#include <nlohmann/json.hpp>

#include "audio.hpp"
#include "backlight.hpp"
#include "bar.hpp"
#include "agenda.hpp"
#include "forecast.hpp"
#include "routines.hpp"
#include "privacy.hpp"
#include "client.hpp"
#include "config.hpp"
#include "deskclock.hpp"
#include "deskwidgets.hpp"
#include "dock.hpp"
#include "hypr.hpp"
#include "icons.hpp"
#include "ipc.hpp"
#include "notify.hpp"
#include "osd.hpp"
#include "tooltip.hpp"
#include "session.hpp"
#include "status.hpp"
#include "sysinfo.hpp"
#include "util.hpp"
#include "visualizer.hpp"
#include "wallpaper.hpp"
#include "wifi.hpp"

namespace {

std::string clock_text() {
    char   buf[64];
    time_t t = time(nullptr);
    tm     lt;
    localtime_r(&t, &lt);
    strftime(buf, sizeof buf, config().clock_format.c_str(), &lt);
    return buf;
}

bool wallpaper_enabled() {
    const auto& w = config().wallpaper;
    return !w.empty() && w != "none";
}
bool desk_clock_enabled() { return config().desk_clock != "off"; }

// Does this strftime format change every second?
bool shows_seconds(const std::string& f) {
    for (const char* code : {"%S", "%T", "%s", "%c", "%X", "%r", "%+"})
        if (f.find(code) != std::string::npos) return true;
    return false;
}

bool on_bar(const char* widget) {
    const auto& c = config();
    std::string all = c.bar_left + " " + c.bar_center + " " + c.bar_right;
    for (auto& [key, widgets] : c.bar_on) all += " " + widgets; // screens with bars of their own
    std::istringstream in(all);
    for (std::string w; in >> w;)
        if (w == widget) return true;
    return false;
}

// Wake exactly when a clock needs to show something new: the next minute, or the next
// second if a format has seconds in it. On the wall clock, so it survives suspend and
// a changed time (the timer is cancelled and we simply set it again).
void arm_clock(int fd) {
    const bool seconds = shows_seconds(config().clock_format) ||
                         (desk_clock_enabled() && (shows_seconds(config().desk_clock_format) || shows_seconds(config().desk_clock_date)));
    timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    itimerspec ts{};
    ts.it_value.tv_sec = seconds ? now.tv_sec + 1 : now.tv_sec - now.tv_sec % 60 + 60;
    timerfd_settime(fd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &ts, nullptr);
}

// CPU and memory are the only things that have to be sampled; do it every 2 s while
// either is on the bar, and otherwise just look in on the slow sysfs readings.
void arm_sampler(int fd) {
    itimerspec ts{};
    ts.it_interval.tv_sec = on_bar("cpu") || on_bar("memory") ? 2 : 10;
    ts.it_value.tv_sec    = ts.it_interval.tv_sec;
    timerfd_settime(fd, 0, &ts, nullptr);
}

long now_ms() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}

// Watch the folder (editors save by renaming a new file over the old one).
int watch_config() {
    std::string     dir = std::filesystem::path(Config::path()).parent_path();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    int fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (fd >= 0 && inotify_add_watch(fd, dir.c_str(), IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

bool config_touched(int fd) {
    alignas(inotify_event) char buf[4096];
    bool    hit = false;
    ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        for (char* p = buf; p < buf + n;) {
            auto* ev = reinterpret_cast<inotify_event*>(p);
            if (ev->len && !strcmp(ev->name, "eclipse.conf")) hit = true;
            p += sizeof(inotify_event) + ev->len;
        }
    }
    return hit;
}

const char* volume_icon(const Audio::State& v) {
    return v.muted ? icon::vol_mute : v.percent > 60 ? icon::vol_hi : v.percent > 25 ? icon::vol_mid : icon::vol_lo;
}

constexpr const char* HELP =
    "volume up|down [N] | set N | mute | get      speakers (shows the popup)\n"
    "mic up|down [N] | set N | mute | get         microphone\n"
    "brightness up|down [N] | set N | get         the laptop screen (shows the popup)\n"
    "osd volume|brightness|mic                    show a popup with the current level\n"
    "dnd on|off|toggle|status                     Do Not Disturb\n"
    "notifications dismiss|clear|invoke [ACTION]  close popups / empty the history / act on the newest\n"
    "refresh                                      re-read brightness, network and battery now\n"
    "reload                                       re-read eclipse.conf\n"
    "launch [panel flags]                         open the launcher or a panel (see eclipse-launch --help)\n"
    "theme [NAME] | theme-mode dark|light|toggle  colours (no argument: say what is set)\n"
    "screenshot area|screen|window|annotate       take one: copied, saved, and shown with buttons\n"
    "claude [PROMPT]                              open Claude Code in claude_folder\n"
    "get KEY | set KEY VALUE | unset KEY          read or change one eclipse.conf setting (not ones that run commands)\n"
    "agent status                                 what the agent (eclipse-agent, ? in the launcher) is doing\n"
    "lock                                         lock the screen\n"
    "timer [start [MIN]|pause|toggle|reset|stopwatch|pomodoro|status]   the timer, stopwatch and pomodoro (desk_timer shows it)\n"
    "media play-pause|next|previous|stop   the music the bar shows (the media keys)\n"
    "awake on|off|toggle|status                   stay awake: no locking, screen-off or suspend when idle\n"
    "bar show|hide|toggle|status                  the bar (hidden: gone from every screen until shown again)\n"
    "lock-keys                                    look at Caps Lock again (Hyprland's Caps Lock key runs this)\n"
    "custom NAME                                  run your custom.NAME widget's command again now\n"
    "memory                                       heap in use and held (to tell a leak from the allocator keeping memory)\n"
    "privacy                                      what is using the microphone, a camera or the screen\n"
    "weather [refresh]                            the weather the bar shows (refresh: fetch it now)\n"
    "calendar [today|week|refresh]                today's, this week's, or the next event (refresh: fetch)\n"
    "ping | quit";

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        printf("eclipsed: bar, wallpaper, desktop clock and notifications for Hyprland\n\n"
               "Settings: ~/.config/eclipse/eclipse.conf (applied as soon as you save it)\n\n"
               "Control it with eclipse-msg:\n%s\n\n"
               "Signals still work too: SIGUSR1 refresh, SIGUSR2 reload, SIGRTMIN+1 dismiss popups,\n"
               "+2 toggle Do Not Disturb, +3 clear history, +4 / +5 volume / brightness popup.\n",
               HELP);
        return 0;
    }
    util::ensure_path();
    config().load();

    ipc::Server ipc_server;
    bool        already = false;
    if (!ipc_server.listen(&already)) {
        if (already) {
            fprintf(stderr, "eclipsed is already running (eclipse-msg quit stops it)\n");
            return 0;
        }
        fprintf(stderr, "eclipse: can't create %s; eclipse-msg won't work\n", ipc::socket_path().c_str());
    }

    // Signals arrive as readable events instead of interrupting us.
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGUSR1);
    sigaddset(&mask, SIGUSR2);
    for (int i = 1; i <= 5; i++) sigaddset(&mask, SIGRTMIN + i);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    int sig_fd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    signal(SIGPIPE, SIG_IGN);

    Client   client;
    SysInfo  sys;
    Status   status;
    Hypr     hypr;
    Audio    audio;
    BarState state;
    state.hypr   = &hypr;
    state.status = &status;
    state.sys    = &sys;
    state.audio  = &audio;

    std::vector<std::unique_ptr<Bar>>       bars;
    std::vector<std::unique_ptr<Wallpaper>> walls;
    // A changed wallpaper fades in over the old one (Hyprland animates it); the old ones are
    // kept until it has, then let go
    std::vector<std::unique_ptr<Wallpaper>> old_walls;
    bool export_after_fade = false; // the wallpaper's colours reached the shell mid-fade; the rest follows after
    int wall_fade_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    std::vector<std::unique_ptr<DeskClock>> clocks;
    std::vector<std::unique_ptr<DeskMedia>>    media_cards;
    Visualizer                                 viz;
    state.viz = &viz;
    viz.on_frame = [&] {
        for (auto& b : bars) b->redraw_visualizer();
        for (auto& c : media_cards) c->levels(viz.running() ? &viz.levels() : nullptr);
    };
    // cava runs only while something plays and something shows its bars
    auto want_viz = [&] {
        const bool shown = on_bar("visualizer") || (config().desk_media != "off" && config().visualizer != "off");
        viz.want(config().visualizer != "off" && shown && state.media.ok && state.media.playing);
        if (!viz.running())
            for (auto& c : media_cards) c->levels(nullptr);
        for (auto& b : bars) b->redraw(); // make room for the widget, or take it away
    };
    std::vector<std::unique_ptr<DeskCalendar>> calendars;
    std::vector<std::unique_ptr<DeskAnalog>>   analogs;
    std::vector<std::unique_ptr<DeskWeather>>  weather_cards;
    std::vector<std::unique_ptr<DeskBattery>>  battery_cards;
    std::vector<std::unique_ptr<DeskUsage>>    usages;
    std::vector<std::unique_ptr<DeskTimer>>    timer_cards;
    std::vector<std::unique_ptr<Dock>>         docks;
    Timer timer; // the timer, stopwatch and pomodoro: kept here, so they run whatever is open
    // side_drawer: an invisible strip one pixel wide along that edge of each screen; the pointer
    // arriving on it slides out the side drawer (eclipse-launch --side)
    struct Edge {
        Output*                       output;
        std::unique_ptr<LayerSurface> surface;
        bool                          inside = false;
        double                        opened = -10; // when it last opened the drawer (seconds)
    };
    std::vector<std::unique_ptr<Edge>> edges;
    // `eclipse-msg bar hide`: the bars are destroyed, not just made invisible, so windows get
    // the space back and the surfaces' memory is freed. Until restart or `bar show`.
    bool bar_hidden = false;
    auto add_bar    = [&](Output* o) {
        if (!bar_hidden && config().bar_shown_on(o->name)) bars.push_back(std::make_unique<Bar>(client, o, state));
    };
    auto redraw_all = [&] {
        for (auto& b : bars) b->redraw();
    };
    // bar_autohide: a moment after the pointer leaves a bar, it goes back to the edge (a pointer
    // that comes straight back in the meantime keeps it out)
    int autohide_fd     = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    state.autohide_soon = [&] {
        itimerspec ts{};
        ts.it_value.tv_nsec = 600 * 1000000L;
        timerfd_settime(autohide_fd, 0, &ts, nullptr);
    };

    // The clock on an output takes its colours from the wallpaper on the same output.
    auto link_clock = [&](Output* o) {
        DeskClock* clock = nullptr;
        Wallpaper* wall  = nullptr;
        for (auto& c : clocks) if (c->output() == o) clock = c.get();
        for (auto& w : walls) if (w->output() == o) wall = w.get();
        if (!clock) return;
        if (wall && wall->thumb().ok()) clock->set_backdrop(&wall->thumb(), wall->width(), wall->height());
        else clock->set_backdrop(nullptr, 0, 0);
    };
    // The shell's colours, carried to Hyprland, the terminal and apps (theme.hpp). Hyprland
    // re-reads its config only when its colours really changed.
    auto export_theme = [&] {
        // Hyprland's colours change live (eval), not through a config reload: a reload re-applies
        // everything and showed as a stutter after a wallpaper change
        if (theme::export_desktop() && hypr.available()) hypr.request("eval " + theme::hyprland_colors());
    };
    // The desktop cards are drawn in the theme's colours: a new look (light/dark, theme, accent,
    // font...) means drawing them again. Set below, once add_cards exists.
    std::function<void()> remake_cards;
    // The login animation: for the screens there when eclipsed starts (not after a crash, nor a
    // monitor plugged in later)
    const bool   intro_wanted = config().login_animation != "off" && !getenv("ECLIPSE_RESTARTED");
    const double started_at   = [] { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }();
    auto add_wallpaper = [&, intro_wanted, started_at](Output* o, bool changed = false) { // changed: show it with the transition
        timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        const bool intro = !changed && intro_wanted && now.tv_sec + now.tv_nsec / 1e9 - started_at < 5;
        walls.push_back(std::make_unique<Wallpaper>(client, o, changed ? config().wallpaper_transition : intro ? "intro" : ""));
        walls.back()->on_click = [&, o](uint32_t b, double x, double y) { // right-click on the desktop: its menu, there
            if (b != BTN_RIGHT || !state.launch) return;
            state.launch({"--desktop-menu", "--at", std::to_string((int)x), "--at-y", std::to_string((int)y), "--output", o->name});
        };
        walls.back()->on_loaded = [&, o] {
            link_clock(o);
            // The wallpaper's colour, for themes that follow it. Worked out here, once per
            // wallpaper, from the thumbnail we already have; saved for the other programs.
            for (auto& w : walls)
                if (w->output() == o && w->thumb().ok()) theme::save_wallpaper_accent(image::accent(w->thumb()));
            if (config().theme == "wallpaper" || config().accent == "wallpaper") {
                theme::apply();
                redraw_all();
                if (remake_cards) remake_cards(); // the accent came from this picture
                // Hyprland's colours (a config reload) and the apps' palette wait until a
                // crossfade is over: a reload in the middle of it made the change stutter
                if (old_walls.empty()) export_theme();
                else export_after_fade = true;
            }
        };
    };
    auto add_clock = [&](Output* o) {
        clocks.push_back(std::make_unique<DeskClock>(client, o));
        link_clock(o);
    };

    auto add_cards = [&](Output* o) {
        if (config().desk_media != "off") {
            media_cards.push_back(std::make_unique<DeskMedia>(client, o, &status));
            media_cards.back()->show(state.media);
        }
        if (config().desk_calendar != "off") calendars.push_back(std::make_unique<DeskCalendar>(client, o));
        if (config().desk_analog == "on") analogs.push_back(std::make_unique<DeskAnalog>(client, o));
        if (config().desk_weather == "on") {
            weather_cards.push_back(std::make_unique<DeskWeather>(client, o));
            weather_cards.back()->update(state.weather);
        }
        if (config().desk_timer == "on") timer_cards.push_back(std::make_unique<DeskTimer>(client, o, timer));
        if (config().desk_battery == "on") {
            battery_cards.push_back(std::make_unique<DeskBattery>(client, o));
            battery_cards.back()->update(state.bat);
        }
        if (config().dock != "off") {
            docks.push_back(std::make_unique<Dock>(client, o, hypr));
            docks.back()->autohide_soon = state.autohide_soon;
            docks.back()->menu = [&, o](const std::string& name, int x, int dock_w) { // its menu, over its icon
                int sw = 0, sh = 0;
                if (!state.launch || !desk::screen_size(o->name, sw, sh)) return;
                const int at = (sw - dock_w) / 2 + x;
                state.launch({"--desktop-menu", "--at", std::to_string(at - 110), "--at-y", std::to_string(sh - 90), "--output", o->name, "--widget", "dock:" + name});
            };
        }
        if (config().desk_usage == "on") {
            usages.push_back(std::make_unique<DeskUsage>(client, o));
            usages.back()->update(state.cpu, state.mem_used, state.mem_total);
        }
    };
    // Hot edges and corners (side_drawer, edge_left / edge_right, corner_*): invisible strips one
    // pixel wide along an edge (under the bar), or 2 x 2 spots in the corners (over everything).
    // The pointer arriving opens the panel; not again within a second, not over a fullscreen window.
    auto panel_args = [](const std::string& what) -> std::vector<std::string> {
        if (what == "launcher") return {};
        if (what == "side" || what == "control" || what == "notifications" || what == "dashboard" || what == "windows" ||
            what == "wallpaper" || what == "power" || what == "settings")
            return {"--" + what};
        return {"-"}; // (off, or not a panel: nothing)
    };
    auto fullscreen_on = [&](Output* o) {
        if (!hypr.available()) return false;
        hypr.refresh();
        int active = 0;
        for (auto& m : hypr.monitors)
            if (m.name == o->name) active = m.active_ws;
        for (auto& w : hypr.workspaces)
            if (w.id == active) return w.fullscreen;
        return false;
    };
    auto add_hot = [&](Output* o, uint32_t anchor, bool corner, const std::string& what, const std::vector<std::string>& extra) {
        auto args = panel_args(what);
        if (!args.empty() && args[0] == "-") return;
        LayerSurface::Config cfg;
        cfg.layer     = corner ? ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY : ZWLR_LAYER_SHELL_V1_LAYER_TOP;
        cfg.anchor    = anchor;
        cfg.width     = corner ? 2 : 1;
        cfg.height    = corner ? 2 : 0;
        cfg.exclusive = corner ? -1 : 0; // a corner is the screen's own; an edge starts under the bar
        if (!corner) cfg.margin_top = cfg.margin_bottom = 80; // short of the corners: on the way to one, the pointer brushes the edge
        cfg.ns        = "eclipse-edge";
        cfg.output    = o;
        auto e        = std::make_unique<Edge>();
        e->output     = o;
        e->surface    = std::make_unique<LayerSurface>(client, cfg);
        Edge* ep      = e.get();
        args.insert(args.end(), extra.begin(), extra.end());
        args.insert(args.end(), {"--output", o->name});
        e->surface->on_draw   = [](cairo_t*, int, int) {}; // nothing to see
        e->surface->on_motion = [&, ep, args](double, double) {
            if (ep->inside) return;
            ep->inside = true;
            timespec t;
            clock_gettime(CLOCK_MONOTONIC, &t);
            const double now = t.tv_sec + t.tv_nsec / 1e9;
            if (now - ep->opened < 1.0) return; // just closed it with the pointer still here: not straight back
            if (fullscreen_on(ep->output)) return; // a game or a video: leave it be
            ep->opened = now;
            if (state.launch) state.launch(args);
        };
        e->surface->on_leave = [ep] { ep->inside = false; };
        edges.push_back(std::move(e));
    };
    auto add_edge = [&](Output* o) {
        const auto& c = config();
        using A = uint32_t;
        const A T = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP, B = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM,
                L = ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, R = ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
        const std::string left  = c.side_drawer == "left" ? "side" : c.edge_left;
        const std::string right = c.side_drawer == "right" ? "side" : c.edge_right;
        add_hot(o, T | B | L, false, left, left == "side" ? std::vector<std::string>{} : std::vector<std::string>{"--edge", "left"});
        add_hot(o, T | B | R, false, right, right == "side" ? std::vector<std::string>{} : std::vector<std::string>{"--edge", "right"});
        int sw = 0, sh = 0; // the top corners hang their panel under the bar at that end
        if (desk::screen_size) desk::screen_size(o->name, sw, sh);
        // (--hover: the panel goes when the pointer moves away from it, or from the corner)
        add_hot(o, T | L, true, c.corner_top_left, {"--at", "0", "--hover", "top-left"});
        add_hot(o, T | R, true, c.corner_top_right,
                sw > 0 ? std::vector<std::string>{"--at", std::to_string(sw), "--hover", "top-right"} : std::vector<std::string>{"--hover", "top-right"});
        add_hot(o, B | L, true, c.corner_bottom_left, {"--hover", "bottom-left"});
        add_hot(o, B | R, true, c.corner_bottom_right, {"--hover", "bottom-right"});
    };
    // cards dragged with the pointer: the screen's size, and keeping where they were put
    std::map<std::string, std::string> placed_by_hand; // positions eclipsed itself just wrote
    desk::screen_size = [&](const std::string& output, int& w, int& h) {
        if (!hypr.available()) return false;
        hypr.refresh();
        for (auto& m : hypr.monitors)
            if (m.name == output && m.width > 0) { w = m.width, h = m.height; return true; }
        return false;
    };
    desk::menu = [&](Output* o, const std::string& key, int x, int y) {
        if (state.launch) state.launch({"--desktop-menu", "--at", std::to_string(x), "--at-y", std::to_string(y), "--output", o->name, "--widget", key});
    };
    desk::save_position = [&](const std::string& key, const std::string& value) {
        placed_by_hand[key] = value;
        config_set(key, value);
    };
    remake_cards = [&] {
        media_cards.clear();
        calendars.clear();
        analogs.clear();
        weather_cards.clear();
        battery_cards.clear();
        usages.clear();
        timer_cards.clear();
        docks.clear();
        for (auto& o : client.outputs)
            if (o->ready) add_cards(o.get());
    };
    client.on_output_ready = [&](Output* o) {
        if (wallpaper_enabled()) add_wallpaper(o);
        add_bar(o);
        add_edge(o);
        if (desk_clock_enabled()) add_clock(o);
        add_cards(o);
    };
    client.on_output_removed = [&](Output* o) {
        std::erase_if(bars, [o](auto& b) { return b->output() == o; });
        std::erase_if(clocks, [o](auto& c) { return c->output() == o; });
        std::erase_if(media_cards, [o](auto& c) { return c->output() == o; });
        std::erase_if(calendars, [o](auto& c) { return c->output() == o; });
        std::erase_if(analogs, [o](auto& c) { return c->output() == o; });
        std::erase_if(weather_cards, [o](auto& c) { return c->output() == o; });
        std::erase_if(battery_cards, [o](auto& c) { return c->output() == o; });
        std::erase_if(usages, [o](auto& c) { return c->output() == o; });
        std::erase_if(timer_cards, [o](auto& c) { return c->output() == o; });
        std::erase_if(docks, [o](auto& d) { return d->output() == o; });
        std::erase_if(edges, [o](auto& e) { return e->output == o; });
        std::erase_if(walls, [o](auto& w) { return w->output() == o; });
        std::erase_if(old_walls, [o](auto& w) { return w->output() == o; });
    };

    if (!client.connect()) return 1;
    hypr.connect();
    status.watch();

    Notifier notifier(client);
    notifier.start();
    notifier.on_change = redraw_all;
    state.timer     = &timer;
    timer.on_change = [&] {
        for (auto& t : timer_cards) t->redraw();
        if (on_bar("focus")) redraw_all(); // the bar's focus widget: once a second while it runs
    };
    timer.on_alarm = [&](const std::string& summary, const std::string& body) { // a period ended: say so, and ring
        notifier.post("Timer", summary, body, 10000);
        const char* sound = "/usr/share/sounds/freedesktop/stereo/alarm-clock-elapsed.oga";
        if (access(sound, R_OK) == 0) util::spawn(std::string("pw-play ") + sound);
    };
    bool last_dnd      = false;
    state.notes        = &notifier;
    Osd     osd(client);
    Tooltip tooltip(client);
    state.tooltip = [&](Output* o, int x, const std::string& text) { tooltip.want(o, x, text); };

    // ---------------------------------------------------------------- leaving the PC alone
    Session session(client, status.system_bus());
    bool    told_unverified = false;
    session.is_locked = [&] { return hypr.request("locked").rfind("true", 0) == 0; };
    auto start_lock = [&](double grace) -> bool {
        if (session.is_locked()) return true;
        if (!lock_verified()) { // see config.hpp: never lock by ourselves with a password path nobody has tried
            if (!told_unverified)
                notifier.post("Eclipse", "The screen wasn't locked automatically",
                              "Automatic locking switches itself on once the lock screen has accepted your password. "
                              "Press SUPER + L and unlock once, or run eclipse-lock --check in a terminal.",
                              0);
            told_unverified = true;
            return false;
        }
        util::spawn(grace > 0 ? "eclipse-lock --grace " + std::to_string((int)grace) : "eclipse-lock");
        return true;
    };
    session.lock      = [&] { return start_lock(0); };                      // SUPER + L, loginctl, before sleep
    session.idle_lock = [&] { return start_lock(config().lock_grace); };   // idle: a key in the first seconds unlocks
    session.screens = [&](bool on) {
        hypr.request(std::string("dispatch hl.dsp.dpms({ action = \"") + (on ? "on" : "off") + "\" })");
    };
    session.suspend = [&] { util::spawn(config().idle_suspend_command); };
    auto configure_session = [&] {
        const auto& c = config();
        session.configure(minutes(c.idle_lock), minutes(c.idle_screen_off), minutes(c.idle_suspend), c.lock_before_sleep != "off");
    };
    configure_session();
    state.toggle_awake = [&] {
        session.set_awake(!session.awake());
        state.awake = session.awake();
        redraw_all();
    };

    // ---------------------------------------------------------------- tray
    // Only while the widget is on the bar. Being the tray without showing one would be
    // worse than not being one: apps "minimise to tray" and then can't be found.
    std::unique_ptr<Tray> tray;
    auto configure_tray = [&] {
        const bool want = on_bar("tray");
        if (want && !tray) {
            int scale = 1;
            for (auto& o : client.outputs) scale = std::max(scale, o->scale);
            tray            = std::make_unique<Tray>(status.user_bus(), 18 * scale);
            tray->on_change = redraw_all;
        } else if (!want && tray) {
            tray.reset();
        }
        state.tray = tray && tray->running() ? tray.get() : nullptr;
    };
    configure_tray();

    // ---------------------------------------------------------------- taskbar
    std::unique_ptr<Taskbar> taskbar;
    auto configure_taskbar = [&] {
        const bool want   = on_bar("taskbar");
        hypr.want_windows = want || config().dock != "off"; // the dock shows which apps run
        if (hypr.want_windows && hypr.windows.empty()) hypr.refresh();
        if (want && !taskbar) {
            int scale = 1;
            for (auto& o : client.outputs) scale = std::max(scale, o->scale);
            taskbar = std::make_unique<Taskbar>(hypr, 18 * scale);
            hypr.refresh();
        } else if (!want) {
            taskbar.reset();
            hypr.windows.clear();
        }
        state.taskbar = taskbar.get();
    };
    // The claude widget draws the eclipse-agent app's logo (only while it is on a bar)
    std::unique_ptr<Icons> agent_icons;
    auto configure_agent_icon = [&] {
        if (!on_bar("claude")) {
            agent_icons.reset();
            state.agent_icon = nullptr;
            return;
        }
        if (!agent_icons) {
            int scale = 1;
            for (auto& o : client.outputs) scale = std::max(scale, o->scale);
            agent_icons = std::make_unique<Icons>(18 * scale);
        }
        state.agent_icon = agent_icons->get("eclipse-agent");
    };
    configure_taskbar();
    configure_agent_icon();

    // ---------------------------------------------------------------- recording indicator
    CameraWatch camera;
    state.camera_apps = camera.apps();
    audio.on_change = [&] {
        auto v  = audio.output();
        auto pr = audio.privacy();
        if (v == state.vol && pr == state.privacy) return;
        state.vol     = v;
        state.privacy = pr;
        redraw_all();
    };

    // ---------------------------------------------------------------- Caps Lock
    // Hyprland announces nothing when Caps Lock changes; its key runs `eclipse-msg lock-keys`
    // (binds.lua), and then we ask Hyprland about each keyboard.
    auto read_caps = [&] {
        bool on = false;
        try {
            for (auto& k : nlohmann::json::parse(hypr.request("j/devices")).value("keyboards", nlohmann::json::array()))
                on |= k.value("capsLock", false);
        } catch (...) {
        }
        if (on == state.caps_lock) return false;
        state.caps_lock = on;
        return true;
    };
    read_caps();

    // ---------------------------------------------------------------- weather
    Forecast forecast;
    auto     show_weather = [&] {
        state.weather         = forecast.report();
        state.weather_problem = forecast.problem();
        for (auto& c : weather_cards) c->update(state.weather);
    };
    // fetched while something shows it: the bar's widget or the desktop card
    auto weather_wanted = [&] { return on_bar("weather") || config().desk_weather == "on"; };
    forecast.configure(weather_wanted());
    show_weather();

    // ---------------------------------------------------------------- your own widgets
    Custom custom;
    state.custom = &custom;
    custom.configure();

    // ---------------------------------------------------------------- calendars
    Agenda agenda;
    agenda.remind = [&](const std::string& summary, const std::string& body) {
        notifier.post("Calendar", summary, body, 0); // stays until dismissed
        notifier.record("Calendar", summary, body);  // and kept, in case it was missed
    };
    agenda.configure();
    state.next_event = agenda.next();
    time_t   locked_since = 0;
    Routines routines;
    audio.connect();

    // Started again by eclipse-shell after a crash: say so, and where to look
    if (const char* status = getenv("ECLIPSE_RESTARTED"); status && *status) {
        const int code = atoi(status);
        notifier.post("Eclipse", "Eclipse restarted after a crash",
                      std::string(code > 128 ? "It stopped on signal " + std::to_string(code - 128) : "It exited with status " + std::to_string(code)) +
                          ". What it said is in ~/.local/state/eclipse/eclipsed.log.old",
                      10000);
        unsetenv("ECLIPSE_RESTARTED"); // not for the programs it starts
    }

    // First login: say hello and point at the essentials
    std::string welcomed = std::filesystem::path(Config::path()).parent_path() / ".welcomed";
    if (!std::filesystem::exists(welcomed)) {
        notifier.post("Eclipse", "Welcome to Eclipse",
                      "Tap the SUPER (Windows) key to open apps. Click anything on the bar for its menu. "
                      "SUPER + / lists every shortcut, SUPER + K opens Settings. Click to dismiss.",
                      0);
        std::ofstream(welcomed) << "shown\n";
    }

    // ---------------------------------------------------------------- readings
    // Each returns true if what the bar shows changed.
    std::string net_name; // from NetworkManager; fetched when it says something changed
    auto read_net = [&](bool ask_name) {
        auto n = sys.network();
        if (ask_name) net_name = n.up ? status.network_name() : "";
        if (n.up) n.name = net_name;
        bool changed = !(n == state.net);
        state.net    = n;
        return changed;
    };
    auto read_cpu_mem = [&] {
        int    cpu = sys.cpu_percent();
        double used, total;
        sys.memory(used, total);
        bool changed = cpu != state.cpu || (int)(used * 10) != (int)(state.mem_used * 10);
        state.cpu = cpu, state.mem_used = used, state.mem_total = total;
        return changed;
    };
    auto read_media = [&] {
        auto m = status.media();
        bool changed = !(m == state.media);
        state.media  = m;
        if (changed) {
            for (auto& c : media_cards) c->show(m);
            want_viz();
        }
        return changed;
    };
    // A switch flipped (by the bar, a panel, a key or another program): say so on screen.
    // Only for changes after start-up, and only when the state really changed.
    bool started = false;
    auto announce = [&](const char* icon, const std::string& what, bool on) {
        if (started) osd.show_text(icon, what + (on ? " on" : " off"), !on);
    };
    Wifi wifi(status.system_bus());
    bool wifi_on = wifi.available() && wifi.enabled();
    auto read_radio = [&] {
        if (!wifi.available()) return;
        const bool on = wifi.enabled();
        if (on != wifi_on) announce(on ? icon::wifi[3] : icon::wifi_off, "Wi-Fi", on);
        wifi_on = on;
    };
    // Do Not Disturb, however it was switched
    notifier.on_change = [&] {
        redraw_all();
        if (notifier.dnd() != last_dnd) {
            last_dnd = notifier.dnd();
            announce(last_dnd ? icon::bell_off : icon::bell, "Do Not Disturb", last_dnd);
        }
    };
    state.toggle_awake = [&] {
        session.set_awake(!session.awake());
        state.awake = session.awake();
        announce(icon::sleep, "Stay awake", state.awake);
        redraw_all();
    };
    auto read_bluetooth = [&] {
        auto b = status.bluetooth();
        if (b.ok && state.bt.ok && b.powered != state.bt.powered) announce(b.powered ? icon::bt : icon::bt_off, "Bluetooth", b.powered);
        bool changed = !(b == state.bt);
        state.bt     = b;
        return changed;
    };
    auto read_brightness = [&] { // one tiny file
        auto b = backlight::read();
        bool changed = !(b == state.bright);
        state.bright = b;
        return changed;
    };
    // UPower announces battery changes. Only without it do we read the kernel's files
    // ourselves, and then rarely: each read can hold the bar up for ~17 ms.
    bool upower = false;
    auto read_battery = [&] {
        SysInfo::Battery bat;
        if (auto u = status.battery(); u.ok) {
            upower = true;
            bat    = {true, u.percent, u.charging, u.plugged, u.seconds > 0 ? (u.seconds + 150) / 300 * 5 : 0};
        } else {
            upower = false;
            bat    = sys.battery();
        }
        bool changed = !(bat == state.bat);
        state.bat    = bat;
        for (auto& c : battery_cards) c->update(bat);
        return changed;
    };
    // D-Bus told us something moved: fetch just those readings again.
    auto apply_status = [&](unsigned what) {
        bool changed = false;
        if (what & Status::MediaChanged) changed |= read_media();
        if (what & Status::BluetoothChanged) changed |= read_bluetooth();
        if (what & Status::NetworkChanged) {
            changed |= read_net(true);
            read_radio();
        }
        if (what & Status::BatteryChanged) changed |= read_battery();
        return changed;
    };

    // ---------------------------------------------------------------- the launcher, kept warm
    // One eclipse-launch waits with its fonts loaded (see its --standby). Opening the launcher
    // or a panel hands the request to it; a moment later the next one is started. If there
    // isn't one (switched off, a custom launcher, or two opens in quick succession) the
    // launcher is simply started the ordinary way.
    int  standby_pipe = -1;
    int  standby_fd   = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    auto standby_wanted = [] { return config().launcher_standby != "off" && config().launcher == "eclipse-launch"; };
    auto standby_soon = [&](int ms) {
        itimerspec ts{};
        ts.it_value.tv_sec  = ms / 1000;
        ts.it_value.tv_nsec = (ms % 1000) * 1000000L;
        timerfd_settime(standby_fd, 0, &ts, nullptr);
    };
    auto launch = [&](const std::vector<std::string>& args) {
        if (standby_pipe >= 0) {
            std::string line;
            for (auto& a : args) line += (line.empty() ? "" : "\t") + a;
            line += "\n";
            const bool sent = write(standby_pipe, line.data(), line.size()) == (ssize_t)line.size();
            close(standby_pipe); // it has its request (or is gone); either way this one is used up
            standby_pipe = -1;
            standby_soon(1200);
            if (sent) return;
        }
        std::string cmd = config().launcher;
        for (auto& a : args) {
            cmd += " '";
            for (char ch : a) cmd += ch == '\'' ? std::string("'\\''") : std::string(1, ch);
            cmd += "'";
        }
        util::spawn(cmd);
        if (standby_wanted()) standby_soon(1200);
    };
    state.launch = launch;
    if (standby_wanted()) standby_soon(1500); // after our own first frames

    int tick_fd  = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    int clock_fd = timerfd_create(CLOCK_REALTIME, TFD_CLOEXEC | TFD_NONBLOCK);
    int watch_fd = watch_config();

    auto update_clocks = [&] {
        std::string c = clock_text();
        if (c != state.clock) { state.clock = c; redraw_all(); }
        for (auto& d : clocks) d->tick();
        for (auto& c : calendars) c->tick();
        for (auto& a : analogs) a->tick();
        agenda.minute(); // reminders, and what's next for the clock's tooltip
        state.next_event = agenda.next();
        routines.check_minute(locked_since > 0, state.agent_busy);
        arm_clock(clock_fd);
    };

    // window_corners: applied live (conf/look.lua reads the same setting whenever Hyprland loads its config)
    auto apply_corners = [&] {
        if (hypr.available())
            hypr.request(std::string("eval hl.config({ decoration = { rounding = ") + (config().window_corners == "square" ? "0" : "10") + " } })");
    };
    auto reload_config = [&] {
        const Config old = config();
        config().load();
        const Config& now = config();
        if (now.window_corners != old.window_corners) apply_corners();
        const bool walls_changed = now.wallpaper != old.wallpaper || now.wallpaper_on != old.wallpaper_on || now.wallpaper_fill != old.wallpaper_fill;
        if (walls_changed) {
            for (auto& w : walls) old_walls.push_back(std::move(w)); // under the new ones until they have faded in
            walls.clear();
            if (wallpaper_enabled())
                for (auto& o : client.outputs)
                    if (o->ready) add_wallpaper(o.get(), true);
            itimerspec ts{};
            ts.it_value.tv_sec = 2; // Hyprland's fade, or our reveal after decoding the picture, is well within that
            timerfd_settime(wall_fade_fd, 0, &ts, nullptr);
        }
        // where the bar is and how big: surfaces can't change edges, so bars (and what keeps clear of them) are made again
        const bool bar_shape_changed = now.bar_position != old.bar_position || now.bar_style != old.bar_style ||
                                       now.bar_height != old.bar_height || now.bar_autohide != old.bar_autohide;
        const bool clock_changed = now.desk_clock != old.desk_clock || now.desk_clock_position != old.desk_clock_position ||
                                   now.desk_clock_font != old.desk_clock_font || now.desk_clock_size != old.desk_clock_size ||
                                   now.desk_clock_format != old.desk_clock_format || now.desk_clock_date != old.desk_clock_date ||
                                   now.desk_clock_color != old.desk_clock_color || now.desk_clock_style != old.desk_clock_style ||
                                   // (the digital face is drawn in the theme's colours and font)
                                   (now.desk_clock_style == "digital" && (now.theme != old.theme || now.theme_mode != old.theme_mode ||
                                                                         now.accent != old.accent || now.opacity != old.opacity ||
                                                                         now.font != old.font || now.font_size != old.font_size));
        // a card's new place: unless it is where the pointer just put it (it is there already)
        auto moved = [&](const char* key, const std::string& a, const std::string& b) {
            if (a == b) return false;
            auto it = placed_by_hand.find(key);
            return it == placed_by_hand.end() || it->second != a;
        };
        if (now.desk_media != old.desk_media || moved("desk_media_position", now.desk_media_position, old.desk_media_position) ||
            now.desk_calendar != old.desk_calendar || moved("desk_calendar_position", now.desk_calendar_position, old.desk_calendar_position) ||
            bar_shape_changed || now.desk_analog != old.desk_analog ||
            moved("desk_analog_position", now.desk_analog_position, old.desk_analog_position) || now.desk_usage != old.desk_usage ||
            moved("desk_usage_position", now.desk_usage_position, old.desk_usage_position) || now.desk_timer != old.desk_timer ||
            moved("desk_timer_position", now.desk_timer_position, old.desk_timer_position) ||
            now.desk_weather != old.desk_weather || now.desk_battery != old.desk_battery || now.desk_usage_style != old.desk_usage_style ||
            moved("desk_battery_position", now.desk_battery_position, old.desk_battery_position) || moved("desk_weather_position", now.desk_weather_position, old.desk_weather_position) ||
            now.desk_scale != old.desk_scale || // (also after a card's corner is dragged: made again at that size)
            now.dock != old.dock || now.dock_apps != old.dock_apps ||
            // a new look: they are drawn in the theme's colours and font
            now.theme != old.theme || now.theme_mode != old.theme_mode || now.accent != old.accent || now.opacity != old.opacity ||
            now.font != old.font || now.font_size != old.font_size) {
            remake_cards();
        }
        if (now.side_drawer != old.side_drawer || bar_shape_changed || now.edge_left != old.edge_left || now.edge_right != old.edge_right ||
            now.corner_top_left != old.corner_top_left || now.corner_top_right != old.corner_top_right ||
            now.corner_bottom_left != old.corner_bottom_left || now.corner_bottom_right != old.corner_bottom_right) { // its edge, or where the bar is, moved
            edges.clear();
            for (auto& o : client.outputs)
                if (o->ready) add_edge(o.get());
        }
        if (bar_shape_changed || now.bar_on != old.bar_on) {
            bars.clear(); // a layer surface can't change edges: make new ones
            for (auto& o : client.outputs)
                if (o->ready) add_bar(o.get());
        }
        if (clock_changed || walls_changed || bar_shape_changed) {
            clocks.clear();
            if (desk_clock_enabled())
                for (auto& o : client.outputs)
                    if (o->ready) add_clock(o.get());
        }
        if (now.idle_lock != old.idle_lock || now.idle_screen_off != old.idle_screen_off || now.idle_suspend != old.idle_suspend ||
            now.lock_before_sleep != old.lock_before_sleep)
            configure_session();
        if (!standby_wanted() && standby_pipe >= 0) { // switched off: let the waiting one go
            close(standby_pipe);
            standby_pipe = -1;
        } else if (standby_wanted() && standby_pipe < 0) {
            standby_soon(500);
        }
        configure_tray();
        configure_taskbar();
        configure_agent_icon();
        forecast.configure(weather_wanted());
        show_weather();
        agenda.configure();
        state.next_event = agenda.next();
        if (now.customs != old.customs) custom.configure();
        export_theme();
        if (now.theme_apps != old.theme_apps) { // point GTK and Qt at the palette, or put back what they had
            const std::string did = theme::link_apps(now.theme_apps == "on");
            if (!did.empty()) fprintf(stderr, "eclipse: theme_apps %s: %s\n", now.theme_apps.c_str(), did.c_str());
        }
        want_viz();
        arm_sampler(tick_fd);
        state.clock.clear();
        routines.reload();
        update_clocks();
        redraw_all();
    };

    auto show_volume = [&](Audio::Kind k, bool sound) {
        auto v = audio.state(k);
        if (k == Audio::Kind::Output) state.vol = v;
        if (!v.ok) return;
        if (k == Audio::Kind::Output) osd.show(volume_icon(v), v.percent, v.muted);
        else osd.show(v.muted ? icon::mic_off : icon::mic, v.percent, v.muted);
        if (sound && k == Audio::Kind::Output && !v.muted) play_volume_sound(); // hear the new level
        redraw_all();
    };
    auto show_brightness = [&] {
        state.bright = backlight::read();
        if (state.bright.ok) osd.show(icon::sun, state.bright.percent, false);
        redraw_all();
    };
    auto refresh = [&] {
        bool changed = read_brightness();
        changed |= read_battery();
        changed |= read_net(true);
        if (changed) redraw_all();
    };

    bool running = true;

    // ---------------------------------------------------------------- eclipse-msg
    // Things that take seconds (joining a network, waking a headset) are started here and
    // reported in a notification when they finish; the panel that asked has long since closed.

    auto say = [&](const std::string& summary, const std::string& body = "") { notifier.post("Eclipse", summary, body, 5000); };
    auto long_job = [&](const std::vector<std::string>& w) -> std::string {
        if (w[0] == "wifi-connect" && w.size() >= 2) {
            const std::string password = w.size() > 2 ? w[2] : "";
            for (auto& n : wifi.networks()) {
                if (n.ssid != w[1]) continue;
                wifi.connect(n, password, [&](bool ok, const std::string& ssid) {
                    if (ok) say("Connected to " + ssid);
                    else say("Couldn't connect to " + ssid, "Wrong password, or the network turned it down.");
                    if (read_net(true)) redraw_all();
                });
                return "ok";
            }
            say("Couldn't connect to " + w[1], "It isn't in range any more.");
            return "error not in range";
        }
        if (w[0] == "notifications-forget" && w.size() >= 3) { // the history panel's ×: when, title
            notifier.forget(std::atol(w[1].c_str()), w[2]);
            return "ok";
        }
        if ((w[0] == "bluetooth-connect" || w[0] == "bluetooth-disconnect") && w.size() >= 2) {
            const bool        connect = w[0] == "bluetooth-connect";
            const std::string name    = w.size() > 2 ? w[2] : "the device";
            status.bluetooth_connect(w[1], connect, [&, connect, name](bool ok) {
                if (connect) ok ? say("Connected to " + name) : say("Couldn't connect to " + name, "Is it switched on and nearby?");
                else ok ? say("Disconnected " + name) : say("Couldn't disconnect " + name);
                if (read_bluetooth()) redraw_all();
            });
            return "ok";
        }
        if (w[0] == "bluetooth-pair" && w.size() >= 2) {
            const std::string name = w.size() > 2 ? w[2] : "the device";
            say("Pairing with " + name + "…");
            status.bluetooth_pair(w[1], [&, name](const std::string& error) {
                if (error.empty()) say("Paired with " + name, "It will reconnect by itself from now on.");
                else say("Couldn't pair with " + name, error);
                if (read_bluetooth()) redraw_all();
            });
            return "ok";
        }
        return "error unknown request";
    };

    // The agent (eclipse-agent): its answers come back here as notifications. And when
    // eclipse-lock last locked, for agent_digest (what came in while you were away).
    const std::string agent_dir = util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-agent";
    // Settings that hold a command Eclipse runs: the agent's `set` can't change these.
    auto runs_a_command = [](const std::string& key) {
        static const std::set<std::string> keys = {"terminal", "editor", "launcher", "claude", "system_monitor", "network",
                                                   "bluetooth", "audio", "power_menu", "idle_suspend_command"};
        return keys.count(key) || key.rfind("custom.", 0) == 0 || key.rfind("calendar.", 0) == 0;
    };

    auto command = [&](const std::string& line) -> std::string {
        if (line.find('\t') != std::string::npos) { // from a panel: arguments may contain spaces
            std::vector<std::string> parts;
            for (size_t a = 0; a <= line.size();) {
                size_t b = line.find('\t', a);
                if (b == std::string::npos) b = line.size();
                parts.push_back(line.substr(a, b - a));
                a = b + 1;
            }
            return long_job(parts);
        }
        std::istringstream       in(line);
        std::vector<std::string> w;
        for (std::string x; in >> x;) w.push_back(x);
        if (w.empty()) return "error empty command";
        auto arg = [&](size_t i) { return i < w.size() ? w[i] : std::string(); };
        auto num = [&](size_t i, int fallback) {
            try { return i < w.size() ? std::stoi(w[i]) : fallback; } catch (...) { return fallback; }
        };

        if (w[0] == "ping") return "ok";
        if (w[0] == "help") return HELP;
        if (w[0] == "volume" || w[0] == "mic") {
            const Audio::Kind k = w[0] == "mic" ? Audio::Kind::Input : Audio::Kind::Output;
            if (!audio.connected() && !audio.connect()) return "error PipeWire isn't running";
            const std::string a = arg(1);
            if (a == "up") audio.change_volume(k, std::abs(num(2, 5)));
            else if (a == "down") audio.change_volume(k, -std::abs(num(2, 5)));
            else if (a == "set" && w.size() > 2) audio.set_volume(k, num(2, 50));
            else if (a == "mute") audio.toggle_mute(k);
            else if (a != "get") return "error usage: " + w[0] + " up|down [N] | set N | mute | get";
            auto v = audio.state(k);
            if (!v.ok) return "error no sound device";
            if (a != "get") show_volume(k, a != "mute");
            return std::to_string(v.percent) + (v.muted ? " muted" : "");
        }
        if (w[0] == "brightness") {
            const std::string a   = arg(1);
            const auto        now = backlight::read();
            if (!now.ok) return "error no backlight";
            int want = now.percent;
            if (a == "up") want += std::abs(num(2, 5));
            else if (a == "down") want -= std::abs(num(2, 5));
            else if (a == "set" && w.size() > 2) want = num(2, 50);
            else if (a != "get") return "error usage: brightness up|down [N] | set N | get";
            if (a != "get") {
                if (!backlight::set(status.system_bus(), std::max(1, want))) return "error logind refused";
                show_brightness();
            }
            return std::to_string(backlight::read().percent);
        }
        if (w[0] == "unlocked") { // eclipse-lock let you back in: the bar's widgets rise in, as at login
            if (config().login_animation != "off")
                for (auto& b : bars) b->replay_intro();
            // agent_digest: locked for 10 minutes or more, Claude sums up what came in meanwhile
            bool spawned_digest = false;
            if (config().agent_digest == "on" && locked_since > 0 && time(nullptr) - locked_since >= 600) {
                util::spawn("eclipse-agent digest " + std::to_string((long)locked_since));
                spawned_digest = true;
            }
            locked_since = 0;
            routines.check_unlock(state.agent_busy || spawned_digest);
            return "ok";
        }
        if (w[0] == "locked") { // eclipse-lock has locked the session
            if (locked_since == 0) locked_since = time(nullptr);
            return "ok";
        }
        if (w[0] == "agent") { // eclipse-agent reports: working QUESTION | done [seen]; or: status
            const std::string a = arg(1);
            if (a == "working") {
                const size_t at   = line.find("working") + 7;
                state.agent_busy     = true;
                state.agent_question = util::trim(line.substr(at));
                for (auto& b : bars) b->redraw();
                return "ok";
            }
            if (a == "done") {
                state.agent_busy = false;
                for (auto& b : bars) b->redraw();
                if (arg(2) == "seen") return "ok"; // read in the Claude panel already
                const std::string q      = util::read_file(agent_dir + "/question").value_or("");
                std::string       answer = util::trim(util::read_file(agent_dir + "/answer").value_or(""));
                const std::string st     = util::trim(util::read_file(agent_dir + "/state").value_or(""));
                const bool        failed = st == "failed";
                if (st == "approval") { // it tried something that needs your OK
                    std::string wants = util::trim(util::read_file(agent_dir + "/denied").value_or(""));
                    if (wants.size() > 400) wants = wants.substr(0, 400) + "…";
                    notifier.post("Claude", "Claude needs your OK", wants, 0, "", {{"approve", "Allow"}, {"show", "Show"}},
                                  [](const std::string& key) {
                                      if (key == "approve") util::spawn("eclipse-agent approve");
                                      else util::spawn("eclipse-msg launch --agent");
                                  });
                    return "ok";
                }
                if (answer.size() > 600) answer = answer.substr(0, 600) + "…";
                const std::string who = util::trim(util::read_file(agent_dir + "/provider").value_or("Claude"));
                const std::string by  = who.empty() || who == "Claude" ? "" : "(" + who.substr(0, who.find(" (")) + ") ";
                notifier.post("Claude", failed ? "Claude couldn't answer" : by + (q.empty() ? "Claude" : q), answer, failed ? 12000 : 20000, "",
                              {{"continue", "Continue in Claude Code"}}, [](const std::string& key) {
                                  if (key == "continue") util::spawn("eclipse-agent chat --continue");
                                  else util::spawn("eclipse-msg launch --agent"); // the popup itself: the whole answer
                              });
                return "ok";
            }
            if (a == "status" || a.empty()) return state.agent_busy ? "working " + state.agent_question : "idle";
            return "error usage: agent working QUESTION | done [seen] | status";
        }
        if (w[0] == "get" && w.size() == 2) { // one eclipse.conf line's value, as written
            std::istringstream conf(util::read_file(Config::path()).value_or(""));
            for (std::string l; std::getline(conf, l);) {
                l = util::trim(l);
                if (l.empty() || l[0] == '#') continue;
                const size_t eq = l.find('=');
                if (eq != std::string::npos && util::trim(l.substr(0, eq)) == w[1]) return util::trim(l.substr(eq + 1));
            }
            return "(not set)";
        }
        if ((w[0] == "set" && w.size() >= 3) || (w[0] == "unset" && w.size() == 2)) { // change one setting (the agent's way in)
            const std::string& key = w[1];
            if (key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.-") != std::string::npos)
                return "error not a setting name: " + key;
            if (runs_a_command(key)) return "error " + key + " runs a command, so it can only be changed by editing eclipse.conf";
            bool ok;
            if (w[0] == "unset") ok = config_unset(key);
            else {
                const size_t at = line.find(key, 3) + key.size();
                ok              = config_set(key, util::trim(line.substr(at)));
            }
            if (!ok) return "error couldn't write " + Config::path();
            return "ok"; // the change is seen by the eclipse.conf watch, which applies it
        }
        if (w[0] == "osd") {
            if (arg(1) == "volume") show_volume(Audio::Kind::Output, false);
            else if (arg(1) == "mic") show_volume(Audio::Kind::Input, false);
            else if (arg(1) == "brightness") show_brightness();
            else return "error usage: osd volume|brightness|mic";
            return "ok";
        }
        if (w[0] == "dnd") {
            const std::string a = arg(1);
            if (a == "on") notifier.set_dnd(true);
            else if (a == "off") notifier.set_dnd(false);
            else if (a == "toggle" || a.empty()) notifier.set_dnd(!notifier.dnd());
            else if (a != "status") return "error usage: dnd on|off|toggle|status";
            return notifier.dnd() ? "on" : "off";
        }
        if (w[0] == "notifications") {
            if (arg(1) == "dismiss") notifier.dismiss_all();
            else if (arg(1) == "clear") { notifier.clear_history(); notifier.dismiss_all(); }
            else if (arg(1) == "invoke") return notifier.invoke_latest(w.size() > 2 ? w[2] : "default") ? "ok" : "error no such action";
            else return "error usage: notifications dismiss|clear|invoke [ACTION]";
            return "ok";
        }
        if (w[0] == "refresh") { refresh(); return "ok"; }
        if (w[0] == "reload") { reload_config(); return "ok"; }
        if (w[0] == "launch") {
            launch(std::vector<std::string>(w.begin() + 1, w.end()));
            return "ok";
        }
        if (w[0] == "theme") {
            if (w.size() > 1) {
                auto all = theme::names();
                if (std::find(all.begin(), all.end(), w[1]) == all.end()) {
                    std::string list;
                    for (auto& n : all) list += " " + n;
                    return "error themes are:" + list;
                }
                config_set("theme", w[1]);
                reload_config();
            }
            return config().theme + " " + config().theme_mode;
        }
        if (w[0] == "theme-mode") {
            const std::string a = arg(1);
            if (a == "dark" || a == "light") config_set("theme_mode", a);
            else if (a == "toggle") config_set("theme_mode", config().theme_mode == "light" ? "dark" : "light");
            else if (!a.empty()) return "error usage: theme-mode dark|light|toggle";
            if (!a.empty()) reload_config();
            return config().theme_mode;
        }
        if (w[0] == "screenshot") { // area (default), screen, window, annotate
            const std::string how = arg(1).empty() ? "area" : arg(1);
            const std::string dir = util::env_or("XDG_PICTURES_DIR", util::home() + "/Pictures") + "/Screenshots";
            char              name[64];
            time_t            t = time(nullptr);
            tm                lt;
            localtime_r(&t, &lt);
            strftime(name, sizeof name, "/%Y-%m-%d_%H-%M-%S.png", &lt);
            const std::string file = dir + name, q = "'" + file + "'";
            std::string capture;
            if (how == "area") capture = "region=$(slurp) || exit 0; grim -l 1 -g \"$region\" " + q;
            else if (how == "annotate") capture = "region=$(slurp) || exit 0; grim -l 1 -g \"$region\" - | swappy -f - -o " + q + "; [ -s " + q + " ] || exit 0";
            else if (how == "screen") {
                std::string mon;
                for (auto& mo : hypr.monitors)
                    if (mo.focused) mon = mo.name;
                capture = "grim -l 1 " + (mon.empty() ? "" : "-o '" + mon + "' ") + q;
            } else if (how == "window") {
                try {
                    auto aw = nlohmann::json::parse(hypr.request("j/activewindow"));
                    if (!aw.contains("at") || !aw.contains("size")) return "error no window has focus";
                    capture = "grim -l 1 -g '" + std::to_string((int)aw["at"][0]) + "," + std::to_string((int)aw["at"][1]) + " " +
                              std::to_string((int)aw["size"][0]) + "x" + std::to_string((int)aw["size"][1]) + "' " + q;
                } catch (...) {
                    return "error couldn't ask Hyprland for the window";
                }
            } else {
                return "error usage: screenshot area|screen|window|annotate";
            }
            // In the background (choosing an area waits for you); it reports back when it is done.
            // Compression level 1: five times faster than grim's default on a 1440p screen (0.4 s, not 2.0 s), files ~30% larger.
            util::spawn("mkdir -p '" + dir + "' && " + capture + " && wl-copy < " + q + " && eclipse-msg screenshot-done " + q);
            return "ok";
        }
        if (w[0] == "screenshot-done" && w.size() > 1) {
            const std::string file = line.substr(line.find(' ') + 1);
            const std::string dir  = file.substr(0, file.rfind('/'));
            std::string       shown = file;
            if (shown.rfind(util::home(), 0) == 0) shown = "~" + shown.substr(util::home().size());
            notifier.post("Screenshot", "Screenshot copied", "Saved as " + shown, 8000, file,
                          {{"edit", "Draw on it"}, {"folder", "Open folder"}}, [file, dir](const std::string& key) {
                              const std::string q = "'" + file + "'";
                              if (key == "edit") util::spawn("swappy -f " + q + " -o " + q);
                              else if (key == "folder") util::spawn("xdg-open '" + dir + "'");
                              else util::spawn("xdg-open " + q);
                          });
            return "ok";
        }
        if (w[0] == "claude") { // the rest of the line, if any, is the first prompt
            const size_t at = line.find("claude") + 6;
            open_claude(util::trim(line.substr(at)));
            return "ok";
        }
        if (w[0] == "lock") { util::spawn("eclipse-lock"); return "ok"; }
        if (w[0] == "media" && w.size() >= 2) { // the media keys: the player the bar shows (one playing, if any)
            static const std::map<std::string, const char*> methods = {
                {"play-pause", "PlayPause"}, {"next", "Next"}, {"previous", "Previous"}, {"stop", "Stop"}};
            auto it = methods.find(w[1]);
            if (it == methods.end()) return "error usage: media play-pause|next|previous|stop";
            const auto m = status.media();
            if (!m.ok) return "error nothing is playing";
            status.media_command(m.player, it->second);
            return "ok";
        }
        if (w[0] == "timer") {
            const std::string a = arg(1);
            if (a == "start") {
                if (!arg(2).empty()) timer.start_timer(std::atoi(arg(2).c_str()));
                else timer.start();
            } else if (a == "pause") timer.pause();
            else if (a == "toggle") timer.toggle();
            else if (a == "reset") timer.reset();
            else if (a == "stopwatch") { timer.set_mode(Timer::Mode::Stopwatch); timer.start(); }
            else if (a == "pomodoro") { timer.set_mode(Timer::Mode::Pomodoro); timer.start(); }
            else if (!a.empty() && a != "status") return "error usage: timer [start [MIN]|pause|toggle|reset|stopwatch|pomodoro|status]";
            return timer.status();
        }
        if (w[0] == "awake") {
            const std::string a = arg(1);
            if (a == "on") session.set_awake(true);
            else if (a == "off") session.set_awake(false);
            else if (a == "toggle" || a.empty()) session.set_awake(!session.awake());
            else if (a != "status") return "error usage: awake on|off|toggle|status";
            if (state.awake != session.awake()) {
                state.awake = session.awake();
                announce(icon::sleep, "Stay awake", state.awake);
                redraw_all();
            }
            return session.awake() ? "on" : "off";
        }
        if (w[0] == "bar") {
            const std::string a    = arg(1);
            bool              hide = bar_hidden;
            if (a == "show") hide = false;
            else if (a == "hide") hide = true;
            else if (a == "toggle" || a.empty()) hide = !bar_hidden;
            else if (a != "status") return "error usage: bar show|hide|toggle|status";
            if (hide != bar_hidden) {
                bar_hidden = hide;
                bars.clear();
                tooltip.want(nullptr, 0, ""); // its widget is gone
                for (auto& o : client.outputs)
                    if (o->ready) add_bar(o.get());
            }
            return bar_hidden ? "hidden" : "shown";
        }
        if (w[0] == "memory") { // in use: what the program holds; free: what malloc keeps for later
            const struct mallinfo2 mi = mallinfo2();
            char                   buf[160];
            snprintf(buf, sizeof buf, "heap in use %zu kB, free but kept %zu kB, from the system %zu kB", mi.uordblks / 1024,
                     mi.fordblks / 1024, (mi.arena + mi.hblkhd) / 1024);
            return buf;
        }
        if (w[0] == "lock-keys") {
            if (read_caps()) {
                announce(icon::caps_lock, "Caps Lock", state.caps_lock);
                redraw_all();
            }
            return state.caps_lock ? "caps on" : "caps off";
        }
        if (w[0] == "privacy") {
            auto        pr = audio.privacy();
            std::string t;
            for (auto& a : pr.mic) t += "mic " + a + "\n";
            for (auto& c : pr.camera) t += "camera " + c + "\n";
            for (auto& a : camera.apps()) t += "camera-app " + a + "\n";
            if (pr.screen) t += "screen\n";
            for (auto& a : pr.video_apps) t += "video-app " + a + "\n";
            return t.empty() ? "nothing" : t.substr(0, t.size() - 1);
        }
        if (w[0] == "custom-done" && w.size() > 1) {
            if (custom.on_done(w[1])) redraw_all();
            return "ok";
        }
        if (w[0] == "custom" && w.size() > 1) {
            if (!config().customs.count(w[1])) return "error no custom." + w[1] + " in eclipse.conf";
            const Custom::Shown* sh = custom.shown(w[1]);
            const std::string    was = sh ? sh->text : "";
            custom.run(w[1]);
            return was.empty() ? "(nothing shown yet)" : was; // what it showed until now
        }
        if (w[0] == "calendar-done") {
            agenda.on_done();
            state.next_event = agenda.next();
            return "ok";
        }
        if (w[0] == "calendar") {
            const std::string a = arg(1);
            if (a == "refresh") agenda.refresh();
            else if (a != "today" && a != "week" && !a.empty()) return "error usage: calendar [today|week|refresh]";
            if (config().calendars.empty()) return "no calendars (calendar.NAME = URL in eclipse.conf)";
            if (a == "today") {
                const std::string t = agenda.today();
                return t.empty() ? "nothing today" : t;
            }
            if (a == "week") {
                const std::string wk = agenda.week();
                return wk.empty() ? "nothing in the next 7 days" : wk;
            }
            return agenda.next().empty() ? "nothing in the next 7 days" : agenda.next();
        }
        if (w[0] == "weather-done") {
            if (forecast.on_done()) { show_weather(); redraw_all(); }
            return "ok";
        }
        if (w[0] == "weather") {
            if (arg(1) == "refresh") forecast.refresh();
            else if (!arg(1).empty()) return "error usage: weather [refresh]";
            const auto& r = forecast.report();
            if (!r.ok) return forecast.problem().empty() ? "none yet" : forecast.problem();
            return std::to_string(r.temp) + r.unit + " " + weather::describe(r.code) + " · " + r.place;
        }
        if (w[0] == "quit") { running = false; return "ok"; }
        return "error unknown command `" + w[0] + "` (eclipse-msg help)";
    };

    // Everything once, so the first frame is right
    state.clock = clock_text();
    state.vol   = audio.output();
    read_cpu_mem();
    read_brightness();
    read_battery();
    read_media();
    read_bluetooth();
    read_net(true);
    last_dnd = notifier.dnd();
    started  = true; // from here on, flipping a switch shows a popup
    arm_clock(clock_fd);
    arm_sampler(tick_fd);
    export_theme();
    if (config().theme_apps == "on") { // anything not pointed at the palette yet (a new install of an app, say)
        const std::string did = theme::link_apps(true);
        if (!did.empty()) fprintf(stderr, "eclipse: theme_apps on: %s\n", did.c_str());
    }
    long last_slow = now_ms();
    int  slow_ticks = 0;

    while (running) {
        // sd-bus may already hold queued messages; drain them so poll() waits on the sockets.
        notifier.process();
        if (apply_status(status.process())) redraw_all();
        client.before_poll();

        enum { WL, REPEAT, TICK, CLOCK, SIG, HYPR, BUS, WATCH, OSD, AUDIO, IPC, DBUS_USER, DBUS_SYSTEM, STANDBY, SESSION, TIP, VIZ, CAMERA, CUSTOM, AUTOHIDE, WALL_FADE, TIMER, N };
        pollfd fds[N] = {
            {client.fd(), POLLIN, 0},
            {client.repeat_fd(), POLLIN, 0},
            {tick_fd, POLLIN, 0},
            {clock_fd, POLLIN, 0},
            {sig_fd, POLLIN, 0},
            {hypr.events_fd(), POLLIN, 0},
            {notifier.fd(), notifier.events(), 0},
            {watch_fd, POLLIN, 0},
            {osd.fd(), POLLIN, 0},
            {audio.fd(), POLLIN, 0},
            {ipc_server.fd(), POLLIN, 0},
            {status.user_fd(), status.user_events(), 0},
            {status.system_fd(), status.system_events(), 0},
            {standby_fd, POLLIN, 0},
            {session.timer_fd(), POLLIN, 0},
            {tooltip.fd(), POLLIN, 0},
            {viz.fd(), POLLIN, 0},
            {camera.fd(), POLLIN, 0},
            {custom.fd(), POLLIN, 0},
            {autohide_fd, POLLIN, 0},
            {wall_fade_fd, POLLIN, 0},
            {timer.fd(), POLLIN, 0},
        };
        if (poll(fds, N, notifier.next_expiry_ms()) < 0 && errno != EINTR) {
            perror("eclipse: poll");
            break;
        }

        client.after_poll(fds[WL].revents & POLLIN);
        if (fds[WL].revents & (POLLERR | POLLHUP)) {
            fprintf(stderr, "eclipse: lost the Wayland connection\n");
            break;
        }
        if (fds[REPEAT].revents & POLLIN) client.on_repeat_timer();

        // Keybinds first: a volume key should never wait behind anything else.
        if (fds[IPC].revents & POLLIN) ipc_server.serve(command);
        if (fds[AUDIO].revents) audio.dispatch();

        if (fds[SIG].revents & POLLIN) {
            signalfd_siginfo si;
            while (read(sig_fd, &si, sizeof si) == sizeof si) {
                const int s = (int)si.ssi_signo;
                if (s == SIGUSR1) refresh();
                else if (s == SIGUSR2) reload_config();
                else if (s == SIGRTMIN + 1) notifier.dismiss_all();
                else if (s == SIGRTMIN + 2) notifier.set_dnd(!notifier.dnd());
                else if (s == SIGRTMIN + 3) { notifier.clear_history(); notifier.dismiss_all(); }
                else if (s == SIGRTMIN + 4) show_volume(Audio::Kind::Output, true);
                else if (s == SIGRTMIN + 5) show_brightness();
                else running = false;
            }
        }

        if (fds[OSD].revents & POLLIN) osd.on_timer();
        if (fds[SESSION].revents & POLLIN) session.on_timer();
        if (fds[TIP].revents & POLLIN) tooltip.on_timer();
        if (fds[VIZ].revents) viz.read_frames();
        if (fds[CUSTOM].revents & POLLIN) custom.on_timer();
        if (fds[TIMER].revents & POLLIN) timer.on_tick();
        if (fds[WALL_FADE].revents & POLLIN) {
            uint64_t n;
            if (read(wall_fade_fd, &n, sizeof n) < 0) {}
            old_walls.clear();
            if (export_after_fade) {
                export_after_fade = false;
                export_theme();
            }
        }
        if (fds[AUTOHIDE].revents & POLLIN) {
            uint64_t n;
            if (read(autohide_fd, &n, sizeof n) < 0) {}
            for (auto& b : bars) b->tuck();
            for (auto& d : docks) d->tuck();
        }
        if ((fds[CAMERA].revents & POLLIN) && camera.on_event()) {
            state.camera_apps = camera.apps();
            redraw_all();
        }
        if (fds[STANDBY].revents & POLLIN) {
            uint64_t n;
            if (read(standby_fd, &n, sizeof n) < 0) {}
            if (standby_pipe < 0 && standby_wanted()) standby_pipe = util::spawn_with_stdin("exec eclipse-launch --standby");
        }
        if ((fds[WATCH].revents & POLLIN) && config_touched(watch_fd)) reload_config();
        if ((fds[HYPR].revents & POLLIN) && hypr.read_events()) {
            redraw_all();
            for (auto& d : docks) d->update(); // running apps, and (smart) whether the workspace is empty
        }
        if (fds[BUS].revents) notifier.process();

        if (fds[CLOCK].revents & POLLIN) {
            uint64_t n;
            if (read(clock_fd, &n, sizeof n) < 0) {} // ECANCELED after a time change: fine, update anyway
            update_clocks();
        }

        if (fds[TICK].revents & POLLIN) {
            uint64_t n;
            if (read(tick_fd, &n, sizeof n) < 0) {}
            bool changed = on_bar("cpu") || on_bar("memory") || !usages.empty() ? read_cpu_mem() : false;
            for (auto& u : usages) u->update(state.cpu, state.mem_used, state.mem_total);
            for (auto& c : media_cards)
                if (c->waiting_for_art()) c->recheck();
            if (now_ms() - last_slow >= 10000) { // things nothing announces: Wi-Fi strength, brightness, charge
                last_slow = now_ms();
                changed |= read_brightness();
                if (!upower && ++slow_ticks % 3 == 0) changed |= read_battery(); // no UPower: every 30 s is plenty
                changed |= read_net(false);
                if (forecast.tick()) { show_weather(); changed = true; }
                agenda.tick();
                if (!audio.connected() && audio.connect()) audio.dispatch(); // PipeWire came back
            }
            if (changed) redraw_all();
        }
        notifier.tick();
        notifier.collect();
        osd.collect();
        tooltip.collect();
    }

    bars.clear();
    media_cards.clear();
    calendars.clear();
    analogs.clear();
    weather_cards.clear();
    usages.clear();
    timer_cards.clear();
    docks.clear();
    edges.clear();
    clocks.clear();
    walls.clear();
    old_walls.clear();
    if (standby_pipe >= 0) close(standby_pipe);
    close(standby_fd);
    close(autohide_fd);
    close(wall_fade_fd);
    close(tick_fd);
    close(clock_fd);
    close(sig_fd);
    if (watch_fd >= 0) close(watch_fd);
    return 0;
}
