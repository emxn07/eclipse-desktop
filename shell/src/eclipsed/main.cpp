// eclipsed: a small Wayland shell for Hyprland.
// One process draws the bar on every monitor and shows notifications.
// It sleeps in poll() and wakes once a second for the clock, or when something happens.

#include <poll.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <vector>

#include "bar.hpp"
#include "client.hpp"
#include "config.hpp"
#include "hypr.hpp"
#include "notify.hpp"
#include "sysinfo.hpp"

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
    ts.it_value.tv_nsec    = 1;
    ts.it_interval.tv_sec  = 1;
    timerfd_settime(fd, 0, &ts, nullptr);
    return fd;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        printf("eclipsed: bar and notifications for Hyprland\n\n"
               "Settings: ~/.config/eclipse/eclipse.conf\n"
               "Signals:  SIGUSR1 re-reads volume and network now (bind it after volume keys)\n"
               "          SIGUSR2 reloads eclipse.conf\n");
        return 0;
    }
    config().load();

    // Signals arrive as readable events instead of interrupting us.
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGUSR1);
    sigaddset(&mask, SIGUSR2);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    int sig_fd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    signal(SIGPIPE, SIG_IGN);

    Client client;
    SysInfo sys;
    Hypr    hypr;
    BarState state;
    state.hypr = &hypr;

    std::vector<std::unique_ptr<Bar>> bars;
    auto redraw_all = [&] { for (auto& b : bars) b->redraw(); };

    client.on_output_ready = [&](Output* o) { bars.push_back(std::make_unique<Bar>(client, o, state, sys)); };
    client.on_output_removed = [&](Output* o) {
        std::erase_if(bars, [o](auto& b) { return b->output() == o; });
    };

    if (!client.connect()) return 1;
    hypr.connect();

    Notifier notifier(client);
    notifier.start();

    // first readings
    state.clock = clock_text();
    sys.cpu_percent();
    sys.memory(state.mem_used, state.mem_total);
    state.net = sys.network();
    state.vol = sys.volume();

    int  tick_fd = make_tick_timer();
    long ticks   = 0;
    bool running = true;

    while (running) {
        // sd-bus may already hold queued messages; drain them so poll() waits on the socket.
        notifier.process();
        client.before_poll();

        enum { WL, REPEAT, TICK, SIG, HYPR, BUS, N };
        pollfd fds[N] = {
            {client.fd(), POLLIN, 0},
            {client.repeat_fd(), POLLIN, 0},
            {tick_fd, POLLIN, 0},
            {sig_fd, POLLIN, 0},
            {hypr.events_fd(), POLLIN, 0},
            {notifier.fd(), notifier.events(), 0},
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
                    state.vol = sys.volume();
                    state.net = sys.network();
                    redraw_all();
                } else if (si.ssi_signo == SIGUSR2) {
                    config().load();
                    state.clock = clock_text();
                    redraw_all();
                } else {
                    running = false;
                }
            }
        }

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

            if (ticks % 2 == 0) { // every 2 s
                int    cpu = sys.cpu_percent();
                double used, total;
                sys.memory(used, total);
                if (cpu != state.cpu || (int)(used * 10) != (int)(state.mem_used * 10)) changed = true;
                state.cpu       = cpu;
                state.mem_used  = used;
                state.mem_total = total;
            }
            if (ticks % 5 == 0) { // every 5 s
                auto net = sys.network();
                if (net.up != state.net.up || net.signal != state.net.signal || net.wireless != state.net.wireless) changed = true;
                state.net = net;
            }
            if (ticks % 10 == 0) { // volume keys send SIGUSR1, so a slow poll is enough
                auto v = sys.volume();
                if (v.percent != state.vol.percent || v.muted != state.vol.muted || v.ok != state.vol.ok) changed = true;
                state.vol = v;
            }
            if (changed) redraw_all();
            notifier.tick();
        }
        notifier.collect();
    }

    bars.clear();
    close(tick_fd);
    close(sig_fd);
    return 0;
}
