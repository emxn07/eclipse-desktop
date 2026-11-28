#include "tooltip.hpp"

#include <sys/timerfd.h>
#include <unistd.h>

#include <algorithm>

#include "config.hpp"
#include "draw.hpp"

namespace {
constexpr int DELAY_MS = 500, PAD_X = 10, H = 28, GAP = 6, MAX_W = 520;
}

Tooltip::Tooltip(Client& c) : m_client(c) { m_timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK); }

Tooltip::~Tooltip() {
    if (m_timer >= 0) close(m_timer);
}

void Tooltip::want(Output* o, int bar_x, const std::string& text) {
    itimerspec off{};
    timerfd_settime(m_timer, 0, &off, nullptr);
    if (text.empty()) {
        hide();
        return;
    }
    m_output = o, m_x = bar_x, m_text = text;
    if (m_surface) { // already showing one: move straight to the new one
        hide();
        show();
        return;
    }
    itimerspec ts{};
    ts.it_value.tv_nsec = DELAY_MS * 1000000L;
    timerfd_settime(m_timer, 0, &ts, nullptr);
}

void Tooltip::on_timer() {
    uint64_t n;
    if (read(m_timer, &n, sizeof n) < 0) {}
    if (!m_text.empty() && !m_surface) show();
}

void Tooltip::hide() {
    if (m_surface) m_dead = std::move(m_surface); // freed after this loop iteration
}

void Tooltip::show() {
    int tw = 0, th = 0;
    draw::measure(m_text, {theme::font, theme::text, MAX_W}, tw, th);
    const int  w = tw + 2 * PAD_X;
    const auto g = bar_geometry();
    LayerSurface::Config cfg;
    cfg.layer  = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
    cfg.anchor = (g.bottom ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    cfg.width  = w;
    cfg.height = H;
    cfg.exclusive = -1; // measured from the screen edge, over the bar's reserved space
    if (g.vertical) { // beside a side bar, level with the widget (m_x is how far down it is)
        cfg.anchor     = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | (g.right ? ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT : ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
        cfg.margin_top = std::max(4, g.side + m_x - H / 2);
        (g.right ? cfg.margin_right : cfg.margin_left) = g.outer() + GAP;
    } else {
        (g.bottom ? cfg.margin_bottom : cfg.margin_top) = g.outer() + GAP;
        cfg.margin_left = std::max(4, g.side + m_x - w / 2); // kept on screen at the left; the compositor clamps the right
    }
    cfg.ns            = "eclipse-tooltip";
    cfg.output        = m_output;
    cfg.click_through = true;
    m_surface         = std::make_unique<LayerSurface>(m_client, cfg);
    const std::string text = m_text;
    m_surface->on_draw = [text](cairo_t* cr, int sw, int sh) {
        draw::fill_rounded(cr, 0, 0, sw, sh, 7, theme::fade(theme::crust, 0.96));
        draw::rounded_rect(cr, 0.5, 0.5, sw - 1, sh - 1, 7);
        draw::color(cr, theme::surface1);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
        draw::text_vcenter(cr, PAD_X, sh / 2.0, text, {theme::font, theme::text, MAX_W});
    };
}
