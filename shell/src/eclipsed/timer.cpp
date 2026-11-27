#include "timer.hpp"

#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace {
constexpr int FOCUS = 25 * 60, BREAK = 5 * 60, LONG_BREAK = 15 * 60; // pomodoro: every fourth break is long
double now_s() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
} // namespace

Timer::Timer() { m_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK); }
Timer::~Timer() {
    if (m_fd >= 0) close(m_fd);
}

double Timer::elapsed() const { return m_before + (m_running ? now_s() - m_started : 0); }

int Timer::length() const {
    if (m_mode == Mode::Timer) return m_minutes * 60;
    if (m_mode == Mode::Pomodoro) return !m_break ? FOCUS : (m_rounds % 4 == 0 ? LONG_BREAK : BREAK);
    return 0;
}

int Timer::shown_seconds() const {
    const double e = elapsed();
    if (m_mode == Mode::Stopwatch) return (int)e;
    return std::max(0, (int)std::ceil(length() - e));
}

// A tick on each whole second shown, only while something runs
void Timer::arm() {
    itimerspec ts{};
    if (m_running) {
        const double e = elapsed(), frac = e - std::floor(e);
        double       wait = 1.0 - frac;
        if (m_mode != Mode::Stopwatch) wait = std::fmod(length() - e, 1.0); // so the shown second changes on time
        if (wait <= 0.001) wait = 1.0;
        ts.it_value.tv_sec    = (time_t)wait;
        ts.it_value.tv_nsec   = (long)((wait - std::floor(wait)) * 1e9);
        ts.it_interval.tv_sec = 1;
    }
    timerfd_settime(m_fd, 0, &ts, nullptr);
}

void Timer::on_tick() {
    uint64_t n;
    if (read(m_fd, &n, sizeof n) < 0) {}
    if (m_running && m_mode != Mode::Stopwatch && elapsed() >= length() - 0.01) { // a period is over
        if (m_mode == Mode::Timer) {
            m_running = false, m_before = 0;
            if (on_alarm) on_alarm("Time's up", std::to_string(m_minutes) + (m_minutes == 1 ? " minute" : " minutes") + " have gone");
        } else { // pomodoro: focus -> break -> focus..., on its own
            if (!m_break) m_rounds++;
            m_break   = !m_break;
            m_before  = 0;
            m_started = now_s();
            if (on_alarm)
                on_alarm(m_break ? "Time for a break" : "Back to work",
                         m_break ? (m_rounds % 4 == 0 ? "15 minutes: a long one" : "5 minutes") : "25 minutes of focus");
        }
        arm();
    }
    if (on_change) on_change();
}

void Timer::set_mode(Mode m) {
    m_mode = m, m_running = false, m_before = 0, m_break = false, m_rounds = 0;
    arm();
    if (on_change) on_change();
}
void Timer::start() {
    if (m_running) return;
    if (m_mode != Mode::Stopwatch && elapsed() >= length()) m_before = 0; // finished: from the top
    m_running = true, m_started = now_s();
    arm();
    if (on_change) on_change();
}
void Timer::pause() {
    if (!m_running) return;
    m_before += now_s() - m_started;
    m_running = false;
    arm();
    if (on_change) on_change();
}
void Timer::reset() {
    m_running = false, m_before = 0;
    if (m_mode == Mode::Pomodoro) m_break = false, m_rounds = 0;
    arm();
    if (on_change) on_change();
}
void Timer::add_minutes(int n) {
    if (m_mode != Mode::Timer || m_running) return;
    m_minutes = std::clamp(m_minutes + n, 1, 180);
    m_before  = 0;
    if (on_change) on_change();
}
void Timer::start_timer(int minutes) {
    m_mode = Mode::Timer, m_running = false, m_before = 0;
    m_minutes = std::clamp(minutes, 1, 180);
    start();
}

std::string Timer::status() const {
    const char* mode = m_mode == Mode::Timer ? "timer" : m_mode == Mode::Stopwatch ? "stopwatch" : "pomodoro";
    const int   s    = shown_seconds();
    char        b[96];
    snprintf(b, sizeof b, "%s %s %d:%02d%s", mode, m_running ? "running" : "paused", s / 60, s % 60,
             m_mode == Mode::Pomodoro ? (m_break ? " break" : " focus") : "");
    return b;
}
