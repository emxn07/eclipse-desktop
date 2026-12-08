#include "draw.hpp"

#include <cmath>
#include <map>

namespace draw {

namespace {

// Font descriptions are parsed once and kept.
PangoFontDescription* font_desc(const char* name) {
    static std::map<std::string, PangoFontDescription*> cache;
    auto it = cache.find(name);
    if (it != cache.end()) return it->second;
    auto* d     = pango_font_description_from_string(name);
    cache[name] = d;
    return d;
}

// A 1x1 surface used only for measuring.
cairo_t* scratch() {
    static cairo_surface_t* s  = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    static cairo_t*         cr = cairo_create(s);
    return cr;
}

PangoLayout* layout_for(cairo_t* cr, const std::string& s, const TextOpts& o) {
    PangoLayout* l = pango_cairo_create_layout(cr);
    if (o.px > 0) {
        PangoFontDescription* d = pango_font_description_copy_static(font_desc(o.font));
        pango_font_description_set_absolute_size(d, o.px * PANGO_SCALE);
        pango_layout_set_font_description(l, d);
        pango_font_description_free(d);
    } else {
        pango_layout_set_font_description(l, font_desc(o.font));
    }
    if (o.spacing != 0) {
        PangoAttrList* attrs = pango_attr_list_new();
        pango_attr_list_insert(attrs, pango_attr_letter_spacing_new((int)(o.spacing * PANGO_SCALE)));
        pango_layout_set_attributes(l, attrs);
        pango_attr_list_unref(attrs);
    }
    if (o.markup) pango_layout_set_markup(l, s.c_str(), -1);
    else pango_layout_set_text(l, s.c_str(), -1);
    if (o.max_width > 0) {
        pango_layout_set_width(l, o.max_width * PANGO_SCALE);
        pango_layout_set_ellipsize(l, o.keep_end ? PANGO_ELLIPSIZE_START : PANGO_ELLIPSIZE_END);
        if (o.max_lines > 1) {
            pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
            pango_layout_set_height(l, -o.max_lines);
        }
    }
    return l;
}

} // namespace

void color(cairo_t* cr, const theme::Color& c) { cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a); }

void rounded_rect(cairo_t* cr, double x, double y, double w, double h, double r) {
    r = std::min(r, std::min(w, h) / 2);
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

void fill_rounded(cairo_t* cr, double x, double y, double w, double h, double r, const theme::Color& c) {
    rounded_rect(cr, x, y, w, h, r);
    color(cr, c);
    cairo_fill(cr);
}

void measure(const std::string& s, const TextOpts& o, int& w, int& h) {
    PangoLayout* l = layout_for(scratch(), s, o);
    pango_layout_get_pixel_size(l, &w, &h);
    g_object_unref(l);
}

// Big text (a clock's digits) is filled as outlines rather than drawn from glyph images: at this
// size each image is 20-30 KB, and cairo keeps them in a global cache of up to 512 pages of glyphs,
// so a fresh font after every theme change or reload left another set behind (the soak test's
// growth, 2026-11-28). Outlines look the same this big and cost a fraction of that.
static void show(cairo_t* cr, PangoLayout* l, int h, const TextOpts& o) {
    if (h >= 56 && !o.markup) {
        pango_cairo_layout_path(cr, l);
        if (o.fill) cairo_set_source(cr, o.fill);
        cairo_fill(cr);
    } else {
        pango_cairo_show_layout(cr, l);
    }
}

int text(cairo_t* cr, double x, double y, const std::string& s, const TextOpts& o) {
    PangoLayout* l = layout_for(cr, s, o);
    int          w, h;
    pango_layout_get_pixel_size(l, &w, &h);
    color(cr, o.color);
    cairo_move_to(cr, x, y);
    show(cr, l, h, o);
    g_object_unref(l);
    return w;
}

int text_vcenter(cairo_t* cr, double x, double cy, const std::string& s, const TextOpts& o) {
    PangoLayout* l = layout_for(cr, s, o);
    int          w, h;
    pango_layout_get_pixel_size(l, &w, &h);
    color(cr, o.color);
    cairo_move_to(cr, x, std::round(cy - h / 2.0));
    show(cr, l, h, o);
    g_object_unref(l);
    return w;
}

void glyph_centered(cairo_t* cr, double cx, double cy, const std::string& s, const TextOpts& o) {
    PangoLayout*   l = layout_for(cr, s, o);
    PangoRectangle ink;
    pango_layout_get_extents(l, &ink, nullptr);
    const double w = (double)ink.width / PANGO_SCALE, h = (double)ink.height / PANGO_SCALE;
    // the ink's middle on (cx, cy); a whole-pixel start keeps the font's own hinting, which at
    // bar size draws the mark more evenly than an unhinted outline does (measured)
    color(cr, o.color);
    cairo_move_to(cr, std::round(cx - w / 2 - (double)ink.x / PANGO_SCALE),
                  std::round(cy - h / 2 - (double)ink.y / PANGO_SCALE));
    pango_cairo_show_layout(cr, l);
    g_object_unref(l);
}

std::string escape_markup(const std::string& s) {
    gchar*      e = g_markup_escape_text(s.c_str(), -1);
    std::string r = e;
    g_free(e);
    return r;
}

} // namespace draw
