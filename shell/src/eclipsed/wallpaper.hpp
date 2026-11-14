#pragma once
#include <memory>

#include "surface.hpp"

// The desktop background, one per monitor, drawn once into a single shared-memory
// buffer. The image is decoded at the monitor's size and freed straight after, so
// a 4K PNG costs a few MB of RAM per screen rather than a separate wallpaper daemon.
class Wallpaper {
  public:
    Wallpaper(Client& c, Output* o);
    Output* output() const { return m_output; }

  private:
    void draw(cairo_t* cr, int w, int h);

    Output*                       m_output;
    std::unique_ptr<LayerSurface> m_surface;
};
