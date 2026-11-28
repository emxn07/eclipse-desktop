#pragma once
// The richer faces of the sound, brightness, battery, system and weather panels: a slider drawn
// as a big dial (Item::dial), and a hero card at the top of a panel (Kind::Hero). They draw the
// panel's own rows, so the keyboard, the actions and the closing work as for any other row.
#include <cairo.h>

#include "panel.hpp"

namespace faces {

constexpr int DIAL_H = 236;
int hero_h(const Item& it);

// The dial: a 270° ring, the level running round it in a gradient, a knob at its end, the value
// large in the middle. Where its middle and its radius are is given back (for the pointer).
void draw_dial(cairo_t* cr, const Item& it, double x, double y, double w, double h, bool selected, double& cx, double& cy, double& r);
// The level for a pointer at (px, py) on a dial centred at (cx, cy) with radius r: 0..100, or -1
// in its middle (a tap there runs Item::tap)
int dial_value(double cx, double cy, double r, double px, double py);

void draw_hero(cairo_t* cr, const Item& it, double x, double y, double w, double h);

} // namespace faces
