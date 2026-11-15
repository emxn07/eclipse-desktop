#pragma once
#include <cstdint>
#include <string>

// Cheap system readings straight from /proc and /sys. (Volume is in core/audio, brightness in core/backlight.)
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

    struct Battery {
        bool ok = false;
        int  percent = 0;
        bool charging = false;
        bool plugged = false;   // on mains power (charging, full, or held at a charge limit)
        long minutes = 0;       // until empty, or full when charging, to the nearest 5; 0: unknown (UPower only)
        bool operator==(const Battery&) const = default;
    };
    Battery battery();

  private:
    uint64_t m_prev_idle = 0, m_prev_total = 0;
};
