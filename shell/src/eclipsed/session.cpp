#include "session.hpp"

#include <fcntl.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

constexpr const char* LOGIN  = "org.freedesktop.login1";
constexpr const char* LPATH  = "/org/freedesktop/login1";
constexpr const char* LMGR   = "org.freedesktop.login1.Manager";
constexpr int         WAIT_MS = 50, WAIT_MAX = 40; // up to 2 s for the lock screen to come up

void idle_idled(void* data, ext_idle_notification_v1*) {
    auto* w = static_cast<Session::Watch*>(data);
    w->owner->idled(w->step);
}
void idle_resumed(void* data, ext_idle_notification_v1*) {
    auto* w = static_cast<Session::Watch*>(data);
    w->owner->resumed(w->step);
}
const ext_idle_notification_v1_listener idle_listener = {idle_idled, idle_resumed};

int on_prepare_for_sleep(sd_bus_message* m, void* ud, sd_bus_error*) {
    int about_to = 0;
    if (sd_bus_message_read(m, "b", &about_to) >= 0) static_cast<Session*>(ud)->sleeping(about_to);
    return 0;
}
int on_lock_signal(sd_bus_message*, void* ud, sd_bus_error*) {
    static_cast<Session*>(ud)->lock_requested();
    return 0;
}

} // namespace

Session::Session(Client& client, sd_bus* bus) : m_client(client), m_bus(bus) {
    m_timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    if (!m_bus) return;
    sd_bus_match_signal(m_bus, &m_sleep_slot, LOGIN, LPATH, LMGR, "PrepareForSleep", on_prepare_for_sleep, this);

    // `loginctl lock-session` is addressed to our session's own object
    sd_bus_error    err = SD_BUS_ERROR_NULL;
    sd_bus_message* r   = nullptr;
    const char*     path = nullptr;
    if (sd_bus_call_method(m_bus, LOGIN, LPATH, LMGR, "GetSessionByPID", &err, &r, "u", (uint32_t)getpid()) >= 0 &&
        sd_bus_message_read(r, "o", &path) >= 0 && path)
        sd_bus_match_signal(m_bus, &m_lock_slot, LOGIN, path, "org.freedesktop.login1.Session", "Lock", on_lock_signal, this);
    sd_bus_message_unref(r);
    sd_bus_error_free(&err);
}

Session::~Session() {
    clear_watches();
    if (m_sleep_slot) sd_bus_slot_unref(m_sleep_slot);
    if (m_lock_slot) sd_bus_slot_unref(m_lock_slot);
    if (m_inhibit >= 0) close(m_inhibit);
    if (m_timer >= 0) close(m_timer);
}

void Session::clear_watches() {
    for (auto* w : m_watches) {
        ext_idle_notification_v1_destroy(w->obj);
        delete w;
    }
    m_watches.clear();
}

void Session::configure(double lock_after, double screens_off_after, double suspend_after, bool lock_before_sleep) {
    clear_watches();
    if (m_screens_off) resumed(ScreensOff); // don't leave the screens off because the setting went away
    if (m_client.idle_notifier && m_client.seat) {
        auto add = [&](Step step, double minutes) {
            if (minutes <= 0) return;
            auto* w  = new Watch{this, step, nullptr};
            w->obj   = ext_idle_notifier_v1_get_idle_notification(m_client.idle_notifier, (uint32_t)(minutes * 60000.0), m_client.seat);
            ext_idle_notification_v1_add_listener(w->obj, &idle_listener, w);
            m_watches.push_back(w);
        };
        add(Lock, lock_after);
        add(ScreensOff, screens_off_after);
        add(Suspend, suspend_after);
    } else if (lock_after > 0 || screens_off_after > 0 || suspend_after > 0) {
        fprintf(stderr, "eclipse: the compositor has no ext-idle-notify-v1, so nothing happens when idle\n");
    }
    m_lock_before_sleep = lock_before_sleep;
    if (m_lock_before_sleep) hold_sleep();
    else release_sleep();
}

void Session::idled(Step s) {
    if (m_awake) return;
    switch (s) {
        case Lock:
            if (idle_lock) idle_lock();
            else if (lock) lock();
            break;
        case ScreensOff:
            m_screens_off = true;
            if (screens) screens(false);
            break;
        case Suspend:
            if (suspend) suspend();
            break;
    }
}

void Session::resumed(Step s) {
    if (s != ScreensOff || !m_screens_off) return;
    m_screens_off = false;
    if (screens) screens(true);
}

void Session::lock_requested() {
    if (lock) lock();
}

// ------------------------------------------------------------------ sleep
void Session::hold_sleep() {
    if (m_inhibit >= 0 || !m_bus) return;
    sd_bus_error    err = SD_BUS_ERROR_NULL;
    sd_bus_message* r   = nullptr;
    int             fd  = -1;
    if (sd_bus_call_method(m_bus, LOGIN, LPATH, LMGR, "Inhibit", &err, &r, "ssss", "sleep", "Eclipse",
                           "Lock the screen before sleeping", "delay") >= 0 &&
        sd_bus_message_read(r, "h", &fd) >= 0 && fd >= 0)
        m_inhibit = fcntl(fd, F_DUPFD_CLOEXEC, 3); // the message owns `fd`; keep a copy of our own
    else
        fprintf(stderr, "eclipse: logind wouldn't let us delay sleep (%s); the screen may not be locked on wake\n",
                err.message ? err.message : "no reply");
    sd_bus_message_unref(r);
    sd_bus_error_free(&err);
}

void Session::release_sleep() {
    itimerspec off{};
    timerfd_settime(m_timer, 0, &off, nullptr);
    if (m_inhibit >= 0) close(m_inhibit);
    m_inhibit = -1;
}

void Session::sleeping(bool about_to) {
    if (!about_to) { // awake again
        if (m_lock_before_sleep) hold_sleep();
        m_screens_off = false;
        if (screens) screens(true);
        return;
    }
    if (m_inhibit < 0) return; // not delaying it: nothing to do
    const bool already = is_locked && is_locked();
    if (already || !lock || !lock()) {
        release_sleep();
        return;
    }
    // The lock screen is starting. Hold the machine awake until the compositor says the
    // session is locked, so the desktop is never what shows first when the lid opens.
    m_waited = 0;
    itimerspec ts{};
    ts.it_value.tv_nsec = ts.it_interval.tv_nsec = WAIT_MS * 1000000L;
    timerfd_settime(m_timer, 0, &ts, nullptr);
}

void Session::on_timer() {
    uint64_t n;
    if (read(m_timer, &n, sizeof n) < 0) {}
    if (m_inhibit < 0) return;
    if ((is_locked && is_locked()) || ++m_waited >= WAIT_MAX) release_sleep();
}
