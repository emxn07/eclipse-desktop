#include "deskclock.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>

#include "config.hpp"
#include "draw.hpp"

namespace {

constexpr int PAD    = 28; // room around the text for its shadow
constexpr int MARGIN = 72; // distance from the screen edge

std::string now(const std::string& format) {
    if (format.empty() || format == "off") return "";
    char   buf[128];
    time_t t = time(nullptr);
    tm     lt;
    localtime_r(&t, &lt);
    return strftime(buf, sizeof buf, format.c_str(), &lt) ? buf : "";
}

draw::TextOpts time_font() {
    draw::TextOpts o{config().desk_clock_font.c_str()};
    o.px      = std::clamp(config().desk_clock_size, 24, 600);
    o.spacing = -o.px * 0.02; // large digits look better set a little tight
    return o;
}
// desk_clock_style = digital, after Serpantinum's widgets/faces/clock/ClockFaceDigital.qml (AGPL-3.0-
// or-later, Copyright (C) 2026 Illia Miroshnichenko): a card, the hour in the regular weight over the
// minutes in the heavy one and the accent, the date in a small pill under them. In the theme's font.
bool digital() { return config().desk_clock_style == "digital"; }

// desk_clock_color = gradient. Colours as hue (degrees), saturation and lightness (0..1).
struct Hsl { double h, s, l; };
Hsl to_hsl(const theme::Color& c) {
    const double mx = std::max({c.r, c.g, c.b}), mn = std::min({c.r, c.g, c.b}), l = (mx + mn) / 2, d = mx - mn;
    if (d < 1e-6) return {0, 0, l};
    const double s = d / (1 - std::abs(2 * l - 1));
    double       h = mx == c.r ? std::fmod((c.g - c.b) / d + 6, 6.0) : mx == c.g ? (c.b - c.r) / d + 2 : (c.r - c.g) / d + 4;
    return {h * 60, s, l};
}
theme::Color from_hsl(Hsl v, double a) {
    v.h = std::fmod(v.h + 360, 360.0);
    const double ch = (1 - std::abs(2 * v.l - 1)) * v.s, x = ch * (1 - std::abs(std::fmod(v.h / 60, 2.0) - 1)), m = v.l - ch / 2;
    const double rgb[6][3] = {{ch, x, 0}, {x, ch, 0}, {0, ch, x}, {0, x, ch}, {x, 0, ch}, {ch, 0, x}};
    const int    k = std::min(5, (int)(v.h / 60));
    return {rgb[k][0] + m, rgb[k][1] + m, rgb[k][2] + m, a};
}
// A gradient across a box, from `c` at the top left to a vivid colour at the bottom right: the
// hue of `toward` (the wallpaper's accent; or `c`'s own, turned a little), as light as `c`, so a
// near-white clock over a pale sky still turns into colour
cairo_pattern_t* clock_gradient(theme::Color c, theme::Color toward, double x, double y, double w, double h) {
    const Hsl    a = to_hsl(c), b = to_hsl(toward);
    const bool   own = b.s < 0.15; // no hue to go to: turn c's own
    const Hsl    e{own ? a.h + 64 : b.h, std::max(own ? a.s : b.s, 0.6), std::clamp(a.l, 0.5, 0.8)};
    const theme::Color end = from_hsl(e, c.a);
    cairo_pattern_t*   p   = cairo_pattern_create_linear(x, y, x + w * 0.8, y + h);
    cairo_pattern_add_color_stop_rgba(p, 0, c.r, c.g, c.b, c.a);
    cairo_pattern_add_color_stop_rgba(p, 1, end.r, end.g, end.b, c.a);
    return p;
}
bool gradient() { return config().desk_clock_color == "gradient"; }
constexpr int CARD_PAD = 24; // inside the card, round the time
draw::TextOpts digital_font(bool minutes) {
    draw::TextOpts o{minutes ? theme::font_bold : theme::font, minutes ? theme::lavender : theme::text};
    o.px      = std::clamp(config().desk_clock_size, 24, 600) * 0.8;
    o.spacing = -o.px * 0.03;
    return o;
}
draw::TextOpts badge_font() {
    draw::TextOpts o{theme::font_bold, theme::subtext};
    o.px      = std::max(11.0, std::clamp(config().desk_clock_size, 24, 600) * 0.1);
    o.spacing = o.px * 0.12;
    return o;
}

draw::TextOpts date_font() {
    draw::TextOpts o{config().desk_clock_font.c_str()};
    o.px      = std::max(13.0, std::clamp(config().desk_clock_size, 24, 600) * 0.17);
    o.spacing = o.px * 0.06;
    return o;
}

// "#rrggbb" -> colour
bool parse_hex(const std::string& s, theme::Color& out) {
    if (s.size() != 7 || s[0] != '#') return false;
    char* end = nullptr;
    long  v   = strtol(s.c_str() + 1, &end, 16);
    if (*end) return false;
    out = theme::hex((uint32_t)v);
    return true;
}

uint32_t anchor_for(const std::string& pos) {
    uint32_t a = 0;
    if (pos.find("top") != std::string::npos) a |= ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    if (pos.find("bottom") != std::string::npos) a |= ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
    if (pos.find("left") != std::string::npos) a |= ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    if (pos.find("right") != std::string::npos) a |= ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    return a; // none: centred
}

} // namespace

