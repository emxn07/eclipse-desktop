#pragma once
#include <cstdint>

// Catppuccin Mocha. Same values as the Hyprland, kitty and hyprlock configs.
namespace theme {

struct Color {
    double r, g, b, a;
};

constexpr Color hex(uint32_t rgb, double a = 1.0) {
    return {((rgb >> 16) & 0xff) / 255.0, ((rgb >> 8) & 0xff) / 255.0, (rgb & 0xff) / 255.0, a};
}

inline constexpr Color base     = hex(0x1e1e2e);
inline constexpr Color mantle   = hex(0x181825);
inline constexpr Color crust    = hex(0x11111b);
inline constexpr Color surface0 = hex(0x313244);
inline constexpr Color surface1 = hex(0x45475a);
inline constexpr Color overlay0 = hex(0x6c7086);
inline constexpr Color subtext  = hex(0xa6adc8);
inline constexpr Color text     = hex(0xcdd6f4);
inline constexpr Color lavender = hex(0xb4befe);
inline constexpr Color mauve    = hex(0xcba6f7);
inline constexpr Color blue     = hex(0x89b4fa);
inline constexpr Color teal     = hex(0x94e2d5);
inline constexpr Color green    = hex(0xa6e3a1);
inline constexpr Color yellow   = hex(0xf9e2af);
inline constexpr Color peach    = hex(0xfab387);
inline constexpr Color red      = hex(0xf38ba8);

inline constexpr const char* font      = "JetBrainsMono Nerd Font 10";
inline constexpr const char* font_bold = "JetBrainsMono Nerd Font Bold 10";
inline constexpr const char* font_big  = "JetBrainsMono Nerd Font 13";

} // namespace theme
