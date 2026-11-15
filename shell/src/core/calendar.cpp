#include "calendar.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <chrono>
#include <set>
#include <sstream>

#include "config.hpp"
#include "util.hpp"

namespace calendar {

namespace {

using namespace std::chrono;

// A date-time as an .ics file writes it: 20261116T140000Z, 20261116T140000 (with a TZID, or
// "floating": wherever you are), or 20261116 (a whole day).
struct Stamp {
    int         y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    bool        date_only = false, utc = false, ok = false;
    std::string tzid;
};

std::string param(const std::string& params, const char* key) {
    const std::string k = std::string(";") + key + "=";
    size_t            at = params.find(k);
    if (at == std::string::npos) return "";
    std::string v = params.substr(at + k.size());
    if (!v.empty() && v[0] == '"') return v.substr(1, v.find('"', 1) - 1);
    return v.substr(0, v.find(';'));
}

Stamp parse_stamp(const std::string& params, const std::string& value) {
    Stamp st;
    st.tzid      = param(params, "TZID");
    const auto v = util::trim(value);
    if (v.size() < 8 || sscanf(v.c_str(), "%4d%2d%2d", &st.y, &st.mo, &st.d) != 3) return st;
    if (v.size() >= 15 && v[8] == 'T') {
        if (sscanf(v.c_str() + 9, "%2d%2d%2d", &st.h, &st.mi, &st.s) != 3) return st;
        st.utc = v.size() >= 16 && v[15] == 'Z';
    } else {
        st.date_only = true;
    }
    st.ok = true;
    return st;
}

const time_zone* system_zone() {
    static const time_zone* z = [] {
        try {
            return current_zone();
        } catch (...) { // no /etc/localtime: the C library uses UTC then, and so do we
            return locate_zone("UTC");
        }
    }();
    return z;
}

// IANA names, and the Windows ones Outlook and Exchange (many universities) write
const time_zone* zone_for(const std::string& tzid) {
    if (tzid.empty()) return system_zone();
    static std::map<std::string, const time_zone*> cache;
    if (auto it = cache.find(tzid); it != cache.end()) return it->second;
    static const std::map<std::string, std::string> windows = {
        {"GMT Standard Time", "Europe/London"},       {"Greenwich Standard Time", "Atlantic/Reykjavik"},
        {"W. Europe Standard Time", "Europe/Berlin"}, {"Romance Standard Time", "Europe/Paris"},
        {"Central Europe Standard Time", "Europe/Budapest"}, {"Central European Standard Time", "Europe/Warsaw"},
        {"E. Europe Standard Time", "Europe/Chisinau"}, {"FLE Standard Time", "Europe/Kiev"},
        {"Eastern Standard Time", "America/New_York"}, {"Central Standard Time", "America/Chicago"},
        {"Mountain Standard Time", "America/Denver"}, {"Pacific Standard Time", "America/Los_Angeles"},
        {"India Standard Time", "Asia/Kolkata"},      {"China Standard Time", "Asia/Shanghai"},
        {"Tokyo Standard Time", "Asia/Tokyo"},        {"AUS Eastern Standard Time", "Australia/Sydney"},
        {"UTC", "UTC"},                               {"Coordinated Universal Time", "UTC"},
    };
    const time_zone* z = nullptr;
    try {
        z = locate_zone(tzid);
    } catch (...) {
        if (auto w = windows.find(tzid); w != windows.end()) {
            try { z = locate_zone(w->second); } catch (...) {}
        }
        // "/mozilla.org/20050126_1/Europe/London" and the like: try the end of it
        for (size_t at = tzid.find('/'); !z && at != std::string::npos; at = tzid.find('/', at + 1)) {
            try { z = locate_zone(tzid.substr(at + 1)); } catch (...) {}
        }
    }
    return cache[tzid] = z ? z : system_zone();
}

// A stamp's moment, optionally on another date (repeats keep the time of day and the zone)
time_t moment(const Stamp& st, year_month_day on) {
    const auto tod = std::chrono::hours(st.h) + std::chrono::minutes(st.mi) + std::chrono::seconds(st.s);
    if (st.utc) return system_clock::to_time_t(sys_days(on) + tod);
    const local_seconds lt = local_days(on) + tod;
    const time_zone*    z  = st.date_only ? system_zone() : zone_for(st.tzid);
    return system_clock::to_time_t(z->to_sys(lt, choose::earliest));
}
year_month_day date_of(const Stamp& st) { return year{st.y} / month{(unsigned)st.mo} / day{(unsigned)st.d}; }
time_t         moment(const Stamp& st) { return moment(st, date_of(st)); }

long parse_duration(const std::string& v) { // P1D, PT1H30M, P2W...
    long total = 0, n = 0;
    bool in_time = false, neg = !v.empty() && v[0] == '-';
    for (char c : v) {
        if (isdigit((unsigned char)c)) n = n * 10 + (c - '0');
        else if (c == 'T') in_time = true;
        else if (c == 'W') total += n * 604800, n = 0;
        else if (c == 'D') total += n * 86400, n = 0;
        else if (c == 'H') total += n * 3600, n = 0;
        else if (c == 'M' && in_time) total += n * 60, n = 0;
        else if (c == 'S') total += n, n = 0;
    }
    return neg ? -total : total;
}

std::string unescape(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char n = s[++i];
            o += n == 'n' || n == 'N' ? ' ' : n;
        } else {
            o += s[i];
        }
    }
    return util::trim(o);
}