// The time as shown: one line, or (desk_clock_style = stacked) the hours over the minutes,
// 12- or 24-hour as desk_clock_format has it
std::string clock_text() {
    const std::string& f = config().desk_clock_format;
    if (config().desk_clock_style != "stacked" && !digital()) return now(f);
    const bool twelve = f.find("%I") != std::string::npos || f.find("%l") != std::string::npos;
    return now(twelve ? "%I" : "%H") + "\n" + now("%M");
}
// Stacked lines sit this close: digits have no descenders, so a font's full line height leaves a gap
constexpr double STACK_LINE = 0.82;

DeskClock::DeskClock(Client& c, Output* o) : m_output(o) {
    m_time = clock_text();
    m_date = now(config().desk_clock_date);
    measure();

    LayerSurface::Config cfg;
    cfg.layer  = ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM;
    cfg.anchor = anchor_for(config().desk_clock_position);
    cfg.width  = m_w;
    cfg.height = m_h;
    const auto g      = bar_geometry(); // keep clear of the bar, whichever edge it is on
    cfg.margin_top    = g.top_room() + MARGIN - PAD;
    cfg.margin_bottom = g.bottom_room() + MARGIN - PAD;
    cfg.margin_left   = g.left_room() + MARGIN - PAD;
    cfg.margin_right  = g.right_room() + MARGIN - PAD;
    cfg.exclusive         = -1; // our place doesn't depend on the bar, and we reserve nothing
    cfg.ns                = "eclipse-clock";
    cfg.output            = o;
    cfg.click_through     = true;
    cfg.free_after_upload = true;
    m_surface             = std::make_unique<LayerSurface>(c, cfg);
    m_surface->on_draw    = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
}

