#pragma once
#include <cairo.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "apps.hpp"
#include "hypr.hpp"
#include "icontheme.hpp"
#include "surface.hpp"

// The dock: your pinned apps along the bottom of the screen (eclipse.conf: dock, dock_apps).
// After Serpantinum's dock (github.com/ilyamiro/serpantinum, Copyright (C) 2026 Illia
// Miroshnichenko, AGPL-3.0-or-later: its defaults and behaviour, translated): 44 px icons, the
// one under the pointer a fifth larger, a dot under each running app and a bar under the focused
// one. "smart" (the default) keeps it out of the way: shown while the workspace is empty, and
// otherwise tucked into a strip along the bottom edge until the pointer touches it.
// Click: the app's window (again: the next one), or start it; middle-click: another window;
// right-click: its menu (a new window, take it off the dock, the dock's settings).
class Dock {
  public:
    Dock(Client& c, Output* o, Hypr& hypr);
    ~Dock();
    Output* output() const { return m_output; }
    void    update(); // windows or workspaces changed: the dots, and (smart) whether it shows
    void    tuck();   // a moment after the pointer left: back to the edge, if it should be
    std::function<void()> autohide_soon; // ask for tuck() in a moment
    // right-click on an app: its menu. Its name as written in dock_apps, and where its icon's middle
    // is, from the dock's left end, with the dock's width (the dock sits in the middle of the screen)
    std::function<void(const std::string& name, int x, int dock_w)> menu;

  private:
    struct Entry {
        App         app;
        std::string key;  // lower-case id without ".desktop", to match windows
        std::string name; // as written in dock_apps (taking it off the dock removes just that)
    };
    void  load();
    void  apply();      // shown / tucked: the surface's size and place
    bool  busy() const; // the workspace on this screen has windows
    void  draw(cairo_t* cr, int w, int h);
    void  click(uint32_t button, double x);
    int   at(double x) const;
    int   width() const;
    std::vector<const Hypr::Window*> windows_of(const Entry& e) const;

    Client&                       m_client;
    Output*                       m_output;
    Hypr&                         m_hypr;
    std::unique_ptr<LayerSurface> m_surface;
    std::unique_ptr<Icons>        m_icons;
    std::vector<Entry>            m_entries;
    std::string                   m_mode; // on, smart, autohide
    bool                          m_shown = true, m_inside = false;
    int                           m_hover = -1;
    std::map<std::string, size_t> m_cycle; // app -> which of its windows comes next
};
