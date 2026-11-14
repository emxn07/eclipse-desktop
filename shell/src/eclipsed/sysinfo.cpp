#include "sysinfo.hpp"

#include <unistd.h>

#include <cmath>
#include <cstdio>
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
