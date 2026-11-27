#include "wallpaper.hpp"

#include <malloc.h>

#include <cstdio>

#include "config.hpp"
#include "draw.hpp"

Wallpaper::Wallpaper(Client& c, Output* o, bool fade_in) : m_output(o) {
    LayerSurface::Config cfg;
    cfg.layer  = ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND;
    cfg.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    cfg.exclusive         = -1; // cover the whole screen, bar included
    cfg.ns                = fade_in ? "eclipse-wallpaper-fade" : "eclipse-wallpaper";
    cfg.output            = o;
    cfg.free_after_upload = true;
    m_surface             = std::make_unique<LayerSurface>(c, cfg);
    m_surface->on_draw    = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
}

void Wallpaper::draw(cairo_t* cr, int w, int h) {
    cairo_surface_t* target = cairo_get_target(cr);
    const std::string path  = expand_home(config().wallpaper_for(m_output ? m_output->name : ""));

    // Ask the decoder for no more than the screen needs (device pixels); at its own size
    // (centre, tile) the picture is needed whole.
    const int        dw   = cairo_image_surface_get_width(target), dh = cairo_image_surface_get_height(target);
    const image::Fill fill = image::fill_mode(config().wallpaper_fill);
    const bool       own  = fill == image::Fill::center || fill == image::Fill::tile;
    cairo_surface_t* img  = image::load(path, own ? 0 : dw, own ? 0 : dh);
    if (img) {
        image::paint_fill(cr, img, w, h, fill, w > 0 ? (double)dw / w : 1.0, theme::crust);
        cairo_surface_destroy(img);
    } else {
        fprintf(stderr, "eclipse: can't read wallpaper %s (PNG, JPEG and WebP are supported)\n", path.c_str());
        draw::color(cr, theme::crust);
        cairo_paint(cr);
    }
    cairo_surface_flush(target);
    m_thumb = image::thumb(target);
    malloc_trim(0); // hand the decoded image's memory back to the system now
    if (on_loaded) on_loaded();
}
