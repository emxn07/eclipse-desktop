#include "agenda.hpp"

#include <sys/stat.h>

#include <cstdio>
#include <filesystem>

#include "apps.hpp" // shell_quote
#include "calendar.hpp"
#include "config.hpp"
#include "util.hpp"

namespace {
constexpr long FRESH = 30 * 60, RETRY = 5 * 60;

std::string hm(time_t t) {
    char buf[16];
    tm   lt;
    localtime_r(&t, &lt);
    strftime(buf, sizeof buf, "%H:%M", &lt);
    return buf;
}
} // namespace

void Agenda::configure() {
    for (auto it = m_tried.begin(); it != m_tried.end();) // calendars taken out of the config
        it = config().calendars.count(it->first) ? std::next(it) : m_tried.erase(it);
    tick();
    minute();
}

void Agenda::refresh() {
    m_tried.clear();
    std::error_code ec;
    for (auto& [name, where] : config().calendars) // make them look old
        if (calendar::is_url(where)) std::filesystem::last_write_time(calendar::file_for(name, where), std::filesystem::file_time_type::min(), ec);
    tick();
}

void Agenda::tick() {
    const long now = time(nullptr);
    for (auto& [name, where] : config().calendars) {
        if (!calendar::is_url(where) || m_busy.count(name)) continue;
        const std::string f = calendar::file_for(name, where);
        struct stat       st{};
        const bool        fresh = stat(f.c_str(), &st) == 0 && now - st.st_mtime < FRESH;
        if (fresh || now - m_tried[name] < RETRY) continue;
        m_tried[name] = now;
        m_busy.insert(name);
        std::string url = where;
        if (url.rfind("webcal://", 0) == 0) url = "https://" + url.substr(9);
        util::spawn("mkdir -p " + shell_quote(calendar::dir()) + " && curl -sfL --connect-timeout 5 --max-time 30 --retry 2 -o " +
                    shell_quote(f + ".part") + " " + shell_quote(url) + " && mv " + shell_quote(f + ".part") + " " + shell_quote(f) +
                    "; eclipse-msg calendar-done " + shell_quote(name));
    }
}

void Agenda::on_done() {
    m_busy.clear(); // one finished; the rest report too, and tick() won't start a second fetch of a fresh file
    minute();
}

void Agenda::minute() {
    m_next.clear();
    if (config().calendars.empty()) return;
    const time_t now    = time(nullptr);
    const int    remind = config().calendar_remind;
    for (auto& e : calendar::between(now, now + 7 * 86400)) {
        if (e.all_day) continue;
        // Reminders: the minute that is `remind` minutes before it starts
        const long until = (long)(e.start - now);
        if (remind > 0 && until > (remind - 1) * 60 && until <= remind * 60 && m_reminded.insert({e.start, e.title}).second && this->remind)
            this->remind("In " + std::to_string((until + 59) / 60) + " min: " + e.title,
                         hm(e.start) + "–" + hm(e.end) + (e.location.empty() ? "" : "  ·  " + e.location));
        if (m_next.empty() && e.start >= now) {
            const long mins = until / 60;
            std::string when = mins < 60 ? "in " + std::to_string(mins) + " min"
                             : mins < 24 * 60 ? "in " + std::to_string(mins / 60) + " h " + std::to_string(mins % 60) + " min"
                             : "";
            char day[32];
            tm   lt;
            localtime_r(&e.start, &lt);
            strftime(day, sizeof day, "%a %d %b ", &lt);
            m_next = e.title + " at " + (mins >= 24 * 60 ? std::string(day) : "") + hm(e.start) + (when.empty() ? "" : " (" + when + ")");
        }
    }
    if (m_reminded.size() > 500) m_reminded.clear();
}

namespace {
std::string format_event(const calendar::Event& e, bool with_day) {
    std::string line;
    if (with_day) {
        char day[32];
        tm   lt{};
        localtime_r(&e.start, &lt);
        strftime(day, sizeof day, "%a %d %b  ", &lt);
        line += day;
    }
    line += e.all_day ? "All day" : hm(e.start) + "–" + hm(e.end);
    line += "  " + e.title;
    if (!e.location.empty()) line += " (" + e.location + ")";
    return line;
}

time_t local_midnight() {
    const time_t now = time(nullptr);
    tm           lt{};
    localtime_r(&now, &lt);
    lt.tm_hour = 0;
    lt.tm_min  = 0;
    lt.tm_sec  = 0;
    return mktime(&lt);
}
} // namespace

std::string Agenda::today() const {
    if (config().calendars.empty()) return "";
    const time_t start = local_midnight();
    std::string  out;
    for (auto& e : calendar::between(start, start + 86400)) {
        if (!out.empty()) out += '\n';
        out += format_event(e, false);
    }
    return out;
}

std::string Agenda::week() const {
    if (config().calendars.empty()) return "";
    const time_t start = local_midnight();
    std::string  out;
    for (auto& e : calendar::between(start, start + 7 * 86400)) {
        if (!out.empty()) out += '\n';
        out += format_event(e, true);
    }
    return out;
}
