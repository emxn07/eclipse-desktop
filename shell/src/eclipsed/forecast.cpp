#include "forecast.hpp"

#include <sys/stat.h>

#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include "apps.hpp" // shell_quote
#include "config.hpp"
#include "util.hpp"

namespace {

constexpr long FRESH = 30 * 60, RETRY = 5 * 60;

std::string url_encode(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
        else {
            char b[4];
            snprintf(b, sizeof b, "%%%02X", c);
            out += b;
        }
    }
    return out;
}

long mtime(const std::string& path) {
    struct stat st{};
    return stat(path.c_str(), &st) == 0 ? st.st_mtime : 0;
}

// "51.5,-0.12" is a place already
bool coords(const std::string& s, double& lat, double& lon) {
    return sscanf(s.c_str(), "%lf , %lf", &lat, &lon) == 2 && lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180;
}

} // namespace

std::string Forecast::key() const {
    return util::trim(config().weather_location) + "|" + config().weather_units + "|2"; // 2: with hourly, wind, humidity
}

void Forecast::configure(bool wanted) {
    m_wanted = wanted;
    if (wanted) {
        m_last_try = 0; // a changed place or unit is worth asking about at once
        reread();
        tick();
    }
}

bool Forecast::reread() {
    auto r = weather::read();
    // Only a forecast for what is set now counts (the place or units may just have changed)
    if (util::read_file(weather::dir() + "/key").value_or("") != key()) r = weather::Report{};
    if (r == m_report) return false;
    m_report = r;
    return true;
}

void Forecast::refresh() {
    m_last_try = 0;
    std::remove((weather::dir() + "/key").c_str());
    tick();
}

bool Forecast::tick() {
    if (!m_wanted || m_busy) return false;
    const std::string loc = util::trim(config().weather_location);
    if (loc.empty()) {
        const bool changed = m_problem.empty();
        m_problem = "Where are you? Set weather_location (a town, or latitude,longitude) in ~/.config/eclipse/eclipse.conf";
        return changed;
    }
    const long now = time(nullptr);
    if (now - m_last_try < RETRY) return false;
    const std::string d = weather::dir();

    // Where: from the place file, if it was made for this name
    double lat = 0, lon = 0;
    if (!coords(loc, lat, lon)) {
        try {
            auto p = nlohmann::json::parse(util::read_file(d + "/place.json").value_or("{}"));
            if (p.value("query", "") != loc) {
                m_last_try = now;
                fetch_place(loc);
                return false;
            }
            if (p.value("missing", false)) {
                const bool changed = m_problem.empty();
                m_problem = "Open-Meteo doesn't know \"" + loc + "\". Try a nearby town, or latitude,longitude";
                return changed;
            }
            lat = p.value("lat", 0.0), lon = p.value("lon", 0.0);
        } catch (...) {
            m_last_try = now;
            fetch_place(loc);
            return false;
        }
    } else if (util::read_file(d + "/place.json").value_or("").find("\"query\":\"" + loc + "\"") == std::string::npos) {
        std::error_code ec; // given as coordinates: nothing to look up
        std::filesystem::create_directories(d, ec);
        std::ofstream(d + "/place.json") << nlohmann::json{{"query", loc}, {"name", loc}, {"lat", lat}, {"lon", lon}}.dump();
    }
    m_problem.clear();
    if (util::read_file(d + "/key").value_or("") == key() && now - mtime(d + "/forecast.json") < FRESH) return false;
    m_last_try = now;
    fetch_forecast(lat, lon, key());
    return false;
}

void Forecast::fetch_place(const std::string& query) {
    const std::string d = weather::dir(), f = d + "/geo.json";
    m_busy = true;
    util::spawn("mkdir -p " + shell_quote(d) + " && curl -sf --connect-timeout 5 --max-time 12 --retry 2 -o " + shell_quote(f + ".part") + " " +
                shell_quote("https://geocoding-api.open-meteo.com/v1/search?count=1&format=json&name=" + url_encode(query)) +
                " && mv " + shell_quote(f + ".part") + " " + shell_quote(f) + "; eclipse-msg weather-done " + shell_quote(query));
}

void Forecast::fetch_forecast(double lat, double lon, const std::string& k) {
    const std::string d = weather::dir(), f = d + "/forecast.json";
    char              where[96];
    snprintf(where, sizeof where, "latitude=%.4f&longitude=%.4f", lat, lon);
    std::string url = std::string("https://api.open-meteo.com/v1/forecast?") + where +
                      "&current=temperature_2m,apparent_temperature,weather_code,is_day,relative_humidity_2m,wind_speed_10m"
                      "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,"
                      "wind_speed_10m_max,relative_humidity_2m_mean,apparent_temperature_max"
                      "&hourly=temperature_2m,weather_code,is_day"
                      "&timezone=auto&forecast_days=6";
    if (config().weather_units == "fahrenheit") url += "&temperature_unit=fahrenheit&wind_speed_unit=mph";
    m_busy = true;
    util::spawn("mkdir -p " + shell_quote(d) + " && curl -sf --connect-timeout 5 --max-time 12 --retry 2 -o " + shell_quote(f + ".part") + " " + shell_quote(url) +
                " && mv " + shell_quote(f + ".part") + " " + shell_quote(f) + " && printf %s " + shell_quote(k) + " > " +
                shell_quote(d + "/key") + "; eclipse-msg weather-done");
}

bool Forecast::on_done() {
    m_busy = false;
    const std::string d = weather::dir();
    // A place name was looked up: keep the answer, with the name it was for
    if (auto geo = util::read_file(d + "/geo.json")) {
        const std::string loc = util::trim(config().weather_location);
        try {
            auto        j = nlohmann::json::parse(*geo);
            nlohmann::json place{{"query", loc}};
            if (j.contains("results") && !j["results"].empty()) {
                auto&       r    = j["results"][0];
                std::string name = r.value("name", loc);
                if (r.contains("country") && r["country"].is_string()) name += ", " + r["country"].get<std::string>();
                place["name"] = name;
                place["lat"]  = r.value("latitude", 0.0);
                place["lon"]  = r.value("longitude", 0.0);
            } else {
                place["missing"] = true;
            }
            std::ofstream(d + "/place.json") << place.dump();
        } catch (...) {
        }
        std::remove((d + "/geo.json").c_str());
        m_last_try = 0; // now the forecast
    }
    bool changed = reread();
    changed |= tick();
    return changed;
}