struct Raw {
    std::string        uid, title, location, rrule;
    Stamp              start, end, recurrence_id;
    long               duration  = -1;
    bool               cancelled = false;
    std::vector<Stamp> exdates;
};

std::vector<Raw> parse(const std::string& text) {
    // Unfold: a line starting with a space or tab continues the one before
    std::vector<std::string> lines;
    std::istringstream       in(text);
    for (std::string l; std::getline(in, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty() && (l[0] == ' ' || l[0] == '\t') && !lines.empty()) lines.back() += l.substr(1);
        else lines.push_back(l);
    }
    std::vector<Raw> out;
    Raw              cur;
    int              depth = 0; // inside a VEVENT (and not inside its VALARM)
    for (auto& l : lines) {
        if (l == "BEGIN:VEVENT") { cur = Raw{}; depth = 1; continue; }
        if (depth == 0) continue;
        if (l.rfind("BEGIN:", 0) == 0) { depth++; continue; }
        if (l.rfind("END:", 0) == 0) {
            if (--depth == 0 && cur.start.ok && !cur.cancelled) out.push_back(cur);
            continue;
        }
        if (depth != 1) continue;
        // NAME;PARAMS:VALUE (a colon inside quotes belongs to a parameter)
        size_t colon = std::string::npos;
        bool   quoted = false;
        for (size_t i = 0; i < l.size(); i++) {
            if (l[i] == '"') quoted = !quoted;
            else if (l[i] == ':' && !quoted) { colon = i; break; }
        }
        if (colon == std::string::npos) continue;
        const std::string head = l.substr(0, colon), value = l.substr(colon + 1);
        const size_t      semi = head.find(';');
        const std::string name = head.substr(0, semi), params = semi == std::string::npos ? "" : head.substr(semi);
        if (name == "SUMMARY") cur.title = unescape(value);
        else if (name == "LOCATION") cur.location = unescape(value);
        else if (name == "UID") cur.uid = value;
        else if (name == "DTSTART") cur.start = parse_stamp(params, value);
        else if (name == "DTEND") cur.end = parse_stamp(params, value);
        else if (name == "DURATION") cur.duration = parse_duration(value);
        else if (name == "RRULE") cur.rrule = value;
        else if (name == "RECURRENCE-ID") cur.recurrence_id = parse_stamp(params, value);
        else if (name == "STATUS") cur.cancelled = value == "CANCELLED";
        else if (name == "EXDATE") {
            std::stringstream ss(value);
            for (std::string v; std::getline(ss, v, ',');)
                if (auto st = parse_stamp(params, v); st.ok) cur.exdates.push_back(st);
        }
    }
    return out;
}

std::map<std::string, std::string> rule_parts(const std::string& rrule) {
    std::map<std::string, std::string> m;
    std::stringstream                  ss(rrule);
    for (std::string kv; std::getline(ss, kv, ';');)
        if (auto eq = kv.find('='); eq != std::string::npos) m[kv.substr(0, eq)] = kv.substr(eq + 1);
    return m;
}

