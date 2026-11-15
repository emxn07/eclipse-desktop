#pragma once
#include <cairo.h>

#include <map>
#include <string>
#include <vector>

#include "apps.hpp"
#include "hypr.hpp"
#include "icontheme.hpp"

// The open windows, as icons on the bar (the `taskbar` widget).
//
// It also gives Hyprland a minimise, which it doesn't have: right-click hides a window on
// a hidden workspace of its own, and clicking it again brings it back to where you are.
// (An app's own minimise button can't use this: Hyprland ignores those requests entirely.)
class Taskbar {
  public:
    static constexpr const char* HIDDEN = "special:minimized";

    Taskbar(Hypr& hypr, int icon_px);

    struct Entry {
        std::string      address, title;
        cairo_surface_t* icon      = nullptr; // nullptr: draw a glyph
        bool             active    = false;
        bool             minimised = false;
    };
    // The windows on this monitor (all of them when there is only one monitor)
    std::vector<Entry> entries(const std::string& monitor);

    void click(const std::string& address);         // focus it, bringing it back if it was minimised
    void toggle_minimise(const std::string& address);
    void close(const std::string& address);

  private:
    cairo_surface_t*    icon_for(const Hypr::Window& w);
    Hypr::Window*       find(const std::string& address);
    void                restore(Hypr::Window& w);

    Hypr&                                   m_hypr;
    Icons                                   m_icons;
    std::vector<App>                        m_apps; // read the first time an unknown window class turns up
    bool                                    m_apps_loaded = false;
    std::map<std::string, cairo_surface_t*> m_by_class;
};
