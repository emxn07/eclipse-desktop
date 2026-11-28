#pragma once
#include <memory>
#include <string>

#include "image.hpp"
#include "surface.hpp"
#include "theme.hpp"

// The big clock on the wallpaper (eclipse.conf: desk_clock_*).
//
// It sits on the layer just above the wallpaper and below every window, lets clicks
// through, and is exactly as big as its text. It takes its colour from the part of the
// wallpaper it covers, so it stays readable on a dark photo and a bright one alike. The
// colour is worked out when the wallpaper changes, never while idle, and the clock only
// redraws when the text it shows changes (once a minute, normally).
class DeskClock {
  public:
    DeskClock(Client& c, Output* o);
    Output* output() const { return m_output; }

    // The wallpaper behind us (its thumbnail and the screen's logical size); nullptr: unknown.
    void set_backdrop(const image::Thumb* thumb, int screen_w, int screen_h);
    void tick(); // the time may have changed

  private:
    void measure();
    void recolor();
    void draw(cairo_t* cr, int w, int h);

    Output*                       m_output;
    std::unique_ptr<LayerSurface> m_surface;
    std::string                   m_time, m_date;
    int                           m_w = 0, m_h = 0, m_time_w = 0, m_time_h = 0, m_date_w = 0, m_date_h = 0;
    // desk_clock_style = stacked: the hours over the minutes (m_time is "19\n33"); each line's width
    int                           m_line_w[2] = {0, 0}, m_line_h = 0;
    image::Thumb                  m_thumb;
    int                           m_screen_w = 0, m_screen_h = 0;
    theme::Color                  m_color  = theme::text;
    theme::Color                  m_accent = theme::lavender; // the wallpaper's (desk_clock_color = gradient runs to it)
    theme::Color                  m_shadow = theme::hex(0x000000, 0.35);
};
