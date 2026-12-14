#include "routines.hpp"

#include <sys/stat.h>

#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "apps.hpp" // shell_quote
#include "config.hpp"
#include "util.hpp"

namespace {
std::string routines_path() {
    return util::env_or("XDG_CONFIG_HOME", util::home() + "/.config") + "/eclipse/agent-routines";
}

std::string state_dir() {
    return util::env_or("XDG_STATE_HOME", util::home() + "/.local/state") + "/eclipse";
}

std::string state_path() { return state_dir() + "/agent-routines-state"; }
std::string briefing_date_path() { return state_dir() + "/agent-briefing-date"; }

std::string lower_str(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// Parse "HH:MM" -> 0..1439, or -1 if invalid.
int parse_hhmm(const std::string& raw) {
    const std::string s = util::trim(raw);
    if (s.size() != 5 || s[2] != ':') return -1;
    if (!std::isdigit((unsigned char)s[0]) || !std::isdigit((unsigned char)s[1]) ||
        !std::isdigit((unsigned char)s[3]) || !std::isdigit((unsigned char)s[4]))
        return -1;
    const int h = (s[0] - '0') * 10 + (s[1] - '0');
    const int m = (s[3] - '0') * 10 + (s[4] - '0');
    if (h < 0 || h > 23 || m < 0 || m > 59) return -1;
    return h * 60 + m;
}

unsigned parse_days(const std::string& raw) {
    const std::string s = lower_str(util::trim(raw));
    if (s.empty() || s == "*" || s == "daily" || s == "everyday") return 0x7f;
    if (s == "weekdays" || s == "mon-fri") return (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5);
    if (s == "weekends" || s == "sat-sun") return (1u << 0) | (1u << 6);
    static const char* const names[7] = {"sun", "mon", "tue", "wed", "thu", "fri", "sat"};
    unsigned                 mask     = 0;
    std::istringstream       ss(s);
    for (std::string tok; std::getline(ss, tok, ',');) {
        tok = util::trim(tok);
        for (int i = 0; i < 7; ++i)
            if (tok == names[i] || tok.rfind(names[i], 0) == 0) mask |= (1u << i);
    }
    return mask;
}

std::string today_str(const tm& lt) {
    char buf[16];
    strftime(buf, sizeof buf, "%Y-%m-%d", &lt);
    return buf;
}

void write_atomic(const std::string& path, const std::string& content) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    const std::string tmp = path + ".tmp";
    std::ofstream     out(tmp);
    if (!out) return;
    out << content;
    out.close();
    std::filesystem::rename(tmp, path, ec);
}
} // namespace

void Routines::reload() {
    m_mtime_sec  = -1;
    m_mtime_nsec = -1;
    m_state_sec  = -1;
    m_state_nsec = -1;
    m_briefing_date.clear();
    ensure_loaded();
}

void Routines::ensure_loaded() {
    const std::string path = routines_path();
    struct stat       st{};
    if (stat(path.c_str(), &st) != 0) {
        m_entries.clear();
        m_mtime_sec  = -1;
        m_mtime_nsec = -1;
        return;
    }
    if (st.st_mtim.tv_sec != m_mtime_sec || st.st_mtim.tv_nsec != m_mtime_nsec) {
        m_mtime_sec  = st.st_mtim.tv_sec;
        m_mtime_nsec = st.st_mtim.tv_nsec;
        m_entries.clear();

        auto text = util::read_file(path);
        if (text) {
            std::istringstream in(*text);
            for (std::string line; std::getline(in, line);) {
                line = util::trim(line);
                if (line.empty() || line[0] == '#') continue;
                std::vector<std::string> cols;
                for (size_t a = 0; cols.size() < 4;) {
                    const size_t b = line.find('|', a);
                    if (b == std::string::npos) break;
                    cols.push_back(util::trim(line.substr(a, b - a)));
                    a = b + 1;
                    if (cols.size() == 4) cols.push_back(util::trim(line.substr(a)));
                }
                if (cols.size() < 5 || cols[0].empty() || cols[4].empty()) continue;
                const std::string sched = lower_str(cols[1]);
                const int         min   = sched == "unlock" ? -1 : parse_hhmm(sched);
                if (sched != "unlock" && min < 0) continue;
                const std::string en = lower_str(cols[3]);
                Entry             e;
                e.name    = cols[0];
                e.minute  = min;
                e.days    = parse_days(cols[2]);
                e.enabled = (en == "on" || en == "true" || en == "1");
                if (e.days != 0) m_entries.push_back(std::move(e));
            }
        }
    }
    if (!m_entries.empty()) load_state();
}

