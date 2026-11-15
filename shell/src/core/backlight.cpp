#include "backlight.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>

#include "util.hpp"

namespace backlight {

namespace {

constexpr double CURVE = 4.0;

// The first device in /sys/class/backlight: {name, max}
struct Device {
    std::string name;
    int         max = 0;
};
const Device& device() {
    static const Device d = [] {
        Device          x;
        std::error_code ec;
        for (auto& e : std::filesystem::directory_iterator("/sys/class/backlight", ec)) {
            auto max = util::read_file(e.path().string() + "/max_brightness");
            if (!max) continue;
            x.name = e.path().filename().string();
            x.max  = atoi(max->c_str());
            if (x.max > 0) break;
        }
        return x;
    }();
    return d;
}

} // namespace

State read() {
    State         s;
    const Device& d = device();
    if (d.max <= 0) return s;
    auto cur = util::read_file("/sys/class/backlight/" + d.name + "/brightness");
    if (!cur) return s;
    s.ok      = true;
    s.percent = std::clamp((int)std::lround(100.0 * std::pow((double)atoi(cur->c_str()) / d.max, 1.0 / CURVE)), 0, 100);
    return s;
}

bool set(sd_bus* bus, int percent) {
    const Device& d = device();
    if (!bus || d.max <= 0) return false;
    percent            = std::clamp(percent, 0, 100);
    const uint32_t raw = (uint32_t)std::clamp((int)std::lround(d.max * std::pow(percent / 100.0, CURVE)), std::min(2, d.max), d.max);
    sd_bus_error   err = SD_BUS_ERROR_NULL;
    int r = sd_bus_call_method(bus, "org.freedesktop.login1", "/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session",
                               "SetBrightness", &err, nullptr, "ssu", "backlight", d.name.c_str(), raw);
    sd_bus_error_free(&err);
    return r >= 0;
}

namespace {
const std::string& keyboard_led() {
    static const std::string name = [] {
        std::error_code ec;
        for (auto& e : std::filesystem::directory_iterator("/sys/class/leds", ec))
            if (e.path().filename().string().find("kbd_backlight") != std::string::npos) return e.path().filename().string();
        return std::string();
    }();
    return name;
}
} // namespace

Keyboard keyboard() {
    Keyboard k;
    const std::string& n = keyboard_led();
    if (n.empty()) return k;
    auto cur = util::read_file("/sys/class/leds/" + n + "/brightness");
    auto max = util::read_file("/sys/class/leds/" + n + "/max_brightness");
    if (!cur || !max || atoi(max->c_str()) <= 0) return k;
    k.ok    = true;
    k.level = atoi(cur->c_str());
    k.max   = atoi(max->c_str());
    return k;
}

bool set_keyboard(sd_bus* bus, int level) {
    const Keyboard k = keyboard();
    if (!bus || !k.ok) return false;
    sd_bus_error err = SD_BUS_ERROR_NULL;
    int r = sd_bus_call_method(bus, "org.freedesktop.login1", "/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session",
                               "SetBrightness", &err, nullptr, "ssu", "leds", keyboard_led().c_str(), (uint32_t)std::clamp(level, 0, k.max));
    sd_bus_error_free(&err);
    return r >= 0;
}

} // namespace backlight
