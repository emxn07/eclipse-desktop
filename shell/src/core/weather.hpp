#pragma once
#include <string>
#include <vector>

// The weather, from Open-Meteo (free, no account or key). eclipsed fetches it in the
// background every 30 minutes while the `weather` widget is on the bar, into
// ~/.cache/eclipse/weather/; the bar and the weather panel read it from there.
namespace weather {

struct Day {
    std::string date;      // 2026-11-15
    int         code = 0;  // WMO weather code
    int         hi = 0, lo = 0;
    int         rain = -1; // chance of rain, %; -1: not given
    bool operator==(const Day&) const = default;
};
struct Report {
    bool             ok = false;
    std::string      place;              // "London, England"
    int              temp = 0, feels = 0;
    int              code = 0;
    bool             day  = true;
    std::string      unit = "°C";
    std::vector<Day> days;               // today first
    long             fetched = 0;        // when (seconds since the epoch)
    bool operator==(const Report&) const = default;
};

std::string dir();          // ~/.cache/eclipse/weather
Report      read();         // what was last fetched; ok = false if nothing yet
const char* icon(int code, bool day);
const char* describe(int code); // "Light rain"

} // namespace weather
