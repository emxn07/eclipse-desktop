#pragma once
#include <cairo.h>
#include <pango/pangocairo.h>

#include <string>

#include "theme.hpp"

namespace draw {

void color(cairo_t* cr, const theme::Color& c);
void rounded_rect(cairo_t* cr, double x, double y, double w, double h, double r);
void fill_rounded(cairo_t* cr, double x, double y, double w, double h, double r, const theme::Color& c);

struct TextOpts {
    const char*        font      = theme::font;
    theme::Color       color     = theme::text;
    int                max_width = -1;  // logical px; -1 = unlimited
    int                max_lines = 1;   // with max_width; ellipsizes past this
    bool               markup    = false;
    double             px        = 0;   // > 0: this many logical pixels tall, whatever size `font` names
    double             spacing   = 0;   // extra space between letters, logical px
    bool               keep_end  = false; // too long: cut the start instead (an input line, where you type at the end)
    cairo_pattern_t*   fill      = nullptr; // big text (filled as outlines): this instead of `color` (a gradient)
};

// Measure text without drawing it.
void measure(const std::string& s, const TextOpts& o, int& w, int& h);

// Draw text with its top-left at (x, y). Returns the drawn width.
int text(cairo_t* cr, double x, double y, const std::string& s, const TextOpts& o = {});

// Draw text vertically centred on cy.
int text_vcenter(cairo_t* cr, double x, double cy, const std::string& s, const TextOpts& o = {});

// Draw a glyph centred on (cx, cy) by its ink (what it actually draws: icon glyphs such as a
// distro logo can spill past their advance, which is what measure() gives), so a mark such
// as the NixOS snowflake sits in the middle of its pill.
void glyph_centered(cairo_t* cr, double cx, double cy, const std::string& s, const TextOpts& o = {});

std::string escape_markup(const std::string& s);

} // namespace draw
