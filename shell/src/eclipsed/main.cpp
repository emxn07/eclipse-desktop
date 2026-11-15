// eclipsed: a small Wayland shell for Hyprland.
// One process draws the bar and wallpaper on every monitor and shows notifications.
// It sleeps in poll() and wakes once a second for the clock, or when something happens.

#include <poll.h>
#include <signal.h>
#include <sys/inotify.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

#include "bar.hpp"
#include "client.hpp"
#include "dock.hpp"
#include "config.hpp"
#include "hypr.hpp"
#include "icons.hpp"
#include "notify.hpp"
#include "osd.hpp"
#include "status.hpp"
#include "sysinfo.hpp"
#include "util.hpp"
#include "wallpaper.hpp"

namespace {

std::string clock_text() {
    char   buf[64];
    time_t t = time(nullptr);
    tm     lt;
    localtime_r(&t, &lt);
    strftime(buf, sizeof buf, config().clock_format.c_str(), &lt);
    return buf;
}

int make_tick_timer() {
    int        fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    itimerspec ts{};
    ts.it_value.tv_nsec   = 1;
    ts.it_interval.tv_sec = 1;
    timerfd_settime(fd, 0, &ts, nullptr);
    return fd;
}

bool wallpaper_enabled() {
    const auto& w = config().wallpaper;
    return !w.empty() && w != "none";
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

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        printf("eclipsed: bar, wallpaper and notifications for Hyprland\n\n"
               "Settings: ~/.config/eclipse/eclipse.conf (applied as soon as you save it)\n"
               "Signals:  SIGUSR1 re-reads volume, brightness and network now (bind it after those keys)\n"
               "          SIGUSR2 reloads eclipse.conf\n"
               "          SIGRTMIN+1 dismisses notification popups (pkill -RTMIN+1 -x eclipsed)\n"
               "          SIGRTMIN+2 toggles Do Not Disturb, SIGRTMIN+3 clears the notification history\n"
               "          SIGRTMIN+4 / +5 show the volume / brightness popup (bind them after those keys)\n");
        return 0;
    }
    util::ensure_path();
    config().load();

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
    BarState state;
    state.hypr   = &hypr;
    state.status = &status;
    state.sys    = &sys;

    std::vector<std::unique_ptr<Bar>>       bars;
    std::vector<std::unique_ptr<Wallpaper>> walls;
    std::vector<std::unique_ptr<Dock>>      docks;
    auto redraw_all = [&] {
        for (auto& b : bars) b->redraw();
        for (auto& d : docks) d->redraw();
    };
    auto dock_enabled = [] { return config().dock != "off" && !config().dock_apps.empty(); };

    client.on_output_ready = [&](Output* o) {
        if (wallpaper_enabled()) walls.push_back(std::make_unique<Wallpaper>(client, o));
        bars.push_back(std::make_unique<Bar>(client, o, state));
        if (dock_enabled()) docks.push_back(std::make_unique<Dock>(client, o, &hypr));
    };
    client.on_output_removed = [&](Output* o) {
        std::erase_if(bars, [o](auto& b) { return b->output() == o; });
        std::erase_if(walls, [o](auto& w) { return w->output() == o; });
        std::erase_if(docks, [o](auto& d) { return d->output() == o; });
    };

    if (!client.connect()) return 1;
    hypr.connect();

    Notifier notifier(client);
    notifier.start();
    notifier.on_change = redraw_all;
    state.notes        = &notifier;
    Osd osd(client);

    // First login: say hello and point at the essentials
    std::string welcomed = std::filesystem::path(Config::path()).parent_path() / ".welcomed";
    if (!std::filesystem::exists(welcomed)) {
        notifier.post("Eclipse", "Welcome to Eclipse",
                      "Tap the SUPER (Windows) key to open apps. Click anything on the bar for its menu. "
                      "SUPER + / lists every shortcut, SUPER + K opens Settings. Click to dismiss.",
                      0);
        std::ofstream(welcomed) << "shown\n";
    }

    // Readings, each on its own schedule. Returns true if anything the bar shows changed.
    auto read_net = [&] {
        auto n = sys.network();
        if (n.up) n.name = status.network_name();
        bool changed = !(n == state.net);
        state.net    = n;
        return changed;
    };
    auto read_fast = [&] { // every 2 s: CPU, memory, brightness, what's playing
        int    cpu = sys.cpu_percent();
        double used, total;
        sys.memory(used, total);
        bool changed = cpu != state.cpu || (int)(used * 10) != (int)(state.mem_used * 10);
        state.cpu = cpu, state.mem_used = used, state.mem_total = total;
        auto b = sys.brightness();
        auto m = status.media();
        changed |= !(b == state.bright) || !(m == state.media);
        state.bright = b, state.media = m;
        return changed;
    };
    auto read_slow = [&] { // every 5 s: network, Bluetooth, battery
        bool changed = read_net();
        auto bt = status.bluetooth();
        auto bat = sys.battery();
        changed |= !(bt == state.bt) || !(bat == state.bat);
        state.bt = bt, state.bat = bat;
        return changed;
    };
    auto read_volume = [&] { // every 10 s; volume keys send SIGUSR1, so a slow poll is enough
        auto v = sys.volume();
        bool changed = !(v == state.vol);
        state.vol = v;
        return changed;
    };

