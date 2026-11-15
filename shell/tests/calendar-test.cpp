// The iCalendar reader (core/calendar) against hand-made feeds with known answers.
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include "calendar.hpp"

static int fails = 0;
static void check(bool ok, const char* what) {
    printf("  %s  %s\n", ok ? "\033[32mok\033[0m  " : "\033[31mFAIL\033[0m", what);
    if (!ok) fails++;
}
static time_t utc(int y, int mo, int d, int h = 0, int mi = 0) {
    tm t{};
    t.tm_year = y - 1900, t.tm_mon = mo - 1, t.tm_mday = d, t.tm_hour = h, t.tm_min = mi;
    return timegm(&t);
}

int main() {
    const std::string head = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\n", tail = "END:VCALENDAR\r\n";
    printf("calendar\n");

    // A lecture every Monday and Wednesday at 14:00 London time, ten times, from 9 March 2026.
    // British Summer Time starts on 29 March: 14:00 is 14:00 UTC before, 13:00 UTC after.
    const std::string lecture = head +
        "BEGIN:VEVENT\r\nUID:cs118\r\nSUMMARY:CS118 Lecture\r\nLOCATION:Room\\, L3\r\n"
        "DTSTART;TZID=Europe/London:20260309T140000\r\nDTEND;TZID=Europe/London:20260309T150000\r\n"
        "RRULE:FREQ=WEEKLY;BYDAY=MO,WE;COUNT=10\r\nEXDATE;TZID=Europe/London:20260311T140000\r\n"
        "END:VEVENT\r\n"
        // the 18th moved to 16:00 (and retitled)
        "BEGIN:VEVENT\r\nUID:cs118\r\nRECURRENCE-ID;TZID=Europe/London:20260318T140000\r\nSUMMARY:CS118 (moved)\r\n"
        "DTSTART;TZID=Europe/London:20260318T160000\r\nDTEND;TZID=Europe/London:20260318T170000\r\nEND:VEVENT\r\n" + tail;
    auto ev = calendar::expand(lecture, "uni", utc(2026, 1, 1), utc(2027, 1, 1));
    check(ev.size() == 9, "weekly MO,WE COUNT=10 less one EXDATE: 9 occurrences");
    check(!ev.empty() && ev[0].start == utc(2026, 3, 9, 14) && ev[0].end == utc(2026, 3, 9, 15), "first at 14:00 GMT, an hour long");
    check(!ev.empty() && ev[0].location == "Room, L3", "escaped comma in LOCATION");
    bool no_11th = true, moved = false, after_dst = false;
    for (auto& e : ev) {
        if (e.start == utc(2026, 3, 11, 14)) no_11th = false;
        if (e.start == utc(2026, 3, 18, 16) && e.title == "CS118 (moved)") moved = true;
        if (e.start == utc(2026, 3, 30, 13)) after_dst = true; // Monday after the clocks go forward: 14:00 BST
    }
    check(no_11th, "EXDATE removes Wednesday the 11th");
    check(moved, "RECURRENCE-ID moves the 18th to 16:00 with its own title");
    check(after_dst, "after the clocks change, still 14:00 London (13:00 UTC)");

    // Outlook's zone names, UNTIL, an all-day event, DURATION, a cancelled one
    const std::string misc = head +
        "BEGIN:VEVENT\r\nUID:a\r\nSUMMARY:Seminar\r\nDTSTART;TZID=GMT Standard Time:20260701T100000\r\nDURATION:PT90M\r\n"
        "RRULE:FREQ=DAILY;INTERVAL=2;UNTIL=20260706T235959Z\r\nEND:VEVENT\r\n"
        "BEGIN:VEVENT\r\nUID:b\r\nSUMMARY:Bank holiday\r\nDTSTART;VALUE=DATE:20260831\r\nDTEND;VALUE=DATE:20260901\r\nEND:VEVENT\r\n"
        "BEGIN:VEVENT\r\nUID:c\r\nSUMMARY:Gone\r\nSTATUS:CANCELLED\r\nDTSTART:20260702T090000Z\r\nEND:VEVENT\r\n"
        "BEGIN:VEVENT\r\nUID:d\r\nSUMMARY:Long title that is\r\n  folded\r\nDTSTART:20260703T090000Z\r\nDTEND:20260703T091500Z\r\n"
        "BEGIN:VALARM\r\nSUMMARY:not the event\r\nEND:VALARM\r\nEND:VEVENT\r\n" + tail;
    ev = calendar::expand(misc, "x", utc(2026, 6, 1), utc(2026, 12, 1));
    int seminars = 0, holidays = 0, gone = 0, folded = 0;
    for (auto& e : ev) {
        if (e.title == "Seminar") {
            seminars++;
            if (seminars == 1) check(e.start == utc(2026, 7, 1, 9) && e.end - e.start == 5400, "\"GMT Standard Time\" in summer is BST; DURATION 90 min");
        }
        if (e.title == "Bank holiday") holidays += e.all_day && e.end - e.start == 86400;
        if (e.title == "Gone") gone++;
        if (e.title == "Long title that is folded") folded++;
    }
    check(seminars == 3, "every other day until the 6th: the 1st, 3rd and 5th");
    check(holidays == 1, "an all-day event lasts the day");
    check(gone == 0, "a cancelled event isn't shown");
    check(folded == 1, "a folded line is joined, and the alarm's SUMMARY isn't the event's");

    // The window: only occurrences overlapping it
    ev = calendar::expand(lecture, "uni", utc(2026, 3, 16), utc(2026, 3, 17));
    check(ev.size() == 1 && ev[0].start == utc(2026, 3, 16, 14), "only what falls in the window asked for");
    printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails;
}
