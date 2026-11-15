#pragma once
#include <string>

#include "weather.hpp"

// Fetches the weather for the `weather` widget: in the background with curl, every 30
// minutes, never more often than every 5 when it fails. A place name in weather_location is
// looked up once (Open-Meteo's geocoding) and remembered. curl reports back through
// `eclipse-msg weather-done`, so nothing here waits or polls.
class Forecast {
  public:
    void configure(bool wanted);  // after eclipse.conf is read: is the widget on the bar?
    bool tick();                  // fetch if it's time; true if what we show changed
    bool on_done();               // curl finished (eclipse-msg weather-done)
    void refresh();               // fetch now (eclipse-msg weather refresh)
    const weather::Report& report() const { return m_report; }
    const std::string&     problem() const { return m_problem; } // why there is nothing to show

  private:
    bool        reread();
    void        fetch_place(const std::string& query);
    void        fetch_forecast(double lat, double lon, const std::string& key);
    std::string key() const;

    bool            m_wanted = false;
    bool            m_busy   = false;
    long            m_last_try = 0;
    weather::Report m_report;
    std::string     m_problem;
};
