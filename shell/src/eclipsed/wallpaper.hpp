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
    // fade_in: a change of picture. It goes over the old one under another name
    // ("eclipse-wallpaper-fade"), which Hyprland's rules fade in; eclipsed then removes the old.
    Wallpaper(Client& c, Output* o, bool fade_in = false);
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
};
