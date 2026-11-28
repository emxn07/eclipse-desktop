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
    int         wind = -1, humidity = -1, feels = 0; // the day's strongest wind, mean humidity, warmest it feels
    bool operator==(const Day&) const = default;
};
struct Hour {
    std::string time;      // 2026-11-15T14:00 (local)
    int         temp = 0, code = 0;
    bool        day = true;
    bool operator==(const Hour&) const = default;
};
struct Report {
    bool             ok = false;
    std::string      place;              // "London, England"
    int              temp = 0, feels = 0;
    int              code = 0;
    bool             day  = true;
    std::string      unit = "°C";
    int              humidity = -1, wind = -1; // now: %, and in wind_unit
    std::string      wind_unit = "km/h";
    std::vector<Day> days;               // today first
    std::vector<Hour> hours;             // only when read(true): every hour of those days
    long             fetched = 0;        // when (seconds since the epoch)
    bool operator==(const Report&) const = default;
};

std::string dir();          // ~/.cache/eclipse/weather
// What the cache was fetched for (the place, the units, the format), kept in dir()/key: a cache
// for anything else is stale. The one place it is spelt out: eclipsed writes it, the panels check it.
std::string cache_key();
Report      read(bool hourly = false); // what was last fetched; ok = false if nothing yet. hourly: the
                                       // hour by hour forecast too (the dashboard; the bar doesn't keep it)
const char* icon(int code, bool day);
const char* describe(int code); // "Light rain"

} // namespace weather
