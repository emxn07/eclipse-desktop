#pragma once
#include <memory>
#include <cstdint>
#include <string>
#include <vector>

#include "status.hpp"
#include "surface.hpp"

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
    Output*                       m_output;
    std::unique_ptr<LayerSurface> m_surface;
    int                           m_pct[3] = {-1, -1, -1}; // processor, memory, disk
};
