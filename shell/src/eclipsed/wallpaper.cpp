#include "wallpaper.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <malloc.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "config.hpp"
#include "draw.hpp"
#include "util.hpp"

Wallpaper::Wallpaper(Client& c, Output* o) : m_output(o) {
    LayerSurface::Config cfg;
    cfg.layer  = ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND;
    cfg.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    cfg.exclusive       = -1; // cover the whole screen, bar included
    cfg.ns              = "eclipse-wallpaper";
    cfg.output          = o;
    cfg.keep_one_buffer = true;
    m_surface           = std::make_unique<LayerSurface>(c, cfg);
    m_surface->on_draw  = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
}

void Wallpaper::draw(cairo_t* cr, int, int) {
    auto plain = [cr] {
        draw::color(cr, theme::crust);
        cairo_paint(cr);
    };

    // Work in device pixels: the buffer is already sized for the monitor's scale.
    cairo_surface_t* target = cairo_get_target(cr);
    const int        tw     = cairo_image_surface_get_width(target);
    const int        th     = cairo_image_surface_get_height(target);
    const std::string path  = expand_home(config().wallpaper);

    int iw = 0, ih = 0;
    if (!gdk_pixbuf_get_file_info(path.c_str(), &iw, &ih) || iw <= 0 || ih <= 0) {
        fprintf(stderr, "eclipse: can't read wallpaper %s\n", path.c_str());
        plain();
        return;
    }

    // "cover": scale so the image fills the screen, then crop the overflow equally.
    const double s  = std::max((double)tw / iw, (double)th / ih);
    int          lw = std::max(tw, (int)std::ceil(iw * s));
    int          lh = std::max(th, (int)std::ceil(ih * s));
    GError*      err = nullptr;
    GdkPixbuf*   pb  = gdk_pixbuf_new_from_file_at_scale(path.c_str(), lw, lh, FALSE, &err);
    if (!pb) {
        fprintf(stderr, "eclipse: can't load wallpaper %s: %s\n", path.c_str(), err ? err->message : "unknown error");
        if (err) g_error_free(err);
        plain();
        return;
    }
    lw = gdk_pixbuf_get_width(pb);
    lh = gdk_pixbuf_get_height(pb);
    const int nch = gdk_pixbuf_get_n_channels(pb);
    if (gdk_pixbuf_get_bits_per_sample(pb) != 8 || nch < 3) {
        fprintf(stderr, "eclipse: unsupported wallpaper format in %s\n", path.c_str());
        g_object_unref(pb);
        plain();
        return;
    }
    const bool    alpha = gdk_pixbuf_get_has_alpha(pb);
    const int     rs    = gdk_pixbuf_get_rowstride(pb);
    const guchar* px    = gdk_pixbuf_read_pixels(pb);
    const int     ox    = std::max(0, (lw - tw) / 2), oy = std::max(0, (lh - th) / 2);

    // Copy straight into the buffer (cairo's premultiplied ARGB32), no intermediate image.
    cairo_surface_flush(target);
    unsigned char* data   = cairo_image_surface_get_data(target);
    const int      stride = cairo_image_surface_get_stride(target);
    for (int y = 0; y < th; y++) {
        auto*         row = reinterpret_cast<uint32_t*>(data + (size_t)y * stride);
        const guchar* src = px + (size_t)std::min(y + oy, lh - 1) * rs;
        for (int x = 0; x < tw; x++) {
            const guchar* p = src + (size_t)std::min(x + ox, lw - 1) * nch;
            uint32_t      a = alpha ? p[3] : 255; // transparent parts end up over black
            row[x] = 0xff000000u | (p[0] * a / 255) << 16 | (p[1] * a / 255) << 8 | (p[2] * a / 255);
        }
    }
    cairo_surface_mark_dirty(target);

    g_object_unref(pb);
    malloc_trim(0); // hand the decoded image's memory back to the system now
}
