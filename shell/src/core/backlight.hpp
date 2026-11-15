#pragma once
#include <systemd/sd-bus.h>

// The laptop screen's brightness. Read straight from /sys; changed by asking logind, which
// lets the person at the active session do it without root and without a helper program.
//
// Percentages are on a perceptual curve (the fourth-power one `brightnessctl -e4` uses), so
// each step looks about the same size whether the screen is bright or dim, and the same
// number means the same thing on the bar, the popup, the keys and the slider.
namespace backlight {

struct State {
    bool ok      = false; // there is a backlight to control
    int  percent = 0;
    bool operator==(const State&) const = default;
};

State read();

// False if logind refused (no session, no device). Never goes fully dark.
bool set(sd_bus* system_bus, int percent);

} // namespace backlight