std::vector<Event> expand_raw(const std::vector<Raw>& raws, const std::string& source, time_t from, time_t to) {
    std::vector<Event> out;
    // Occurrences moved or changed on their own replace the ones the rule would make
    std::set<std::pair<std::string, time_t>> replaced;
    for (auto& r : raws)
        if (r.recurrence_id.ok) replaced.insert({r.uid, moment(r.recurrence_id)});

    for (auto& r : raws) {
        const time_t first  = moment(r.start);
        long         length = r.end.ok ? (long)(moment(r.end) - first) : r.duration >= 0 ? r.duration : r.start.date_only ? 86400 : 0;
        if (length < 0) length = 0;
        auto add = [&](time_t s) {
            if (s + std::max(length, 1L) <= from || s >= to) return;
            out.push_back({r.title.empty() ? "(no title)" : r.title, r.location, source, s, s + length, r.start.date_only});
        };
        if (r.rrule.empty() || r.recurrence_id.ok) { add(first); continue; }

        auto        rule     = rule_parts(r.rrule);
        const auto  freq     = rule["FREQ"];
        const int   interval = std::max(1, atoi(rule.count("INTERVAL") ? rule["INTERVAL"].c_str() : "1"));
        const long  count    = rule.count("COUNT") ? atol(rule["COUNT"].c_str()) : -1;
        time_t      until    = std::numeric_limits<time_t>::max();
        if (rule.count("UNTIL")) {
            Stamp u = parse_stamp("", rule["UNTIL"]);
            if (u.ok) until = u.date_only ? moment(u) + 86399 : u.utc ? moment(u) : moment(Stamp{u.y, u.mo, u.d, u.h, u.mi, u.s, false, false, true, r.start.tzid});
        }
        std::set<time_t> skip;
        for (auto& x : r.exdates) skip.insert(x.date_only && !r.start.date_only ? moment(r.start, date_of(x)) : moment(x));

        // Weekdays for WEEKLY;BYDAY=MO,WE (an ordinal like 2TU is a monthly rule we don't do)
        std::vector<int> weekdays; // 0 = Monday
        if (rule.count("BYDAY")) {
            static const char* names[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
            std::stringstream  ss(rule["BYDAY"]);
            for (std::string d; std::getline(ss, d, ',');)
                for (int i = 0; i < 7; i++)
                    if (d == names[i]) weekdays.push_back(i);
            std::sort(weekdays.begin(), weekdays.end());
        }
        const year_month_day start_day = date_of(r.start);
        long                 made = 0;
        auto emit = [&](year_month_day d) -> bool { // false: stop
            if (!d.ok()) return true;           // the 31st of a short month: no occurrence that month
            if (sys_days(d) < sys_days(start_day)) return true;
            const time_t s = moment(r.start, d);
            if (s > until || (count >= 0 && made >= count) || s >= to) return false;
            made++;
            if (!skip.count(s) && !replaced.count({r.uid, s})) add(s);
            return true;
        };
        bool go = true;
        for (int step = 0; go && step < 20000; step++) {
            if (freq == "DAILY") {
                go = emit(year_month_day{sys_days(start_day) + std::chrono::days(step * interval)});
            } else if (freq == "WEEKLY") {
                const sys_days monday = sys_days(start_day) - std::chrono::days((weekday(sys_days(start_day)).iso_encoding() - 1)) + std::chrono::days(7L * step * interval);
                if (weekdays.empty()) go = emit(year_month_day{sys_days(start_day) + std::chrono::days(7L * step * interval)});
                else for (int wd : weekdays) if (go) go = emit(year_month_day{monday + std::chrono::days(wd)});
            } else if (freq == "MONTHLY") {
                if (step > 0 && rule.count("BYDAY")) break; // "second Tuesday": only the first is shown
                go = emit(start_day + std::chrono::months(step * interval));
            } else if (freq == "YEARLY") {
                go = emit(start_day + std::chrono::years(step * interval));
            } else {
                add(first);
                break;
            }
        }
    }
    return out;
}

struct Cached {
    long             mtime = -1;
    std::vector<Raw> raws;
};

} // namespace

std::string dir() { return util::env_or("XDG_CACHE_HOME", util::home() + "/.cache") + "/eclipse/calendar"; }

bool is_url(const std::string& where) {
    return where.rfind("http://", 0) == 0 || where.rfind("https://", 0) == 0 || where.rfind("webcal://", 0) == 0;
}

std::string file_for(const std::string& name, const std::string& where) {
    return is_url(where) ? dir() + "/" + name + ".ics" : expand_home(where);
}

std::vector<Event> expand(const std::string& text, const std::string& source, time_t from, time_t to) {
    auto out = expand_raw(parse(text), source, from, to);
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<Event> between(time_t from, time_t to) {
    static std::map<std::string, Cached> cache; // by file
    std::vector<Event>                   out;
    for (auto& [name, where] : config().calendars) {
        const std::string f = file_for(name, where);
        struct stat       st{};
        if (stat(f.c_str(), &st) != 0) continue;
        Cached& c = cache[f];
        if (c.mtime != (long)st.st_mtime) {
            c.raws  = parse(util::read_file(f).value_or(""));
            c.mtime = st.st_mtime;
        }
        auto ev = expand_raw(c.raws, name, from, to);
        out.insert(out.end(), ev.begin(), ev.end());
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace calendar
