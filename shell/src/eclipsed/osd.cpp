#include "osd.hpp"

#include <sys/timerfd.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>

#include "draw.hpp"

namespace {
constexpr int W = 300, H = 50;
}

Osd::Osd(Client& c) : m_client(c) { m_timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK); }

Osd::~Osd() {
    if (m_timer >= 0) close(m_timer);
}

void Osd::show_text(const char* icon, const std::string& text, bool dimmed) {
    show(icon, 0, dimmed);
    m_text = text;
}

void Osd::show(const char* icon, int percent, bool dimmed) {
    m_text.clear();
    m_icon    = icon;
    m_percent = std::clamp(percent, 0, 100);
    m_dimmed  = dimmed;
    if (!m_surface) {
        LayerSurface::Config cfg;
        cfg.layer         = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
        cfg.anchor        = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
        cfg.width         = W;
        cfg.height        = H;
        cfg.margin_bottom = 90;
        cfg.ns            = "eclipse-osd";
        m_surface         = std::make_unique<LayerSurface>(m_client, cfg);
        m_surface->on_draw = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
    }
    m_surface->request_redraw();
    itimerspec ts{};
    ts.it_value.tv_sec  = 1;
    ts.it_value.tv_nsec = 500000000;
    timerfd_settime(m_timer, 0, &ts, nullptr);
}

void Osd::on_timer() {
    uint64_t n;
    if (read(m_timer, &n, sizeof n) < 0) {}
    if (m_surface) m_dead = std::move(m_surface); // freed after this loop iteration
}

void Osd::draw(cairo_t* cr, int w, int h) {
    draw::fill_rounded(cr, 0, 0, w, h, h / 2.0, theme::panel());
    draw::rounded_rect(cr, 0.5, 0.5, w - 1, h - 1, h / 2.0);
    draw::color(cr, theme::surface1);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);

    const double cy = h / 2.0;
    const auto   accent = m_dimmed ? theme::overlay0 : theme::lavender;
    draw::text_vcenter(cr, 20, cy, m_icon, {theme::font_big, accent});
    if (!m_text.empty()) {
        draw::text_vcenter(cr, 54, cy, m_text, {theme::font_bold, m_dimmed ? theme::subtext : theme::text, w - 70});
        return;
    }
    const double tx = 54, tw = w - tx - 62;
    draw::fill_rounded(cr, tx, cy - 3, tw, 6, 3, theme::surface1);
    draw::fill_rounded(cr, tx, cy - 3, std::max(6.0, tw * m_percent / 100.0), 6, 3, accent);
    draw::text_vcenter(cr, tx + tw + 14, cy, std::to_string(m_percent) + "%", {theme::font_bold, theme::text});
}
