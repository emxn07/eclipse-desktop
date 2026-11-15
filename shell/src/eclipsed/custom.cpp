#include "custom.hpp"

#include <sys/timerfd.h>
#include <unistd.h>

#include <climits>
#include <ctime>
#include <filesystem>

#include "apps.hpp" // shell_quote
#include "config.hpp"
#include "util.hpp"

namespace {
long now_ms() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}
bool safe_name(const std::string& n) {
    if (n.empty()) return false;
    for (char c : n)
        if (!isalnum((unsigned char)c) && c != '-' && c != '_') return false;
    return true;
}
} // namespace

Custom::Custom() { m_timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK); }
Custom::~Custom() {
    if (m_timer >= 0) close(m_timer);
}

std::string Custom::out_path(const std::string& name) const {
    return util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-custom/" + name;
}

void Custom::configure() {
    for (auto it = m_state.begin(); it != m_state.end();) // widgets taken out of the config
        it = config().customs.count(it->first) ? std::next(it) : m_state.erase(it);
    for (auto& [name, c] : config().customs)
        if (safe_name(name) && !c.exec.empty()) run(name);
    arm();
}

void Custom::run(const std::string& name) {
    auto c = config().customs.find(name);
    if (c == config().customs.end() || c->second.exec.empty() || !safe_name(name)) return;
    State& s = m_state[name];
    const long now = now_ms();
    if (s.started && now - s.started < 60000) return; // still running (a slow command doesn't pile up)
    s.started = now;
    s.due     = c->second.interval > 0 ? now + c->second.interval * 1000L : 0;
    const std::string out = out_path(name);
    util::spawn("mkdir -p " + shell_quote(out.substr(0, out.rfind('/'))) + "; ( " + c->second.exec + " ) > " + shell_quote(out + ".part") +
                " 2>/dev/null; mv " + shell_quote(out + ".part") + " " + shell_quote(out) + "; eclipse-msg custom-done " + name);
    arm();
}

bool Custom::on_done(const std::string& name) {
    auto it = m_state.find(name);
    if (it == m_state.end()) return false;
    it->second.started = 0;
    const std::string out = util::read_file(out_path(name)).value_or("");
    Shown s;
    const size_t nl = out.find('\n');
    s.text = util::trim(out.substr(0, nl));
    if (nl != std::string::npos) s.tip = util::trim(out.substr(nl + 1, out.find('\n', nl + 1) - nl - 1));
    if (s.text.size() > 200) s.text.resize(200);
    const bool changed = !(s == it->second.shown);
    it->second.shown   = s;
    return changed;
}

void Custom::on_timer() {
    uint64_t n;
    if (read(m_timer, &n, sizeof n) < 0) {}
    const long now = now_ms();
    for (auto& [name, s] : m_state)
        if (s.due && s.due <= now + 5) run(name);
    arm();
}

void Custom::click(const std::string& name, bool right) {
    auto c = config().customs.find(name);
    if (c == config().customs.end()) return;
    const std::string& cmd = right ? c->second.right_click : c->second.click;
    if (cmd.empty()) return;
    // the click's command, then the widget again (it probably changed what it shows)
    util::spawn("( " + cmd + " ); eclipse-msg custom " + name);
}

const Custom::Shown* Custom::shown(const std::string& name) const {
    auto it = m_state.find(name);
    return it == m_state.end() ? nullptr : &it->second.shown;
}

void Custom::arm() {
    long next = LONG_MAX;
    for (auto& [name, s] : m_state)
        if (s.due) next = std::min(next, s.due);
    itimerspec ts{};
    if (next != LONG_MAX) {
        const long wait = std::max(1L, next - now_ms());
        ts.it_value.tv_sec  = wait / 1000;
        ts.it_value.tv_nsec = (wait % 1000) * 1000000L;
    }
    timerfd_settime(m_timer, 0, &ts, nullptr);
}
