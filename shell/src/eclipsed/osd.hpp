#pragma once
#include <memory>
#include <string>

#include "surface.hpp"

// The little volume / brightness popup near the bottom of the screen. It only
// exists while it's showing (about 1.5 s after the last key press).
class Osd {
  public:
    explicit Osd(Client& c);
    ~Osd();
    int  fd() const { return m_timer; }
    void show(const char* icon, int percent, bool dimmed); // dimmed: muted
    void show_text(const char* icon, const std::string& text, bool dimmed); // "Wi-Fi off": a word instead of a level
    void on_timer();                                        // call when fd() is readable
    void collect() { m_dead.reset(); }                      // free a hidden surface; once per loop

  private:
    void draw(cairo_t* cr, int w, int h);

    Client&                       m_client;
    int                           m_timer = -1;
    std::unique_ptr<LayerSurface> m_surface, m_dead;
    const char*                   m_icon    = "";
    int                           m_percent = 0;
    bool                          m_dimmed  = false;
    std::string                   m_text;   // set: show this instead of the level
};
