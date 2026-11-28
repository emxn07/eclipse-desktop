#include "osd.hpp"

#include <sys/timerfd.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <ctime>

#include "draw.hpp"

namespace {
// After Serpantinum's popouts/Osd.qml (AGPL-3.0-or-later, Copyright (C) 2026 Illia Miroshnichenko):
// 296 x 58, a cell for the icon and one for the number (58 wide each), an 18 high bar between
constexpr int    W = 296, H = 58, CELL = 58, BAR = 18;
constexpr double GLIDE = 0.12; // seconds the bar takes to reach a new level
double now_s() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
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
    percent   = std::clamp(percent, 0, 100);
    if (m_shown < 0 || !m_surface) m_shown = percent; // just shown: where it is, no glide
    m_from    = m_shown, m_since = now_s();
    m_percent = percent;
    m_dimmed  = dimmed;
    if (!m_surface) {
        LayerSurface::Config cfg;
        cfg.layer         = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
        cfg.anchor        = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
        cfg.width         = W;
        cfg.height        = H;
        cfg.margin_bottom = 90;
        cfg.ns            = "eclipse-osd";
        cfg.paced         = true; // the bar's glide: a frame per screen refresh, only while it moves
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
    m_shown = -1;
}

void Osd::draw(cairo_t* cr, int w, int h) {
    const double r = 14;
    draw::fill_rounded(cr, 0, 0, w, h, r, theme::fade(theme::base, std::min(1.0, theme::opacity + 0.03)));
    draw::rounded_rect(cr, 0.5, 0.5, w - 1, h - 1, r);
    draw::color(cr, theme::surface0);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);

    const double cy = h / 2.0;
    const auto   accent = m_dimmed ? theme::overlay0 : theme::lavender;
    int gw, gh;
    draw::measure(m_icon, {theme::font_big}, gw, gh);
    draw::text_vcenter(cr, std::round((CELL - gw) / 2.0), cy, m_icon, {theme::font_big, accent});
    if (!m_text.empty()) {
        draw::TextOpts o{theme::font_bold, m_dimmed ? theme::subtext : theme::text, w - CELL - 16};
        o.px = 14;
        draw::text_vcenter(cr, CELL, cy, m_text, o);
        return;
    }
    // the level, gliding to where it is now
    const double t = std::clamp((now_s() - m_since) / GLIDE, 0.0, 1.0), e = 1 - std::pow(1 - t, 3);
    m_shown        = m_from + (m_percent - m_from) * e;
    if (t < 1) m_surface->another_frame();
    const double tx = CELL, tw = w - 2 * CELL;
    draw::fill_rounded(cr, tx, cy - BAR / 2.0, tw, BAR, BAR / 2.0, theme::surface1);
    if (m_shown > 0) draw::fill_rounded(cr, tx, cy - BAR / 2.0, std::max((double)BAR, tw * m_shown / 100.0), BAR, BAR / 2.0, accent);
    draw::TextOpts no{theme::font_bold, m_dimmed ? theme::overlay0 : theme::text};
    no.px = 13;
    const std::string n = std::to_string(m_percent);
    int nw, nh;
    draw::measure(n, no, nw, nh);
    draw::text_vcenter(cr, w - CELL + std::round((CELL - nw) / 2.0), cy, n, no);
}