    auto reload_config = [&] {
        std::string old_wall = config().wallpaper, old_dock = config().dock + "|" + config().dock_apps;
        config().load();
        state.clock = clock_text();
        redraw_all();
        if (config().dock + "|" + config().dock_apps != old_dock) { // dock switched on/off or apps changed
            docks.clear();
            if (dock_enabled())
                for (auto& o : client.outputs)
                    if (o->ready) docks.push_back(std::make_unique<Dock>(client, o.get(), &hypr));
        }
        if (config().wallpaper != old_wall) {
            walls.clear();
            if (wallpaper_enabled())
                for (auto& o : client.outputs)
                    if (o->ready) walls.push_back(std::make_unique<Wallpaper>(client, o.get()));
        }
    };

    state.clock = clock_text();
    read_fast();
    read_slow();
    read_volume();

    int  tick_fd  = make_tick_timer();
    int  watch_fd = watch_config();
    long ticks    = 0;
    bool running  = true;

    while (running) {
        // sd-bus may already hold queued messages; drain them so poll() waits on the socket.
        notifier.process();
        client.before_poll();

        enum { WL, REPEAT, TICK, SIG, HYPR, BUS, WATCH, OSD, N };
        pollfd fds[N] = {
            {client.fd(), POLLIN, 0},
            {client.repeat_fd(), POLLIN, 0},
            {tick_fd, POLLIN, 0},
            {sig_fd, POLLIN, 0},
            {hypr.events_fd(), POLLIN, 0},
            {notifier.fd(), notifier.events(), 0},
            {watch_fd, POLLIN, 0},
            {osd.fd(), POLLIN, 0},
        };
        if (poll(fds, N, -1) < 0 && errno != EINTR) {
            perror("eclipse: poll");
            break;
        }

        client.after_poll(fds[WL].revents & POLLIN);
        if (fds[WL].revents & (POLLERR | POLLHUP)) {
            fprintf(stderr, "eclipse: lost the Wayland connection\n");
            break;
        }
        if (fds[REPEAT].revents & POLLIN) client.on_repeat_timer();

        if (fds[SIG].revents & POLLIN) {
            signalfd_siginfo si;
            while (read(sig_fd, &si, sizeof si) == sizeof si) {
                if (si.ssi_signo == SIGUSR1) {
                    state.vol    = sys.volume();
                    state.bright = sys.brightness();
                    read_net();
                    redraw_all();
                } else if (si.ssi_signo == SIGUSR2) {
                    reload_config();
                } else if ((int)si.ssi_signo == SIGRTMIN + 1) {
                    notifier.dismiss_all();
                } else if ((int)si.ssi_signo == SIGRTMIN + 2) {
                    notifier.set_dnd(!notifier.dnd());
                } else if ((int)si.ssi_signo == SIGRTMIN + 3) {
                    notifier.clear_history();
                    notifier.dismiss_all();
                } else if ((int)si.ssi_signo == SIGRTMIN + 4) { // volume key pressed
                    state.vol = sys.volume();
                    if (state.vol.ok) osd.show(state.vol.muted ? icon::vol_mute : icon::vol_hi, state.vol.percent, state.vol.muted);
                    if (state.vol.ok && !state.vol.muted) play_volume_sound(); // hear the new level
                    redraw_all();
                } else if ((int)si.ssi_signo == SIGRTMIN + 5) { // brightness key pressed
                    state.bright = sys.brightness();
                    if (state.bright.ok) osd.show(icon::sun, state.bright.percent, false);
                    redraw_all();
                } else {
                    running = false;
                }
            }
        }

        if (fds[OSD].revents & POLLIN) osd.on_timer();
        if ((fds[WATCH].revents & POLLIN) && config_touched(watch_fd)) reload_config();

        if (fds[HYPR].revents & POLLIN) {
            if (hypr.read_events()) redraw_all();
        }

        if (fds[BUS].revents) notifier.process();

        if (fds[TICK].revents & POLLIN) {
            uint64_t n;
            if (read(tick_fd, &n, sizeof n) < 0) {}
            ticks++;
            bool changed = false;

            std::string c = clock_text();
            if (c != state.clock) { state.clock = c; changed = true; }
            if (ticks % 2 == 0) changed |= read_fast();
            if (ticks % 5 == 0) changed |= read_slow();
            if (ticks % 10 == 0) changed |= read_volume();
            if (changed) redraw_all();
            notifier.tick();
        }
        notifier.collect();
        osd.collect();
    }

    bars.clear();
    walls.clear();
    docks.clear();
    close(tick_fd);
    close(sig_fd);
    if (watch_fd >= 0) close(watch_fd);
    return 0;
}
