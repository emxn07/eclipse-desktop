#pragma once
#include <memory>
#include <string>

#include "surface.hpp"

// A small label beside the bar naming what the pointer rests on (a window, a tray app).
// It appears after a short pause, so moving across the bar doesn't flash one up for every
// icon passed; once one is showing, the next appears at once. Clicks go through it.
class Tooltip {
  public:
    explicit Tooltip(Client& c);
    ~Tooltip();
    int  fd() const { return m_timer; }
    void want(Output* o, int bar_x, const std::string& text); // "" hides it
    void on_timer();                                          // call when fd() is readable
    void collect() { m_dead.reset(); }                        // free a hidden surface; once per loop

  private:
    void show();
    void hide();

    Client&                       m_client;
    int                           m_timer = -1;
    std::unique_ptr<LayerSurface> m_surface, m_dead;
    Output*                       m_output = nullptr;
    int                           m_x      = 0;
    std::string                   m_text;
};