void DeskClock::measure() {
    m_time_w = m_time_h = m_date_w = m_date_h = 0;
    if (digital()) { // the card: two lines of time, the date's pill under them
        std::string date = m_date;
        for (auto& ch : date) ch = (char)toupper((unsigned char)ch);
        const auto nl = m_time.find('\n');
        int h0 = 0, h1 = 0;
        draw::measure(m_time.substr(0, nl), digital_font(false), m_line_w[0], h0);
        draw::measure(nl == std::string::npos ? " " : m_time.substr(nl + 1), digital_font(true), m_line_w[1], h1);
        m_line_h = (int)std::round(std::max(h0, h1) * STACK_LINE);
        m_time_w = std::max(m_line_w[0], m_line_w[1]);
        m_time_h = m_line_h + std::max(h0, h1);
        if (!date.empty()) draw::measure(date, badge_font(), m_date_w, m_date_h);
        const int badge_w = date.empty() ? 0 : m_date_w + 24, badge_h = date.empty() ? 0 : m_date_h + 10;
        m_w = std::max(m_time_w, badge_w) + 2 * CARD_PAD + 2 * PAD;
        m_h = m_time_h + (badge_h ? 8 + badge_h : 0) + 2 * CARD_PAD + 2 * PAD;
        return;
    }
    if (auto nl = m_time.find('\n'); nl != std::string::npos) { // stacked
        int h0, h1;
        draw::measure(m_time.substr(0, nl), time_font(), m_line_w[0], h0);
        draw::measure(m_time.substr(nl + 1), time_font(), m_line_w[1], h1);
        m_line_h = (int)std::round(std::max(h0, h1) * STACK_LINE);
        m_time_w = std::max(m_line_w[0], m_line_w[1]);
        m_time_h = m_line_h + std::max(h0, h1);
    } else {
        draw::measure(m_time.empty() ? " " : m_time, time_font(), m_time_w, m_time_h);
    }
    if (!m_date.empty()) draw::measure(m_date, date_font(), m_date_w, m_date_h);
    m_w = std::max(m_time_w, m_date_w) + 2 * PAD;
    m_h = m_time_h + m_date_h + 2 * PAD;
}

void DeskClock::tick() {
    std::string t = clock_text(), d = now(config().desk_clock_date);
    if (t == m_time && d == m_date) return;
    m_time = std::move(t), m_date = std::move(d);
    const int w = m_w, h = m_h;
    measure();
    if (m_w != w || m_h != h) {
        m_surface->set_size(m_w, m_h); // e.g. 9:59 -> 10:00 in a proportional font
        recolor();                     // we now cover a slightly different piece of the wallpaper
    }
    m_surface->request_redraw();
}

void DeskClock::set_backdrop(const image::Thumb* thumb, int screen_w, int screen_h) {
    m_thumb    = thumb ? *thumb : image::Thumb{};
    m_screen_w = screen_w, m_screen_h = screen_h;
    recolor();
    m_surface->request_redraw();
}

// Read the wallpaper where the clock sits and pick a colour that stands out from it.
void DeskClock::recolor() {
    theme::Color fixed;
    const bool   is_fixed = parse_hex(config().desk_clock_color, fixed);
    if (!m_thumb.ok() || m_screen_w <= 0 || m_screen_h <= 0) {
        m_color  = is_fixed ? fixed : theme::text;
        m_shadow = theme::hex(0x000000, 0.4);
        return;
    }
    const std::string& pos = config().desk_clock_position;
    const uint32_t     a   = anchor_for(pos);
    double x = (m_screen_w - m_w) / 2.0, y = (m_screen_h - m_h) / 2.0;
    const auto g = bar_geometry();
    if (a & ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT) x = g.left_room() + MARGIN - PAD;
    if (a & ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT) x = m_screen_w - m_w - (MARGIN - PAD) - g.right_room();
    if (a & ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) y = g.top_room() + MARGIN - PAD;
    if (a & ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM) y = m_screen_h - m_h - (MARGIN - PAD) - g.bottom_room();
    const image::Stats under = image::region(m_thumb, x / m_screen_w, y / m_screen_h, (x + m_w) / m_screen_w, (y + m_h) / m_screen_h);

    m_accent = image::accent(m_thumb);
    m_color  = is_fixed ? fixed : image::readable(m_accent, under);
    // A soft shadow of the opposite brightness; stronger where the picture is busy.
    const bool   light = 0.2126 * m_color.r + 0.7152 * m_color.g + 0.0722 * m_color.b > 0.5;
    const double alpha = std::clamp(0.22 + under.spread * 1.6, 0.22, 0.6);
    m_shadow           = light ? theme::hex(0x000000, alpha) : theme::hex(0xffffff, alpha * 0.8);
}

