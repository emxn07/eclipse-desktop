#pragma once
#include <functional>
#include <memory>
#include <cstdint>
#include <string>
#include <vector>

#include "status.hpp"
#include "sysinfo.hpp"
#include "theme.hpp"
#include "timer.hpp"
#include "weather.hpp"
#include "surface.hpp"

// Moving the cards with the pointer: eclipsed tells them how big each screen is (logical px)
// and how to keep a new place (it writes `desk_..._position = X,Y`).
namespace desk {
extern std::function<bool(const std::string& output, int& w, int& h)>     screen_size;
extern std::function<void(const std::string& key, const std::string& value)> save_position;
// A player's art address as a local file: file:// as it is, a web address fetched once into
// ~/.cache/eclipse/art ("" and `waiting` while that runs)
std::string art_file(const std::string& url, bool& waiting);
// Right-click on a card: the desktop menu at that point of its screen, with Remove for that card
// (its _position key names it)
extern std::function<void(Output*, const std::string& key, int x, int y)> menu;
}

// Cards on the desktop, under the windows like the clock (eclipse.conf: desk_media,
// desk_calendar, and their _position). Each is one small surface that redraws only when
// what it shows changes.

// What is playing, with its album art. Gone while nothing plays. Click: play / pause.
class DeskMedia {
  public:
    DeskMedia(Client& c, Output* o, Status* status);
    ~DeskMedia();
    Output* output() const { return m_output; }
    void    show(const Status::Media& m); // call when the media changes
    void    paint_static(cairo_t* cr, int w, int h);
    bool    waiting_for_art() const { return m_waiting; }
    void    recheck() { show(m_media); }   // the art may have arrived
    void    levels(const std::vector<uint8_t>* lv) { m_levels = lv; if (m_surface) m_surface->request_redraw(); }

  private:
    void draw(cairo_t* cr, int w, int h);
    Client&                       m_client;
    Output*                       m_output;
    Status*                       m_status;
    Status::Media                 m_media;
    std::unique_ptr<LayerSurface> m_surface;
    cairo_surface_t*              m_art = nullptr;
    theme::Color                  m_tint{0, 0, 0, 0}; // the art's own colour, washed over the card (alpha 0: none)
    std::string                   m_art_path;
    bool                          m_waiting = false;
    const std::vector<uint8_t>*   m_levels  = nullptr; // the visualizer's bars, while it runs
    cairo_surface_t*              m_static  = nullptr; // card, art and text, drawn once per song
    void                          invalidate() { if (m_static) cairo_surface_destroy(m_static); m_static = nullptr; }
};

// This month, today marked. Redraws when the date changes.
class DeskCalendar {
  public:
    DeskCalendar(Client& c, Output* o);
    Output* output() const { return m_output; }
    void    tick(); // call each minute

  private:
    void draw(cairo_t* cr, int w, int h);
    Output*                       m_output;
    std::unique_ptr<LayerSurface> m_surface;
    int                           m_day = -1;
};

// An analog clock with a wavy edge (eclipse.conf: desk_analog). Redraws once a minute.
class DeskAnalog {
  public:
    DeskAnalog(Client& c, Output* o);
    Output* output() const { return m_output; }
    void    tick(); // call each minute

  private:
    void draw(cairo_t* cr, int w, int h);
    Output*                       m_output;
    std::unique_ptr<LayerSurface> m_surface;
    int                           m_minute = -1;
};

// Processor, memory and disk as three rings (eclipse.conf: desk_usage). Redraws only when a
// figure moves by a whole percent.
class DeskUsage {
  public:
    DeskUsage(Client& c, Output* o);
    Output* output() const { return m_output; }
    void    update(int cpu, double mem_used, double mem_total); // with each reading eclipsed takes

  private:
    void draw(cairo_t* cr, int w, int h);
    void draw_graph(cairo_t* cr, int w, int h); // desk_usage_style = graph
    Output*                       m_output;
    std::unique_ptr<LayerSurface> m_surface;
    int                           m_pct[3] = {-1, -1, -1}; // processor, memory, disk
    // the graph: the last readings of the processor and memory (a reading every 2 or 10 s),
    // oldest first; a byte each, so the history costs 120 bytes
    static constexpr int          HISTORY = 60;
    uint8_t                       m_hist[2][HISTORY] = {};
    int                           m_count = 0; // readings so far, up to HISTORY
};

// The battery on a card (eclipse.conf: desk_battery): a big battery filling up to the charge, in
// green while charging, red when low; the charge large beside it and the time left under that.
// Redrawn only when UPower says something changed.
class DeskBattery {
  public:
    DeskBattery(Client& c, Output* o);
    Output* output() const { return m_output; }
    void    update(const SysInfo::Battery& b);

  private:
    void draw(cairo_t* cr, int w, int h);
    Output*                       m_output;
    std::unique_ptr<LayerSurface> m_surface;
    SysInfo::Battery              m_bat;
    // the fill glides to a new charge (and fills up from empty when the card appears)
    double                        m_from = 0, m_to = 0, m_since = -1;
    double                        level_now(); // where the fill is in its glide, asking for another frame until it's there
};

// The weather now (eclipse.conf: desk_weather), after Serpantinum's compact weather face: the
// sky's icon in the accent, the temperature large beside it, what it is like under that. Redrawn
// only when the forecast changes (every 30 minutes at most).
class DeskWeather {
  public:
    DeskWeather(Client& c, Output* o);
    Output* output() const { return m_output; }
    void    update(const weather::Report& r);

  private:
    void draw(cairo_t* cr, int w, int h);
    Output*                       m_output;
    std::unique_ptr<LayerSurface> m_surface;
    weather::Report               m_report;
};

// The timer, stopwatch and pomodoro (eclipse.conf: desk_timer), played with directly: the tabs
// choose, the button starts and pauses, the arrow resets, scrolling sets the timer's minutes.
// Redraws once a second while it runs, not at all otherwise.
class DeskTimer {
  public:
    DeskTimer(Client& c, Output* o, Timer& t);
    Output* output() const { return m_output; }
    void    redraw() { m_surface->request_redraw(); }

  private:
    struct Box { double x = 0, y = 0, w = 0, h = 0; bool in(double px, double py) const { return px >= x && px < x + w && py >= y && py < y + h; } };
    void draw(cairo_t* cr, int w, int h);
    Output*                       m_output;
    Timer&                        m_timer;
    std::unique_ptr<LayerSurface> m_surface;
    Box                           m_tab[3], m_play, m_reset;
};
