#include "sysinfo.hpp"

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <sstream>

#include "util.hpp"

int SysInfo::cpu_percent() {
    auto s = util::read_file("/proc/stat");
    if (!s) return 0;
    std::istringstream in(*s);
    std::string        cpu;
    uint64_t           v[10] = {};
    in >> cpu;
    for (auto& x : v) in >> x;
    uint64_t idle  = v[3] + v[4];
    uint64_t total = 0;
    for (int i = 0; i < 8; i++) total += v[i]; // guest time is already counted in user
    uint64_t di = idle - m_prev_idle, dt = total - m_prev_total;
    m_prev_idle  = idle;
    m_prev_total = total;
    if (dt == 0) return 0;
    return (int)std::lround(100.0 * (double)(dt - di) / (double)dt);
}

void SysInfo::memory(double& used, double& total) {
    used = total = 0;
    auto s       = util::read_file("/proc/meminfo");
    if (!s) return;
    std::istringstream in(*s);
    std::string        key, unit;
    uint64_t           val, mt = 0, ma = 0;
    while (in >> key >> val >> unit) {
        if (key == "MemTotal:") mt = val;
        else if (key == "MemAvailable:") ma = val;
    }
    total = mt / 1048576.0;
    used  = (mt - ma) / 1048576.0;
}

SysInfo::Net SysInfo::network() {
    Net  n;
    auto route = util::read_file("/proc/net/route");
    if (!route) return n;
    std::istringstream in(*route);
    std::string        line;
    std::getline(in, line); // header
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string        iface, dest;
        ls >> iface >> dest;
        if (dest == "00000000") { n.iface = iface; break; }
    }
    if (n.iface.empty()) return n;
    auto state = util::read_file("/sys/class/net/" + n.iface + "/operstate");
    n.up       = state && util::trim(*state) != "down";
    n.wireless = access(("/sys/class/net/" + n.iface + "/wireless").c_str(), F_OK) == 0;
    if (n.wireless) {
        auto w = util::read_file("/proc/net/wireless");
        if (w) {
            auto p = w->find(n.iface + ":");
            if (p != std::string::npos) {
                std::istringstream ws(w->substr(p + n.iface.size() + 1));
                std::string        status;
                double             link = 0;
                ws >> status >> link;
                n.signal = std::min(100, (int)std::lround(link / 70.0 * 100.0));
            }
        }
    }
    return n;
}

SysInfo::Volume SysInfo::volume() {
    Volume v;
    auto   out = util::capture("wpctl get-volume @DEFAULT_AUDIO_SINK@");
    if (!out) return v;
    // "Volume: 0.45" or "Volume: 0.45 [MUTED]"
    double val = 0;
    if (sscanf(out->c_str(), "Volume: %lf", &val) != 1) return v;
    v.ok      = true;
    v.percent = (int)std::lround(val * 100);
    v.muted   = out->find("MUTED") != std::string::npos;
    return v;
}

void SysInfo::change_volume(int step) {
    std::string cmd = "wpctl set-volume -l 1 @DEFAULT_AUDIO_SINK@ " + std::to_string(std::abs(step)) + "%" +
                      (step > 0 ? "+" : "-");
    util::capture(cmd);
}

void SysInfo::toggle_mute() { util::capture("wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle"); }

namespace {

// First entry of a /sys/class directory whose name passes `want`, or "".
template <class F>
std::string first_device(const std::string& cls, F want) {
    std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator("/sys/class/" + cls, ec))
        if (want(e.path().filename().string())) return e.path().string();
    return "";
}

int read_int(const std::string& path, int fallback = -1) {
    auto s = util::read_file(path);
    if (!s) return fallback;
    try { return std::stoi(*s); } catch (...) { return fallback; }
}

} // namespace

SysInfo::Brightness SysInfo::brightness() {
    static const std::string dev = first_device("backlight", [](const std::string&) { return true; });
    Brightness b;
    if (dev.empty()) return b;
    int cur = read_int(dev + "/brightness"), max = read_int(dev + "/max_brightness");
    if (cur < 0 || max <= 0) return b;
    b.ok      = true;
    b.percent = (int)std::lround(100.0 * cur / max);
    return b;
}

void SysInfo::change_brightness(int step) {
    util::capture("brightnessctl -e4 -n2 set " + std::to_string(std::abs(step)) + "%" + (step > 0 ? "+" : "-"));
}

SysInfo::Battery SysInfo::battery() {
    static const std::string bat = first_device("power_supply", [](const std::string& n) { return n.rfind("BAT", 0) == 0; });
    static const std::string ac  = first_device("power_supply", [](const std::string& n) {
        return n.rfind("AC", 0) == 0 || n.rfind("ADP", 0) == 0 || n.rfind("ACAD", 0) == 0;
    });
    Battery b;
    if (bat.empty()) return b;
    int cap = read_int(bat + "/capacity");
    if (cap < 0) return b;
    auto status = util::read_file(bat + "/status");
    std::string st = status ? util::trim(*status) : "";
    b.ok       = true;
    b.percent  = std::clamp(cap, 0, 100);
    b.charging = st == "Charging";
    b.plugged  = b.charging || st == "Full" || st == "Not charging" || (!ac.empty() && read_int(ac + "/online", 0) == 1);
    return b;
}
