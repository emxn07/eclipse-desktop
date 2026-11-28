#pragma once
#include <functional>
#include <memory>

#include "image.hpp"
#include "surface.hpp"

// The desktop background, one per monitor. The picture is decoded once, scaled into the
// buffer the compositor reads, and then both the decoded image and that buffer are given
// back: at idle a wallpaper costs this process nothing. All that is kept is a thumbnail a
// few kilobytes big, from which the desktop clock reads its colours.
class Wallpaper {
  public:
    std::function<void(uint32_t button, double x, double y)> on_click; // a click on the desktop (the right button: its menu)
    // transition: how a change of picture shows (eclipse.conf: wallpaper_transition), "" for
    // none (the first picture). "fade": it goes over the old one under another name
    // ("eclipse-wallpaper-fade"), which Hyprland's rules fade in. "circle", "wipe": it is drawn
    // over the old one a frame at a time, a growing circle or a slanted edge sweeping across.
    // Either way eclipsed removes the old one afterwards. "intro": the login animation (the
    // picture rising out of black, settling from a little closer), for the first picture.
    Wallpaper(Client& c, Output* o, const std::string& transition = "");
    ~Wallpaper();
    Output* output() const { return m_output; }

    const image::Thumb& thumb() const { return m_thumb; } // empty until the picture is drawn
    int                 width() const { return m_surface->width(); }
    int                 height() const { return m_surface->height(); }
    std::function<void()> on_loaded;                      // the picture (and thumb()) changed

  private:
    void draw(cairo_t* cr, int w, int h);

    Output*                       m_output;
    std::unique_ptr<LayerSurface> m_surface;
    image::Thumb                  m_thumb;
    // circle / wipe: the finished picture, kept only while it is being revealed
    std::string                   m_style;
    cairo_surface_t*              m_full  = nullptr;
    double                        m_start = -1; // when the reveal began (seconds, monotonic)
};
