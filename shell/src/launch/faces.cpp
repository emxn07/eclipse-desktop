// The richer faces of the sound, brightness, battery, system and weather panels (see faces.hpp).
// Each is drawn only when the panel draws a frame: nothing here animates on its own.
#include "faces.hpp"

#include <algorithm>
#include <cmath>

#include "draw.hpp"
#include "icons.hpp"

namespace faces {
namespace {

constexpr double START = 0.75 * M_PI, SWEEP = 1.5 * M_PI; // a dial's ring: from bottom left, round over the top, to bottom right

theme::Color mix(const theme::Color& a, const theme::Color& b, double t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}
draw::TextOpts heavy(double px, theme::Color c) {
    draw::TextOpts o{theme::font_bold, c};
    o.px = px;
    return o;
}
draw::TextOpts plain(double px, theme::Color c) {
    draw::TextOpts o{theme::font, c};
    o.px = px;
    return o;
}
int width_of(const std::string& s, const draw::TextOpts& o) {
    int w, h;
    draw::measure(s, o, w, h);
    return w;
}
int height_of(const std::string& s, const draw::TextOpts& o) {
    int w, h;
    draw::measure(s.empty() ? "0" : s, o, w, h);
    return h;
}
void centred(cairo_t* cr, double cx, double cy, const std::string& s, const draw::TextOpts& o) {
    draw::text_vcenter(cr, std::round(cx - width_of(s, o) / 2.0), cy, s, o);
}

// An arc from a0 to a1 whose colour runs from c0 to c1, in short steps (cairo has no gradient
// along a curve), with round ends
void gradient_arc(cairo_t* cr, double cx, double cy, double r, double a0, double a1, double width, theme::Color c0, theme::Color c1) {
    if (a1 - a0 < 1e-3) return;
    const int n = std::max(2, (int)std::ceil((a1 - a0) / (M_PI / 40)));
    cairo_set_line_width(cr, width);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    for (int i = 0; i < n; i++) {
        const double s = a0 + (a1 - a0) * i / n, e = a0 + (a1 - a0) * (i + 1) / n + 0.004; // (a hair over: no seams)
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, r, s, e);
        draw::color(cr, mix(c0, c1, (i + 0.5) / n));
        cairo_stroke(cr);
    }
    for (auto [a, c] : {std::pair{a0, c0}, std::pair{a1, c1}}) { // the round ends
        cairo_new_path(cr);
        cairo_arc(cr, cx + r * std::cos(a), cy + r * std::sin(a), width / 2, 0, 2 * M_PI);
        draw::color(cr, c);
        cairo_fill(cr);
    }
}

// a pill with a fact in it
double chip(cairo_t* cr, double x, double cy, const std::string& s, theme::Color fg) {
    const auto   o = plain(11.5, fg);
    const double w = width_of(s, o) + 20;
    draw::fill_rounded(cr, x, cy - 12, w, 24, 12, theme::fade(theme::surface0, 0.8));
    draw::text_vcenter(cr, x + 10, cy, s, o);
    return w;
}

// a ring for the system card: the track, the level in a gradient, the reading in the middle
void ring(cairo_t* cr, double cx, double cy, double r, double level, theme::Color c, const std::string& value, const std::string& name) {
    cairo_new_path(cr);
    cairo_set_line_width(cr, 9);
    cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
    draw::color(cr, theme::fade(theme::surface1, 0.7));
    cairo_stroke(cr);
    const double a0 = -M_PI / 2, a1 = a0 + 2 * M_PI * std::clamp(level, 0.0, 1.0);
    if (level > 0.003) gradient_arc(cr, cx, cy, r, a0, a1, 9, theme::fade(c, 0.55), c);
    centred(cr, cx, cy - 1, value, heavy(17, theme::text));
    centred(cr, cx, cy + r + 20, name, plain(12, theme::subtext));
}

// a battery body: rounded, a nub on the right, filled from the left to `level`
void battery(cairo_t* cr, double x, double y, double w, double h, double level, theme::Color c, bool bolt) {
    const double r = h * 0.22;
    draw::rounded_rect(cr, x + 2, y + 2, w - 4, h - 4, r);
    draw::color(cr, theme::fade(theme::text, 0.55));
    cairo_set_line_width(cr, 4);
    cairo_stroke(cr);
    draw::fill_rounded(cr, x + w + 4, y + h / 2 - h * 0.2, 8, h * 0.4, 4, theme::fade(theme::text, 0.55));
    const double ix = x + 9, iy = y + 9, iw = w - 18, ih = h - 18, ir = std::max(3.0, r - 7);
    draw::fill_rounded(cr, ix, iy, iw, ih, ir, theme::fade(theme::surface1, 0.6));
    if (level > 0) {
        cairo_save(cr);
        cairo_rectangle(cr, ix, iy, std::max(2 * ir, iw * level), ih);
        cairo_clip(cr);
        cairo_pattern_t* g = cairo_pattern_create_linear(0, iy, 0, iy + ih);
        cairo_pattern_add_color_stop_rgba(g, 0, std::min(1.0, c.r + 0.1), std::min(1.0, c.g + 0.1), std::min(1.0, c.b + 0.1), 1);
        cairo_pattern_add_color_stop_rgba(g, 1, c.r * 0.8, c.g * 0.8, c.b * 0.8, 1);
        draw::rounded_rect(cr, ix, iy, iw, ih, ir);
        cairo_set_source(cr, g);
        cairo_fill(cr);
        cairo_pattern_destroy(g);
        cairo_restore(cr);
    }
    if (bolt) {
        const double cx = x + w / 2, cy = y + h / 2, k = h / 80;
        cairo_new_path(cr);
        cairo_move_to(cr, cx + 6 * k, cy - 24 * k);
        cairo_line_to(cr, cx - 13 * k, cy + 4 * k);
        cairo_line_to(cr, cx - 1 * k, cy + 4 * k);
        cairo_line_to(cr, cx - 6 * k, cy + 24 * k);
        cairo_line_to(cr, cx + 13 * k, cy - 4 * k);
        cairo_line_to(cr, cx + 1 * k, cy - 4 * k);
        cairo_close_path(cr);
        draw::color(cr, theme::crust);
        cairo_set_line_width(cr, 3.5);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_stroke_preserve(cr);
        draw::color(cr, theme::text);
        cairo_fill(cr);
    }
}

void hero_battery(cairo_t* cr, const Item& it, double x, double y, double w, double h) {
    const HeroData& d     = *it.hero;
    const double    level = d.battery ? std::clamp(it.value, 0, 100) / 100.0 : 0;
    const theme::Color c  = !d.battery ? theme::overlay0 : d.charging ? theme::green : it.value <= 15 && !d.plugged ? theme::red : it.icon_color;
    // a glow of its colour behind the battery
    cairo_pattern_t* glow = cairo_pattern_create_radial(x + 100, y + 70, 10, x + 100, y + 70, 130);
    cairo_pattern_add_color_stop_rgba(glow, 0, c.r, c.g, c.b, 0.20);
    cairo_pattern_add_color_stop_rgba(glow, 1, c.r, c.g, c.b, 0);
    cairo_save(cr);
    draw::rounded_rect(cr, x, y, w, h - 6, 18);
    cairo_clip(cr);
    cairo_set_source(cr, glow);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_pattern_destroy(glow);
    battery(cr, x + 24, y + 30, 150, 80, level, c, d.battery && (d.charging || d.plugged));
    const double tx = x + 214;
    const auto   big = heavy(46, theme::text);
    const std::string v = d.battery ? std::to_string(it.value) + "%" : "–";
    const int    vh = height_of(v, big);
    draw::text(cr, tx, y + 20, v, big);
    draw::text(cr, tx, y + 20 + vh, it.title, heavy(14, c));
    if (!it.subtitle.empty()) draw::text(cr, tx, y + 20 + vh + 22, it.subtitle, {theme::font, theme::subtext, (int)(x + w - tx - 12)});
    double cx = x + 24;
    for (auto& s : d.chips) {
        if (cx + width_of(s, plain(11.5, theme::text)) + 20 > x + w - 12) break;
        cx += chip(cr, cx, y + h - 28, s, theme::text) + 8;
    }
}

void hero_system(cairo_t* cr, const Item& it, double x, double y, double w, double h) {
    const HeroData& d = *it.hero;
    const size_t    n = d.a.size();
    if (!n) return;
    static const theme::Color* const colours[4] = {&theme::peach, &theme::mauve, &theme::yellow, &theme::teal};
    const double r = std::min(46.0, w / n / 2 - 22);
    for (size_t i = 0; i < n; i++) {
        const double cx = x + w * (i + 0.5) / n, cy = y + 16 + r + 6;
        theme::Color c = *colours[std::min<size_t>(i, 3)];
        if (d.a[i] >= 0.85) c = theme::red;
        ring(cr, cx, cy, r, d.a[i], c, i < d.values.size() ? d.values[i] : "", i < d.labels.size() ? d.labels[i] : "");
    }
    double cx = x + 16;
    for (auto& s : d.chips) {
        if (cx + width_of(s, plain(11.5, theme::text)) + 20 > x + w - 12) break;
        cx += chip(cr, cx, y + h - 22, s, theme::subtext) + 8;
    }
}

void hero_weather(cairo_t* cr, const Item& it, double x, double y, double w, double h) {
    const HeroData& d = *it.hero;
    // now: the sky's icon large, the temperature, what it's like, where; the facts at the right
    cairo_pattern_t* glow = cairo_pattern_create_radial(x + 70, y + 60, 8, x + 70, y + 60, 150);
    const theme::Color gc = it.icon_color;
    cairo_pattern_add_color_stop_rgba(glow, 0, gc.r, gc.g, gc.b, 0.22);
    cairo_pattern_add_color_stop_rgba(glow, 1, gc.r, gc.g, gc.b, 0);
    cairo_save(cr);
    draw::rounded_rect(cr, x, y, w, h - 4, 18);
    cairo_clip(cr);
    cairo_set_source(cr, glow);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_pattern_destroy(glow);
    draw::TextOpts io{theme::font_big, it.icon_color};
    io.px = 64;
    if (it.icon) centred(cr, x + 70, y + 62, it.icon, io);
    const auto big = heavy(48, theme::text);
    draw::text(cr, x + 140, y + 14, it.title, big);
    const int th = height_of(it.title, big);
    draw::text(cr, x + 142, y + 14 + th - 4, it.subtitle, heavy(13, theme::text));
    draw::text(cr, x + 142, y + 14 + th + 14, it.note, {theme::font, theme::subtext, (int)(w - 160 - 120)});
    double fy = y + 28;
    for (auto& s : d.chips) { // feels like, humidity, wind
        const auto o = plain(12, theme::subtext);
        draw::text_vcenter(cr, x + w - 16 - width_of(s, o), fy, s, o);
        fy += 22;
    }

    // the next hours: the temperature as a soft curve, each hour's icon and time under it
    const size_t n = d.a.size();
    const double gx = x + 22, gw = w - 44, gy = y + 150, gh = 46;
    if (n >= 2) {
        const auto [lo_it, hi_it] = std::minmax_element(d.a.begin(), d.a.end());
        const double lo = *lo_it, span = std::max(1.0, (double)*hi_it - lo);
        auto px = [&](size_t i) { return gx + gw * i / (n - 1); };
        auto py = [&](size_t i) { return gy + gh - gh * (d.a[i] - lo) / span; };
        auto curve = [&] {
            cairo_move_to(cr, px(0), py(0));
            for (size_t i = 1; i < n; i++) {
                const double mx = (px(i - 1) + px(i)) / 2;
                cairo_curve_to(cr, mx, py(i - 1), mx, py(i), px(i), py(i));
            }
        };
        cairo_new_path(cr);
        curve();
        cairo_line_to(cr, px(n - 1), gy + gh + 30);
        cairo_line_to(cr, px(0), gy + gh + 30);
        cairo_close_path(cr);
        cairo_pattern_t* f = cairo_pattern_create_linear(0, gy, 0, gy + gh + 30);
        cairo_pattern_add_color_stop_rgba(f, 0, gc.r, gc.g, gc.b, 0.30);
        cairo_pattern_add_color_stop_rgba(f, 1, gc.r, gc.g, gc.b, 0);
        cairo_set_source(cr, f);
        cairo_fill(cr);
        cairo_pattern_destroy(f);
        cairo_new_path(cr);
        curve();
        draw::color(cr, gc);
        cairo_set_line_width(cr, 2.5);
        cairo_stroke(cr);
        for (size_t i = 0; i < n; i++) {
            if (i % 2) continue; // every other hour: room for the words
            cairo_new_path(cr);
            cairo_arc(cr, px(i), py(i), 3.5, 0, 2 * M_PI);
            draw::color(cr, theme::text);
            cairo_fill(cr);
            centred(cr, px(i), py(i) - 14, std::to_string((int)std::lround(d.a[i])) + "°", heavy(11.5, theme::text));
            if (i < d.icons.size()) centred(cr, px(i), gy + gh + 22, d.icons[i], {theme::font_big, theme::subtext});
            if (i < d.labels.size()) centred(cr, px(i), gy + gh + 44, d.labels[i], plain(11, theme::overlay0));
        }
    }

    // the next days: a column each, its name, its icon, the high over the low, the chance of rain
    const size_t m = d.day_names.size();
    if (!m) return;
    const double dy = y + 272, cw = (w - 16) / m;
    for (size_t i = 0; i < m; i++) {
        const double cx = x + 8 + cw * (i + 0.5);
        if (i == 0) draw::fill_rounded(cr, cx - cw / 2 + 3, dy - 6, cw - 6, h - (dy - y) - 2, 14, theme::fade(theme::surface0, 0.7));
        centred(cr, cx, dy + 10, d.day_names[i], heavy(11.5, i == 0 ? theme::text : theme::subtext));
        if (i < d.day_icons.size()) centred(cr, cx, dy + 36, d.day_icons[i], {theme::font_big, it.icon_color});
        centred(cr, cx, dy + 62, std::to_string(d.day_hi[i]) + "°", heavy(13, theme::text));
        centred(cr, cx, dy + 80, std::to_string(d.day_lo[i]) + "°", plain(12, theme::overlay0));
        if (i < d.day_rain.size() && d.day_rain[i] >= 0) { // the chance of rain as a little bar
            const double bw = cw - 24, bx = cx - bw / 2, by = dy + 96;
            draw::fill_rounded(cr, bx, by, bw, 4, 2, theme::fade(theme::surface1, 0.8));
            draw::fill_rounded(cr, bx, by, std::max(4.0, bw * d.day_rain[i] / 100.0), 4, 2, theme::fade(theme::blue, 0.9));
        }
    }
}

} // namespace

