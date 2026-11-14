#pragma once
#include <cstdint>
#include <string>

// Cheap system readings straight from /proc and /sys, plus wpctl for volume.
class SysInfo {
  public:
    int  cpu_percent();      // since the previous call
    void memory(double& used_gib, double& total_gib);

    struct Net {
        bool        up = false;
        bool        wireless = false;
        int         signal = 0; // 0-100, wireless only
        std::string iface;
        std::string name;       // connection name from NetworkManager (the Wi-Fi network), filled in by Status
        bool operator==(const Net&) const = default;
    };
    Net network();

    struct Volume {
        bool ok = false;
        int  percent = 0;
        bool muted = false;
        bool operator==(const Volume&) const = default;
    };
    Volume volume();         // runs `wpctl get-volume`
    void   change_volume(int step_percent);
    void   toggle_mute();

    struct Brightness {
        bool ok = false;
        int  percent = 0;
        bool operator==(const Brightness&) const = default;
    };
    Brightness brightness(); // first device in /sys/class/backlight
    void       change_brightness(int step_percent);

    struct Battery {
        bool ok = false;
        int  percent = 0;
        bool charging = false;
        bool plugged = false;   // on mains power (charging, full, or held at a charge limit)
        bool operator==(const Battery&) const = default;
    };
    Battery battery();

  private:
    uint64_t m_prev_idle = 0, m_prev_total = 0;
};