void DeskClock::draw(cairo_t* cr, int w, int h) {
    if (digital()) {
        const double cx = PAD, cy = PAD, cw = w - 2 * PAD, ch = h - 2 * PAD, r = std::min(28.0, ch * 0.18);
        draw::fill_rounded(cr, cx, cy + 3, cw, ch, r, theme::Color{0, 0, 0, 0.18}); // a soft shadow
        draw::fill_rounded(cr, cx, cy, cw, ch, r, theme::panel());
        draw::rounded_rect(cr, cx + 0.5, cy + 0.5, cw - 1, ch - 1, r);
        draw::color(cr, theme::fade(theme::surface0, 0.9));
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
        const auto   nl = m_time.find('\n');
        const double ty = cy + CARD_PAD;
        draw::text(cr, std::round((w - m_line_w[0]) / 2.0), ty, m_time.substr(0, nl), digital_font(false));
        if (nl != std::string::npos) {
            auto         mf = digital_font(true);
            const double mx = std::round((w - m_line_w[1]) / 2.0), my = ty + m_line_h;
            if (gradient()) mf.fill = clock_gradient(mf.color, m_accent, mx, my, m_line_w[1], m_line_h);
            draw::text(cr, mx, my, m_time.substr(nl + 1), mf);
            if (mf.fill) cairo_pattern_destroy(mf.fill);
        }
        if (m_date_w > 0) {
            std::string date = m_date;
            for (auto& c : date) c = (char)toupper((unsigned char)c);
            const double bw = m_date_w + 24, bh = m_date_h + 10, bx = std::round((w - bw) / 2.0), by = ty + m_time_h + 8;
            draw::fill_rounded(cr, bx, by, bw, bh, bh / 2, theme::surface1);
            draw::text(cr, bx + 12, by + 5, date, badge_font());
        }
        return;
    }
    auto tf = time_font(), df = date_font();
    const double tx = std::round((w - m_time_w) / 2.0), ty = PAD;
    const double dx = std::round((w - m_date_w) / 2.0), dy = PAD + m_time_h;

    // Shadow first: the same text a few times around a point just below, very faint each
    // time, which reads as a blur without having to compute one.
    const double r = std::max(2.0, tf.px * 0.03);
    theme::Color s = m_shadow;
    s.a /= 5;
    tf.color = df.color = s;
    // the time: one line, or the hours over the minutes, each line centred
    auto put_time = [&](double ox, double oy) {
        const auto nl = m_time.find('\n');
        if (nl == std::string::npos) {
            draw::text(cr, tx + ox, ty + oy, m_time, tf);
            return;
        }
        draw::text(cr, std::round((w - m_line_w[0]) / 2.0) + ox, ty + oy, m_time.substr(0, nl), tf);
        draw::text(cr, std::round((w - m_line_w[1]) / 2.0) + ox, ty + oy + m_line_h, m_time.substr(nl + 1), tf);
    };
    for (auto [ox, oy] : {std::pair{0.0, 1.0}, {-0.7, 0.7}, {0.7, 0.7}, {0.0, 0.3}, {0.0, 1.6}}) {
        put_time(ox * r, oy * r);
        if (!m_date.empty()) draw::text(cr, dx + ox * r * 0.5, dy + oy * r * 0.5, m_date, df);
    }

    tf.color = m_color;
    if (gradient()) tf.fill = clock_gradient(m_color, m_accent, tx, ty, m_time_w, m_time_h);
    put_time(0, 0);
    if (tf.fill) cairo_pattern_destroy(tf.fill);
    if (!m_date.empty()) {
        df.color   = m_color;
        df.color.a = 0.86;
        draw::text(cr, dx, dy, m_date, df);
    }
}