int hero_h(const Item& it) {
    if (!it.hero) return 40;
    switch (it.hero->kind) {
        case HERO_BATTERY: return 176;
        case HERO_SYSTEM: return 200;
        case HERO_WEATHER: return 392;
        default: return 40;
    }
}

void draw_dial(cairo_t* cr, const Item& it, double x, double y, double w, double h, bool selected, double& cx, double& cy, double& r) {
    cx = x + w / 2, cy = y + h / 2 + 8, r = std::min(84.0, h * 0.36);
    const bool         off = it.faded; // muted
    const theme::Color c0  = off ? theme::overlay0 : it.icon_color, c1 = off ? theme::overlay0 : it.color2;
    const double       v   = std::clamp(it.value, 0, 100) / 100.0, end = START + SWEEP * v;
    // a soft glow of the level behind everything
    cairo_pattern_t* glow = cairo_pattern_create_radial(cx, cy, r * 0.3, cx, cy, r * 1.5);
    cairo_pattern_add_color_stop_rgba(glow, 0, c1.r, c1.g, c1.b, off ? 0 : 0.10 + 0.12 * v);
    cairo_pattern_add_color_stop_rgba(glow, 1, c1.r, c1.g, c1.b, 0);
    cairo_set_source(cr, glow);
    cairo_arc(cr, cx, cy, r * 1.5, 0, 2 * M_PI);
    cairo_fill(cr);
    cairo_pattern_destroy(glow);
    // ticks outside the ring, every 5 %: lit up to the level
    for (int i = 0; i <= 20; i++) {
        const double a = START + SWEEP * i / 20.0, tr = r + 19;
        cairo_new_path(cr);
        cairo_arc(cr, cx + tr * std::cos(a), cy + tr * std::sin(a), i % 5 == 0 ? 2.2 : 1.4, 0, 2 * M_PI);
        draw::color(cr, i / 20.0 <= v + 1e-6 && !off ? mix(c0, c1, i / 20.0) : theme::fade(theme::overlay0, 0.5));
        cairo_fill(cr);
    }
    // the track, then the level
    cairo_new_path(cr);
    cairo_set_line_width(cr, 14);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_arc(cr, cx, cy, r, START, START + SWEEP);
    draw::color(cr, theme::fade(theme::surface1, 0.65));
    cairo_stroke(cr);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    if (v > 0.002) gradient_arc(cr, cx, cy, r, START, end, 14, c0, mix(c0, c1, v));
    // the knob, where the level ends
    const double kx = cx + r * std::cos(end), ky = cy + r * std::sin(end);
    cairo_new_path(cr);
    cairo_arc(cr, kx, ky, selected ? 11 : 10, 0, 2 * M_PI);
    draw::color(cr, theme::text);
    cairo_fill_preserve(cr);
    draw::color(cr, mix(c0, c1, v));
    cairo_set_line_width(cr, 3);
    cairo_stroke(cr);
    // in the middle: its icon, the level, its name
    if (it.icon) centred(cr, cx, cy - 38, it.icon, {theme::font_big, off ? theme::overlay0 : c1});
    const auto        num = heavy(40, off ? theme::overlay0 : theme::text);
    const std::string vs  = std::to_string(it.value);
    const int         nw = width_of(vs, num);
    draw::text_vcenter(cr, std::round(cx - nw / 2.0 - 6), cy + 2, vs, num);
    draw::text_vcenter(cr, std::round(cx + nw / 2.0 - 4), cy + 8, "%", heavy(15, theme::subtext));
    centred(cr, cx, cy + 36, off ? "Muted" : it.title, plain(12.5, off ? theme::red : theme::subtext));
    // the ends' words, under the ring's ends
    centred(cr, cx + (r + 4) * std::cos(START), cy + (r + 4) * std::sin(START) + 22, "0", plain(11, theme::overlay0));
    centred(cr, cx + (r + 4) * std::cos(START + SWEEP), cy + (r + 4) * std::sin(START + SWEEP) + 22, "100", plain(11, theme::overlay0));
}

int dial_value(double cx, double cy, double r, double px, double py) {
    const double dx = px - cx, dy = py - cy;
    if (std::hypot(dx, dy) < r * 0.55) return -1; // the middle
    double a = std::atan2(dy, dx);
    while (a < START) a += 2 * M_PI;
    double f = (a - START) / SWEEP;
    if (f > 1) f = f < 1 + (2 * M_PI - SWEEP) / SWEEP / 2 ? 1 : 0; // the gap at the bottom: the nearer end
    return (int)std::lround(std::clamp(f, 0.0, 1.0) * 100);
}

void draw_hero(cairo_t* cr, const Item& it, double x, double y, double w, double h) {
    if (!it.hero) return;
    draw::fill_rounded(cr, x, y + 2, w, h - 6, 18, theme::fade(theme::surface0, 0.45));
    switch (it.hero->kind) {
        case HERO_BATTERY: hero_battery(cr, it, x, y, w, h); break;
        case HERO_SYSTEM: hero_system(cr, it, x, y, w, h); break;
        case HERO_WEATHER: hero_weather(cr, it, x, y, w, h); break;
        default: break;
    }
}

} // namespace faces
