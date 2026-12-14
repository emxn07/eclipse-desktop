#pragma once
#include <ctime>
#include <map>
#include <string>
#include <vector>

// Scheduled daily briefings (eclipse.conf: agent_briefing) and user-defined routines
// (~/.config/eclipse/agent-routines). Checked on eclipsed's minute clock and on unlock;
// costs nothing when none are configured and never polls or forks until a routine is due.
class Routines {
  public:
    void reload();
    void check_minute(bool locked, bool agent_busy);
    void check_unlock(bool agent_busy);

  private:
    struct Entry {
        std::string name;
        int         minute = -1;   // 0..1439 for HH:MM, or -1 for "unlock"
        unsigned    days   = 0x7f; // bitmask of tm_wday (0=Sun..6=Sat)
        bool        enabled = true;
    };

    void ensure_loaded();
    void load_state();
    void save_state() const;
    bool try_briefing(const std::string& today, const tm& lt, bool on_unlock, bool locked);
    bool try_entries(const std::string& today, const tm& lt, bool on_unlock);

    std::vector<Entry>               m_entries;
    std::map<std::string, std::string> m_last_date;
    long                             m_mtime_sec       = -1;
    long                             m_mtime_nsec      = -1;
    long                             m_state_sec       = -1;
    long                             m_state_nsec      = -1;
    std::string                      m_briefing_date;
};
