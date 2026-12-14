#pragma once
#include <ctime>
#include <functional>
#include <map>
#include <set>
#include <string>

// Calendar feeds (eclipse.conf: calendar.NAME = URL) fetched with curl in the background
// every 30 minutes, never more than every 5 when one fails; curl reports back through
// `eclipse-msg calendar-done`. Once a minute, on the clock's own wake-up, it says what is
// next (the clock's tooltip) and posts a reminder calendar_remind minutes before each event.
class Agenda {
  public:
    void        configure();          // after eclipse.conf is read
    void        tick();               // fetch what is due (from the slow timer)
    void        on_done();            // a fetch finished
    void        minute();             // the clock's minute: reminders, and what's next
    void        refresh();            // fetch everything now (eclipse-msg calendar refresh)
    std::string next() const { return m_next; } // "CS118 Lecture at 14:00 (in 25 min)", or ""
    std::string today() const;                  // today's events, one per line
    std::string week() const;                   // next 7 days of events, one per line
    std::function<void(const std::string& summary, const std::string& body)> remind;

  private:
    std::map<std::string, long>       m_tried;  // calendar -> when last asked for
    std::set<std::string>             m_busy;
    std::set<std::pair<time_t, std::string>> m_reminded;
    std::string                       m_next;
};
