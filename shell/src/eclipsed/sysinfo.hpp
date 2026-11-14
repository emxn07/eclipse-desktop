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
    };
    Net network();

    struct Volume {
        bool ok = false;
        int  percent = 0;
        bool muted = false;
    };
    Volume volume();         // runs `wpctl get-volume`
    void   change_volume(int step_percent);
    void   toggle_mute();

  private:
    uint64_t m_prev_idle = 0, m_prev_total = 0;
};
