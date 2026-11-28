#include "wallpaper.hpp"

#include <malloc.h>
#include <time.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "config.hpp"
#include "draw.hpp"

namespace {
constexpr double REVEAL = 0.65; // seconds a circle or wipe takes
constexpr double INTRO  = 1.4;  // the login animation: the picture rising out of black
double now_s() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
} // namespace

Wallpaper::~Wallpaper() {
    if (m_full) cairo_surface_destroy(m_full);
}

Wallpaper::Wallpaper(Client& c, Output* o, const std::string& transition) : m_output(o) {
    m_style = transition == "circle" || transition == "wipe" || transition == "blinds" || transition == "pixels" || transition == "slide" ||
                      transition == "intro"
                  ? transition
                  : "";
    LayerSurface::Config cfg;
    cfg.layer  = ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND;
    cfg.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    cfg.exclusive         = -1; // cover the whole screen, bar included
    cfg.ns                = transition == "fade" ? "eclipse-wallpaper-fade" : "eclipse-wallpaper";
    cfg.paced             = !m_style.empty(); // a reveal: one frame per screen refresh
    cfg.output            = o;
    cfg.free_after_upload = true;
    m_surface             = std::make_unique<LayerSurface>(c, cfg);
    m_surface->on_draw    = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
    m_surface->on_click   = [this](uint32_t b, double x, double y) {
        if (on_click) on_click(b, x, y);
    };
}

void Wallpaper::draw(cairo_t* cr, int w, int h) {
    cairo_surface_t* target = cairo_get_target(cr);
    const int        dw = cairo_image_surface_get_width(target), dh = cairo_image_surface_get_height(target);
    if (m_style == "intro" && m_full) { // login: out of black, settling from a little closer (1.08x) into place
        const double t = std::clamp((now_s() - m_start) / INTRO, 0.0, 1.0);
        const double zoom = 1 + 0.08 * std::pow(1 - t, 4);                           // out-quart: most of the settling early
        const double alpha = std::clamp(t / 0.7, 0.0, 1.0), a = alpha * alpha * (3 - 2 * alpha); // smooth, in the first 70 %
        cairo_set_source_rgb(cr, 0, 0, 0);
        cairo_paint(cr);
        cairo_save(cr);
        cairo_translate(cr, w / 2.0, h / 2.0);
        cairo_scale(cr, zoom * w / dw, zoom * h / dh);
        cairo_translate(cr, -dw / 2.0, -dh / 2.0);
        cairo_set_source_surface(cr, m_full, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
        cairo_paint_with_alpha(cr, a);
        cairo_restore(cr);
        if (t < 1) {
            m_surface->another_frame();
        } else {
            cairo_surface_destroy(m_full);
            m_full = nullptr;
            malloc_trim(0);
        }
        return;
    }
    if (!m_style.empty() && m_full) { // the reveal goes on: the picture, clipped to how far it has got
        const double t = std::clamp((now_s() - m_start) / REVEAL, 0.0, 1.0), e = 1 - std::pow(1 - t, 3); // eased out
        cairo_save(cr);
        double shift = 0; // slide: the new picture comes in from the right
        if (m_style == "circle") {
            cairo_arc(cr, w / 2.0, h / 2.0, e * std::hypot(w, h) / 2.0 + 1, 0, 2 * M_PI);
        } else if (m_style == "blinds") { // horizontal slats, each opening downwards
            constexpr int N = 14;
            const double  slat = h / (double)N;
            for (int i = 0; i < N; i++) cairo_rectangle(cr, 0, i * slat, w, std::ceil(slat * e) + 1);
        } else if (m_style == "pixels") { // 32 px blocks in a scattered order (the same each time: a hash of where)
            constexpr int B = 32;
            for (int by = 0; by * B < h; by++)
                for (int bx = 0; bx * B < w; bx++) {
                    uint32_t v = (uint32_t)(bx * 73856093u) ^ (uint32_t)(by * 19349663u);
                    v ^= v >> 13, v *= 0x5bd1e995u, v ^= v >> 15;
                    if ((v % 1000) / 1000.0 < t * 1.05) cairo_rectangle(cr, bx * B, by * B, B, B);
                }
        } else if (m_style == "slide") {
            shift = std::round((1 - e) * w);
            cairo_rectangle(cr, shift, 0, w - shift, h);
        } else { // wipe: a slanted edge from the left
            const double slant = h * 0.35, x = e * (w + slant);
            cairo_move_to(cr, 0, 0);
            cairo_line_to(cr, x, 0);
            cairo_line_to(cr, x - slant, h);
            cairo_line_to(cr, 0, h);
            cairo_close_path(cr);
        }
        cairo_clip(cr);
        cairo_translate(cr, shift, 0);
        cairo_scale(cr, (double)w / dw, (double)h / dh);
        cairo_set_source_surface(cr, m_full, 0, 0);
        cairo_paint(cr);
        cairo_restore(cr);
        if (t < 1) {
            m_surface->another_frame();
        } else { // done: the picture stays on screen, its copy goes
            cairo_surface_destroy(m_full);
            m_full = nullptr;
            malloc_trim(0);
        }
        return;
    }

    const std::string path = expand_home(config().wallpaper_for(m_output ? m_output->name : ""));
    // Ask the decoder for no more than the screen needs (device pixels); at its own size
    // (centre, tile) the picture is needed whole.
    const image::Fill fill = image::fill_mode(config().wallpaper_fill);
    const bool        own  = fill == image::Fill::center || fill == image::Fill::tile;
    cairo_surface_t*  img  = image::load(path, own ? 0 : dw, own ? 0 : dh);
    // a reveal paints into a copy kept for its frames; otherwise straight into the buffer
    cairo_surface_t* into = m_style.empty() ? nullptr : cairo_image_surface_create(CAIRO_FORMAT_RGB24, dw, dh);
    cairo_t*         c2   = into ? cairo_create(into) : cr;
    if (into) cairo_scale(c2, (double)dw / w, (double)dh / h);
    if (img) {
        image::paint_fill(c2, img, w, h, fill, w > 0 ? (double)dw / w : 1.0, theme::crust);
        cairo_surface_destroy(img);
    } else {
        fprintf(stderr, "eclipse: can't read wallpaper %s (PNG, JPEG and WebP are supported)\n", path.c_str());
        draw::color(c2, theme::crust);
        cairo_paint(c2);
    }
    if (into) {
        cairo_destroy(c2);
        cairo_surface_flush(into);
        m_full  = into;
        m_start = now_s();
        m_thumb = image::thumb(into);
        if (on_loaded) on_loaded();
        draw(cr, w, h); // its first frame
        return;
    }
    cairo_surface_flush(target);
    m_thumb = image::thumb(target);
    malloc_trim(0); // hand the decoded image's memory back to the system now
    if (on_loaded) on_loaded();
}