void Routines::load_state() {
    const std::string sp = state_path();
    struct stat       st{};
    if (stat(sp.c_str(), &st) != 0) {
        m_last_date.clear();
        m_state_sec  = -1;
        m_state_nsec = -1;
        return;
    }
    if (st.st_mtim.tv_sec == m_state_sec && st.st_mtim.tv_nsec == m_state_nsec) return;
    m_state_sec  = st.st_mtim.tv_sec;
    m_state_nsec = st.st_mtim.tv_nsec;
    m_last_date.clear();
    auto text = util::read_file(sp);
    if (!text) return;
    std::istringstream in(*text);
    for (std::string line; std::getline(in, line);) {
        const size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        const std::string k = util::trim(line.substr(0, tab));
        const std::string v = util::trim(line.substr(tab + 1));
        if (!k.empty() && !v.empty()) m_last_date[k] = v;
    }
}

void Routines::save_state() const {
    std::string out;
    for (auto& [k, v] : m_last_date) out += k + "\t" + v + "\n";
    write_atomic(state_path(), out);
}

bool Routines::try_briefing(const std::string& today, const tm& lt, bool on_unlock, bool locked) {
    const std::string cfg = lower_str(util::trim(config().agent_briefing));
    if (cfg.empty() || cfg == "off") return false;
    if (m_briefing_date == today) return false;
    // Check disk in case `eclipse-agent briefing` was run manually earlier today.
    m_briefing_date = util::trim(util::read_file(briefing_date_path()).value_or(""));
    if (m_briefing_date == today) return false;

    bool due = false;
    if (cfg == "on" || cfg == "unlock") {
        due = on_unlock && lt.tm_hour >= 5;
    } else {
        const int target = parse_hhmm(cfg);
        due              = !on_unlock && !locked && target >= 0 && (lt.tm_hour * 60 + lt.tm_min) >= target;
    }
    if (!due) return false;

    m_briefing_date = today;
    write_atomic(briefing_date_path(), today + "\n");
    util::spawn("eclipse-agent briefing");
    return true;
}

bool Routines::try_entries(const std::string& today, const tm& lt, bool on_unlock) {
    if (m_entries.empty()) return false;
    const unsigned day_bit = 1u << lt.tm_wday;
    const int      now_min = lt.tm_hour * 60 + lt.tm_min;
    for (const auto& e : m_entries) {
        if (!e.enabled || !(e.days & day_bit)) continue;
        if (on_unlock ? (e.minute >= 0) : (e.minute < 0 || now_min < e.minute)) continue;
        auto it = m_last_date.find(e.name);
        if (it != m_last_date.end() && it->second == today) continue;
        m_last_date[e.name] = today;
        save_state();
        util::spawn("eclipse-agent routine run " + shell_quote(e.name));
        return true;
    }
    return false;
}

void Routines::check_minute(bool locked, bool agent_busy) {
    ensure_loaded();
    if (agent_busy) return;
    const time_t now = time(nullptr);
    tm           lt{};
    localtime_r(&now, &lt);
    const std::string today = today_str(lt);
    if (try_briefing(today, lt, false, locked)) return;
    if (!locked) try_entries(today, lt, false);
}

void Routines::check_unlock(bool agent_busy) {
    ensure_loaded();
    if (agent_busy) return;
    const time_t now = time(nullptr);
    tm           lt{};
    localtime_r(&now, &lt);
    const std::string today = today_str(lt);
    if (try_briefing(today, lt, true, false)) return;
    try_entries(today, lt, true);
}
