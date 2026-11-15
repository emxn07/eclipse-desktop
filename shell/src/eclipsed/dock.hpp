#pragma once
#include <cairo.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "apps.hpp"
#include "hypr.hpp"
#include "surface.hpp"

// The dock at the bottom of the screen: your pinned apps (eclipse.conf: dock_apps).
// Click an app to jump to it, or start it if it isn't open; click again to cycle its
// windows. Middle-click opens another window. A dot shows which apps are running.
class Dock {
  public:
    Dock(Client& c, Output* o, Hypr* hypr);
    ~Dock();
    Output* output() const { return m_output; }
    void    redraw() { m_surface->request_redraw(); }

  private:
    struct Entry {
        App              app;
        cairo_surface_t* icon  = nullptr; // nullptr: draw the fallback glyph
        const char*      glyph = nullptr;
    };

    void  load();
    void  apply_geometry();
    void  draw(cairo_t* cr, int w, int h);
    void  click(uint32_t button, double x);
    int   at(double x) const;
    int   width() const;
    std::vector<const Hypr::Window*> windows_of(const App& a) const;

    Client&                       m_client;
    Output*                       m_output;
    Hypr*                         m_hypr;
    std::unique_ptr<LayerSurface> m_surface;
    std::vector<Entry>            m_entries;
    bool                          m_autohide = false;
    bool                          m_shown    = true;
    int                           m_hover    = -1;
    std::map<std::string, size_t> m_cycle; // app id -> which of its windows to focus next
};
