#include "weather.hpp"

#include "config.hpp"

#include <sys/stat.h>

#include <cmath>
#include <nlohmann/json.hpp>

#include "util.hpp"

namespace weather {

std::string dir() { return util::env_or("XDG_CACHE_HOME", util::home() + "/.cache") + "/eclipse/weather"; }

std::string cache_key() {
    return util::trim(config().weather_location) + "|" + config().weather_units + "|2"; // 2: with hourly, wind, humidity
}

Report read(bool hourly) {
    Report r;
    auto   text = util::read_file(dir() + "/forecast.json");
    auto   meta = util::read_file(dir() + "/place.json");
    if (!text || !meta) return r;
    try {
        auto j     = nlohmann::json::parse(*text);
        auto place = nlohmann::json::parse(*meta);
        auto& cur  = j.at("current");
        r.place    = place.value("name", "");
        r.temp     = (int)std::lround(cur.at("temperature_2m").get<double>());
        r.feels    = (int)std::lround(cur.value("apparent_temperature", cur.at("temperature_2m").get<double>()));
        r.code     = cur.value("weather_code", 0);
        r.day      = cur.value("is_day", 1) != 0;
        r.unit     = j.value("current_units", nlohmann::json::object()).value("temperature_2m", "°C");
        auto num   = [](const nlohmann::json& o, const char* k, int fallback) {
            return o.contains(k) && o[k].is_number() ? (int)std::lround(o[k].get<double>()) : fallback;
        };
        r.humidity  = num(cur, "relative_humidity_2m", -1);
        r.wind      = num(cur, "wind_speed_10m", -1);
        r.wind_unit = j.value("current_units", nlohmann::json::object()).value("wind_speed_10m", "km/h");
        auto& d    = j.at("daily");
        for (size_t i = 0; i < d.at("time").size(); i++) {
            Day day;
            day.date = d["time"][i].get<std::string>();
            day.code = d["weather_code"][i].is_number() ? d["weather_code"][i].get<int>() : 0;
            day.hi   = d["temperature_2m_max"][i].is_number() ? (int)std::lround(d["temperature_2m_max"][i].get<double>()) : 0;
            day.lo   = d["temperature_2m_min"][i].is_number() ? (int)std::lround(d["temperature_2m_min"][i].get<double>()) : 0;
            if (d.contains("precipitation_probability_max") && d["precipitation_probability_max"][i].is_number())
                day.rain = d["precipitation_probability_max"][i].get<int>();
            auto at = [&](const char* k, int fallback) {
                return d.contains(k) && d[k].size() > i && d[k][i].is_number() ? (int)std::lround(d[k][i].get<double>()) : fallback;
            };
            day.wind     = at("wind_speed_10m_max", -1);
            day.humidity = at("relative_humidity_2m_mean", -1);
            day.feels    = at("apparent_temperature_max", day.hi);
            r.days.push_back(day);
        }
        if (hourly && j.contains("hourly")) {
            auto& h = j["hourly"];
            for (size_t i = 0; i < h.at("time").size(); i++) {
                Hour hr;
                hr.time = h["time"][i].get<std::string>();
                hr.temp = h["temperature_2m"][i].is_number() ? (int)std::lround(h["temperature_2m"][i].get<double>()) : 0;
                hr.code = h["weather_code"][i].is_number() ? h["weather_code"][i].get<int>() : 0;
                hr.day  = !h.contains("is_day") || !h["is_day"][i].is_number() || h["is_day"][i].get<int>() != 0;
                r.hours.push_back(hr);
            }
        }
        struct stat st{};
        if (stat((dir() + "/forecast.json").c_str(), &st) == 0) r.fetched = st.st_mtime;
        r.ok = true;
    } catch (...) {
        r = Report{};
    }
    return r;
}

// Material Design weather glyphs (Nerd Font)
const char* icon(int code, bool day) {
    if (code == 0) return day ? "\U000F0599" : "\U000F0594";       // sunny / night
    if (code <= 2) return day ? "\U000F0595" : "\U000F0F31";       // partly cloudy / night partly cloudy
    if (code == 3) return "\U000F0590";                             // cloudy
    if (code == 45 || code == 48) return "\U000F0591";              // fog
    if (code >= 51 && code <= 67) return code >= 65 || code == 57 || code == 67 ? "\U000F0596" : "\U000F0597"; // pouring / rainy
    if (code >= 71 && code <= 77) return "\U000F0598";              // snowy
    if (code >= 80 && code <= 82) return code == 82 ? "\U000F0596" : "\U000F0597";
    if (code == 85 || code == 86) return "\U000F0598";
    if (code >= 95) return code == 95 ? "\U000F0593" : "\U000F0592"; // lightning / hail
    return "\U000F0590";
}

const char* describe(int code) {
    switch (code) {
        case 0: return "Clear";
        case 1: return "Mainly clear";
        case 2: return "Partly cloudy";
        case 3: return "Overcast";
        case 45: case 48: return "Fog";
        case 51: return "Light drizzle";
        case 53: return "Drizzle";
        case 55: return "Heavy drizzle";
        case 56: case 57: return "Freezing drizzle";
        case 61: return "Light rain";
        case 63: return "Rain";
        case 65: return "Heavy rain";
        case 66: case 67: return "Freezing rain";
        case 71: return "Light snow";
        case 73: return "Snow";
        case 75: return "Heavy snow";
        case 77: return "Snow grains";
        case 80: return "Light showers";
        case 81: return "Showers";
        case 82: return "Violent showers";
        case 85: case 86: return "Snow showers";
        case 95: return "Thunderstorm";
        case 96: case 99: return "Thunderstorm with hail";
        default: return "Unknown";
    }
}

} // namespace weather
