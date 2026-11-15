#pragma once
#include <ctime>
#include <map>
#include <string>
#include <vector>

// Events from iCalendar (.ics) feeds: a university timetable, a Google or Outlook calendar's
// "secret address in iCal format", or a file. eclipse.conf names them (`calendar.NAME = URL
// or path`); eclipsed fetches the URLs every 30 minutes into ~/.cache/eclipse/calendar/.
//
// Understood: one-off and all-day events, DTEND or DURATION, time zones (IANA names, the
// common Windows ones Outlook writes, UTC, floating), repeats (RRULE: daily, weekly with
// BYDAY, monthly by date, yearly; INTERVAL, COUNT, UNTIL), EXDATE, and single occurrences
// moved or changed (RECURRENCE-ID). Not understood: monthly "second Tuesday" style rules
// (those show their first occurrence only) and VTODO / VJOURNAL.
namespace calendar {

struct Event {
    std::string title, location, source; // source: the NAME in calendar.NAME
    time_t      start = 0, end = 0;      // seconds since the epoch
    bool        all_day = false;
    bool operator<(const Event& o) const { return start < o.start || (start == o.start && title < o.title); }
};

std::string dir(); // ~/.cache/eclipse/calendar

// Where calendar.NAME's events are read from: the fetched copy for a URL, the path for a file.
std::string file_for(const std::string& name, const std::string& where);
bool        is_url(const std::string& where);

// Every occurrence overlapping [from, to), sorted, from all the calendars in eclipse.conf.
// The files are parsed once and again only when one changes.
std::vector<Event> between(time_t from, time_t to);

// Exposed for tests: parse one file's text
struct Parsed;
std::vector<Event> expand(const std::string& ics_text, const std::string& source, time_t from, time_t to);

} // namespace calendar
