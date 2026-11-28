#include "deskwidgets.hpp"

#include <linux/input-event-codes.h>
#include <unistd.h>

#include <sys/statvfs.h>

#include <algorithm>
#include <map>
#include <cmath>
#include <cstring>
#include <ctime>

#include "config.hpp"
#include "draw.hpp"
#include "icons.hpp"
#include "image.hpp"
#include "util.hpp"

namespace {

constexpr int MARGIN = 48;

// "120,400": a place the pointer put it (left and top, logical px)
// (kept off a side bar on the left: a card put by the left edge before the bar moved there would be under it)
bool xy(const std::string& pos, int& x, int& y) {
    if (sscanf(pos.c_str(), "%d,%d", &x, &y) != 2) return false;
    x = std::max(x, bar_geometry().left_room() + 4 * bar_geometry().vertical);
    return true;
}

// A card's place: the same nine positions as the clock, clear of the bar; or where it was dragged
void place(LayerSurface::Config& cfg, const std::string& pos) {
    if (int x, y; xy(pos, x, y)) {
        cfg.anchor     = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
        cfg.exclusive  = -1;
        cfg.margin_top = y, cfg.margin_left = x, cfg.margin_bottom = cfg.margin_right = 0;
        cfg.layer             = ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM;
        cfg.free_after_upload = true;
        return;
    }
    uint32_t a = 0;
    if (pos.find("top") != std::string::npos) a |= ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    if (pos.find("bottom") != std::string::npos) a |= ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
    if (pos.find("left") != std::string::npos) a |= ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    if (pos.find("right") != std::string::npos) a |= ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    const auto g      = bar_geometry();
    cfg.anchor        = a;
    cfg.exclusive     = -1;
    cfg.margin_top    = g.top_room() + MARGIN;
    cfg.margin_bottom = g.bottom_room() + MARGIN;
    cfg.margin_left   = g.left_room() + MARGIN;
    cfg.margin_right  = g.right_room() + MARGIN;
    cfg.layer             = ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM;
    cfg.free_after_upload = true;
}

// Where a card sits now (its top-left corner on the screen), whatever its position says
void corner(const std::string& pos, int cw, int ch, int sw, int sh, int& x, int& y) {
    if (xy(pos, x, y)) return;
    const auto g = bar_geometry();
    x = pos.find("left") != std::string::npos ? g.left_room() + MARGIN : pos.find("right") != std::string::npos ? sw - cw - MARGIN - g.right_room() : (sw - cw) / 2;
    y = pos.find("top") != std::string::npos      ? g.top_room() + MARGIN
        : pos.find("bottom") != std::string::npos ? sh - ch - MARGIN - g.bottom_room()
                                                  : (sh - ch) / 2;
}

// Drag a card with the left button to move it; a press that doesn't move is a click
// (`click`, with where it was). Other buttons click at once.
// Where a card is set to go (its _position setting)
std::string position_of(const std::string& key) {
    for (auto& [k, v] : std::initializer_list<std::pair<const char*, const std::string*>>{
             {"desk_media_position", &config().desk_media_position}, {"desk_calendar_position", &config().desk_calendar_position},
             {"desk_analog_position", &config().desk_analog_position}, {"desk_usage_position", &config().desk_usage_position},
             {"desk_timer_position", &config().desk_timer_position}, {"desk_weather_position", &config().desk_weather_position},
             {"desk_battery_position", &config().desk_battery_position}})
        if (key == k) return *v;
    return "";
}

// A card's size (desk_scale.NAME; NAME from its _position key: desk_weather_position -> weather).
// While its corner is being dragged, the size it has so far.
std::map<std::string, double> g_live_scale;
std::string scale_name(const std::string& key) {
    std::string n = key.rfind("desk_", 0) == 0 ? key.substr(5) : key;
    if (n.size() > 9 && n.compare(n.size() - 9, 9, "_position") == 0) n.resize(n.size() - 9);
    return n;
}
double scale_of(const std::string& key) {
    if (auto it = g_live_scale.find(key); it != g_live_scale.end()) return it->second;
    auto it = config().desk_scale.find(scale_name(key));
    return it != config().desk_scale.end() ? it->second : 1.0;
}

// Every card that can be dragged, so a dragged one can line up with the others. Each entry lives
// as long as its surface (the surface's callbacks hold it); the list keeps only weak references.
struct Drag {
    bool          down = false, moving = false, resizing = false; // resizing: pressed on its bottom-right corner
    double        k0 = 1, w0 = 0, h0 = 0;                         // (the size when the resize began)
    double        px = 0, py = 0;
    int           x = 0, y = 0, sw = 0, sh = 0;
    LayerSurface* s = nullptr;
    Output*       o = nullptr;
    std::string   key;
};
std::vector<std::weak_ptr<Drag>> g_draggable;

// Serpantinum's snapping (widgets/WidgetRedactor.qml, calculateSnap): within 12 px, the dragged
// card's left edge, middle or right edge goes to the screen's middle or to another card's edge or
// middle; the same up and down. Then it is kept on the screen.
void snap(const Drag& d, int& x, int& y) {
    constexpr double NEAR = 12;
    const double w = d.s->width(), h = d.s->height();
    double best_x = NEAR, best_y = NEAR, sx = x, sy = y;
    auto try_x = [&](double target) {
        for (double edge : {(double)x, x + w / 2, x + w})
            if (std::abs(edge - target) < best_x) best_x = std::abs(edge - target), sx = x + (target - edge);
    };
    auto try_y = [&](double target) {
        for (double edge : {(double)y, y + h / 2, y + h})
            if (std::abs(edge - target) < best_y) best_y = std::abs(edge - target), sy = y + (target - edge);
    };
    try_x(d.sw / 2.0);
    try_y(d.sh / 2.0);
    for (auto& weak : g_draggable) {
        auto other = weak.lock();
        if (!other || other.get() == &d || other->o != d.o || !other->s) continue;
        int ox, oy;
        corner(position_of(other->key), other->s->width(), other->s->height(), d.sw, d.sh, ox, oy);
        const double ow = other->s->width(), oh = other->s->height();
        for (double t : {(double)ox, ox + ow / 2, ox + ow}) try_x(t);
        for (double t : {(double)oy, oy + oh / 2, oy + oh}) try_y(t);
    }
    x = std::clamp((int)std::lround(sx), 0, std::max(0, d.sw - (int)w));
    y = std::clamp((int)std::lround(sy), 0, std::max(0, d.sh - (int)h));
}

void make_draggable(LayerSurface& s, Output* o, const std::string& key, std::function<void(uint32_t, double, double)> click) {
    auto st = std::make_shared<Drag>();
    st->s = &s, st->o = o, st->key = key;
    std::erase_if(g_draggable, [](auto& w) { return w.expired(); });
    g_draggable.push_back(st);
    s.on_click = [st, click](uint32_t b, double x, double y) {
        if (b == BTN_RIGHT) { // the menu, with Remove for this card
            int cx = 0, cy = 0;
            if (desk::menu && st->o && desk::screen_size && desk::screen_size(st->o->name, st->sw, st->sh)) {
                corner(position_of(st->key), st->s->width(), st->s->height(), st->sw, st->sh, cx, cy);
                desk::menu(st->o, st->key, cx + (int)x, cy + (int)y);
            }
            return;
        }
        if (b != BTN_LEFT) {
            const double k = scale_of(st->key);
            if (click) click(b, x / k, y / k);
            return;
        }
        st->down = true, st->moving = false, st->px = x, st->py = y;
        // the bottom-right corner: resize (Serpantinum's widgets resize from theirs)
        st->resizing = x > st->s->width() - 18 && y > st->s->height() - 18;
        st->k0 = scale_of(st->key), st->w0 = st->s->width(), st->h0 = st->s->height();
    };
    s.on_motion = [st, &s, o, key](double x, double y) {
        if (!st->down) return;
        if (st->resizing) { // the size follows the pointer (the top-left corner stays put)
            const double k = std::clamp(st->k0 * (st->w0 + (x - st->px)) / st->w0, 0.6, 2.0);
            if (std::abs(k - scale_of(key)) < 0.01) return;
            if (!st->moving) // the surface as big as the card can get, for the drag: past its old edge the
                             // pointer would no longer be on it, and its moves would be lost
                s.set_size((int)std::lround(st->w0 / st->k0 * 2.0), (int)std::lround(st->h0 / st->k0 * 2.0));
            g_live_scale[key] = k;
            s.request_redraw();
            st->moving = true;
            return;
        }
        if (!st->moving) {
            if (std::hypot(x - st->px, y - st->py) < 5) return; // not yet: it may be a click
            if (!desk::screen_size || !o || !desk::screen_size(o->name, st->sw, st->sh)) return;
            corner(position_of(key), s.width(), s.height(), st->sw, st->sh, st->x, st->y);
            st->moving = true;
            s.set_anchor(ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
        }
        // the card follows the pointer (it moves by as much as the pointer moved on it), then
        // lines up with the screen's middle or another card if one is near
        st->x += (int)std::lround(x - st->px);
        st->y += (int)std::lround(y - st->py);
        // (the next move starts from where it is shown: while snapped, the pointer drifts off the
        // point it held, and once that is more than the snapping distance the card lets go)
        snap(*st, st->x, st->y);
        s.set_margins(st->y, 0, 0, st->x);
    };
    s.on_release = [st, click, key](uint32_t, double, double) {
        if (!st->down) return;
        st->down = false;
        if (st->resizing && st->moving) { // keep the size (eclipsed remakes the card at it)
            char v[16];
            snprintf(v, sizeof v, "%.2f", scale_of(key));
            st->s->set_size((int)std::lround(st->w0 / st->k0 * scale_of(key)), (int)std::lround(st->h0 / st->k0 * scale_of(key)));
            g_live_scale.erase(key);
            if (desk::save_position) desk::save_position("desk_scale." + scale_name(key), v);
            return;
        }
        if (st->moving) {
            if (desk::save_position) desk::save_position(key, std::to_string(st->x) + "," + std::to_string(st->y));
        } else if (click) {
            const double k = scale_of(key);
            click(BTN_LEFT, st->px / k, st->py / k);
        }
    };
}

void card(cairo_t* cr, int w, int h) {
    draw::fill_rounded(cr, 0, 0, w, h, 18, theme::panel());
    draw::rounded_rect(cr, 0.5, 0.5, w - 1, h - 1, 18);
    draw::color(cr, theme::fade(theme::surface0, 0.9));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
}

} // namespace

// ------------------------------------------------------------------ now playing
constexpr int MW = 340, MH = 104, ART = 80;

namespace desk {
// The same cache the media panel fills: art given as a web address is fetched once
std::string art_file(const std::string& url, bool& waiting) {
    waiting = false;
    const std::string file = image::art_path(url);
    if (file.empty() || url.rfind("file://", 0) == 0) return file;
    const std::string dir = file.substr(0, file.rfind('/'));
    if (access(file.c_str(), R_OK) == 0) return file;
    waiting = true;
    if (access((file + ".part").c_str(), F_OK) != 0) {
        util::spawn("mkdir -p '" + dir + "' && curl -sfL --max-time 15 -o '" + file + ".part' '" + url + "' && mv '" + file + ".part' '" +
                    file + "' || rm -f '" + file + ".part'");
    }
    return "";
}

std::function<bool(const std::string&, int&, int&)>          screen_size;
std::function<void(const std::string&, const std::string&)> save_position;
std::function<void(Output*, const std::string&, int, int)>   menu;
}

DeskMedia::DeskMedia(Client& c, Output* o, Status* status) : m_client(c), m_output(o), m_status(status) {}

DeskMedia::~DeskMedia() {
    if (m_art) cairo_surface_destroy(m_art);
    invalidate();
}

void DeskMedia::show(const Status::Media& m) {
    m_media = m;
    invalidate();
    if (!m.ok || (m.title.empty() && m.artist.empty())) {
        m_surface.reset(); // nothing to show: no surface at all
        return;
    }
    const std::string path = desk::art_file(m.art, m_waiting);
    if (path != m_art_path) {
        if (m_art) cairo_surface_destroy(m_art);
        m_art      = nullptr;
        m_art_path = path;
        m_tint     = {0, 0, 0, 0};
        if (!path.empty()) {
            const int px = ART * std::max(1, m_output ? m_output->scale : 1);
            if (cairo_surface_t* img = image::load(path, px, px)) {
                m_art      = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
                cairo_t* cr = cairo_create(m_art);
                image::paint_cover(cr, img, px, px);
                cairo_destroy(cr);
                cairo_surface_destroy(img);
                m_tint = image::accent(image::thumb(m_art, 16, 16)); // (read once per song)
                m_tint.a = 1;
            }
        }
    }
    if (!m_surface) {
        LayerSurface::Config cfg;
        place(cfg, config().desk_media_position);
        cfg.width  = (int)std::lround(MW * scale_of("desk_media_position"));
        cfg.height = (int)std::lround(MH * scale_of("desk_media_position"));
        cfg.ns     = "eclipse-desk-media";
        cfg.paced  = true; // under a window: no frames at all
        cfg.output = m_output;
        m_surface  = std::make_unique<LayerSurface>(m_client, cfg);
        m_surface->on_draw  = [this](cairo_t* cr, int w, int h) { // drawn at its own size, scaled to the card's (desk_scale)
            const double k = scale_of("desk_media_position");
            cairo_scale(cr, k, k);
            draw(cr, MW, MH); // (its own size: while its corner is dragged the surface is bigger than it)
        };
        make_draggable(*m_surface, m_output, "desk_media_position", [this](uint32_t b, double, double) {
            if (b == BTN_LEFT && m_status) m_status->media_command(m_media.player, "PlayPause");
            else if (b == BTN_MIDDLE && m_status) m_status->media_command(m_media.player, "Next"); // (right: the menu)
        });
    }
    m_surface->request_redraw();
}

void DeskMedia::draw(cairo_t* cr, int w, int h) {
    // The card, art and text change once a song; the bars thirty times a second. Keep the first
    // as a ready-made picture at the screen's resolution and paint the bars over it.
    cairo_surface_t* target = cairo_get_target(cr);
    const int        scale  = std::max(1, cairo_image_surface_get_width(target) / std::max(1, w));
    if (!m_static) {
        m_static    = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w * scale, h * scale);
        cairo_t* sc = cairo_create(m_static);
        cairo_scale(sc, scale, scale);
        paint_static(sc, w, h);
        cairo_destroy(sc);
    }
    cairo_save(cr);
    cairo_scale(cr, 1.0 / scale, 1.0 / scale);
    cairo_set_source_surface(cr, m_static, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    if (m_levels && m_media.playing) { // the music, faintly, across the bottom of the card
        const auto&  lv = *m_levels;
        const double x0 = ART + 26, bw = (w - x0 - 14) / (double)lv.size();
        for (size_t i = 0; i < lv.size(); i++) {
            const double bh = std::max(1.0, (h - 16) * 0.55 * lv[i] / 255.0);
            draw::fill_rounded(cr, x0 + i * bw + 1, h - 8 - bh, bw - 2, bh, 1.5, theme::fade(theme::teal, 0.22));
        }
    }
}

void DeskMedia::paint_static(cairo_t* cr, int w, int h) {
    card(cr, w, h);
    const double ax = 12, ay = (h - ART) / 2.0;
    if (m_tint.a > 0) { // the art's colour, washed in from the left and fading out by the right
        const theme::Color& c = m_tint;
        cairo_save(cr);
        draw::rounded_rect(cr, 0, 0, w, h, 18);
        cairo_clip(cr);
        cairo_pattern_t* wash = cairo_pattern_create_linear(0, 0, w, 0);
        cairo_pattern_add_color_stop_rgba(wash, 0, c.r, c.g, c.b, 0.34);
        cairo_pattern_add_color_stop_rgba(wash, 0.55, c.r, c.g, c.b, 0.10);
        cairo_pattern_add_color_stop_rgba(wash, 1, c.r, c.g, c.b, 0);
        cairo_set_source(cr, wash);
        cairo_paint(cr);
        cairo_pattern_destroy(wash);
        // a glow behind the cover: the colour spreading out from under it
        cairo_pattern_t* glow = cairo_pattern_create_radial(ax + ART / 2.0, ay + ART / 2.0, ART * 0.35, ax + ART / 2.0, ay + ART / 2.0, ART * 0.95);
        cairo_pattern_add_color_stop_rgba(glow, 0, c.r, c.g, c.b, 0.45);
        cairo_pattern_add_color_stop_rgba(glow, 1, c.r, c.g, c.b, 0);
        cairo_set_source(cr, glow);
        cairo_paint(cr);
        cairo_pattern_destroy(glow);
        cairo_restore(cr);
        draw::rounded_rect(cr, 0.5, 0.5, w - 1, h - 1, 18); // the edge, in the art's colour
        cairo_set_source_rgba(cr, c.r, c.g, c.b, 0.35);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
    }
    cairo_save(cr);
    draw::rounded_rect(cr, ax, ay, ART, ART, 12);
    cairo_clip(cr);
    if (m_art) {
        const double k = (double)ART / cairo_image_surface_get_width(m_art);
        cairo_translate(cr, ax, ay);
        cairo_scale(cr, k, k);
        cairo_set_source_surface(cr, m_art, 0, 0);
        cairo_paint(cr);
    } else {
        draw::color(cr, theme::surface1);
        cairo_paint(cr);
    }
    cairo_restore(cr);
    if (!m_art) {
        int gw, gh;
        draw::measure(icon::music, {theme::font_big}, gw, gh);
        draw::text_vcenter(cr, ax + (ART - gw) / 2.0, ay + ART / 2.0, icon::music, {theme::font_big, theme::lavender});
    }
    const double tx = ax + ART + 14;
    const int    tw = w - (int)tx - 14;
    draw::text_vcenter(cr, tx, h / 2.0 - 20, m_media.title.empty() ? "Unknown track" : m_media.title, {theme::font_bold, theme::text, tw});
    draw::text_vcenter(cr, tx, h / 2.0, m_media.artist, {theme::font, theme::subtext, tw});
    draw::text_vcenter(cr, tx, h / 2.0 + 22, std::string(m_media.playing ? icon::pause : icon::play) + "  " + m_media.name,
                       {theme::font, m_media.playing ? theme::teal : theme::overlay0, tw});
}

// ------------------------------------------------------------------ calendar
constexpr int CW = 268, CELL_W = 34, CELL_H = 28, CH = 58 + 6 * CELL_H + 10;

DeskCalendar::DeskCalendar(Client& c, Output* o) : m_output(o) {
    LayerSurface::Config cfg;
    place(cfg, config().desk_calendar_position);
    cfg.width          = (int)std::lround(CW * scale_of("desk_calendar_position"));
    cfg.height         = (int)std::lround(CH * scale_of("desk_calendar_position"));
    cfg.ns             = "eclipse-desk-calendar";
    cfg.output         = o;
    m_surface          = std::make_unique<LayerSurface>(c, cfg);
    m_surface->on_draw = [this](cairo_t* cr, int w, int h) { // drawn at its own size, scaled to the card's (desk_scale)
        const double k = scale_of("desk_calendar_position");
        cairo_scale(cr, k, k);
        draw(cr, CW, CH); // (its own size: while its corner is dragged the surface is bigger than it)
    };
    make_draggable(*m_surface, o, "desk_calendar_position", nullptr);
    tick();
}

void DeskCalendar::tick() {
    time_t t = time(nullptr);
    tm     lt;
    localtime_r(&t, &lt);
    if (lt.tm_yday == m_day) return;
    m_day = lt.tm_yday;
    m_surface->request_redraw();
}

void DeskCalendar::draw(cairo_t* cr, int w, int h) {
    card(cr, w, h);
    time_t now = time(nullptr);
    tm     t;
    localtime_r(&now, &t);
    char title[64];
    strftime(title, sizeof title, "%B %Y", &t);
    draw::text_vcenter(cr, 18, 22, title, {theme::font_bold, theme::text});
    tm first = t;
    first.tm_mday = 1;
    mktime(&first);
    tm last = t;
    last.tm_mon += 1;
    last.tm_mday = 0;
    mktime(&last);
    const int    start = (first.tm_wday + 6) % 7; // Monday first
    const double gx    = (w - 7 * CELL_W) / 2.0;
    const char*  wd[]  = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
    for (int i = 0; i < 7; i++) {
        int tw, th;
        draw::measure(wd[i], {theme::font}, tw, th);
        draw::text_vcenter(cr, gx + i * CELL_W + (CELL_W - tw) / 2.0, 48, wd[i], {theme::font, i >= 5 ? theme::peach : theme::overlay0});
    }
    for (int d = 1; d <= last.tm_mday; d++) {
        const int    cell = start + d - 1, col = cell % 7, row = cell / 7;
        const double cx = gx + col * CELL_W, cy = 58 + row * CELL_H;
        const bool   today = d == t.tm_mday;
        const std::string s = std::to_string(d);
        int tw, th;
        draw::measure(s, {today ? theme::font_bold : theme::font}, tw, th);
        if (today) draw::fill_rounded(cr, cx + 3, cy + 2, CELL_W - 6, CELL_H - 4, 8, theme::lavender);
        draw::text_vcenter(cr, cx + (CELL_W - tw) / 2.0, cy + CELL_H / 2.0, s,
                           {today ? theme::font_bold : theme::font, today ? theme::crust : col >= 5 ? theme::peach : theme::text});
    }
}

// ------------------------------------------------------------------ analog clock
namespace {
constexpr int ANALOG = 200; // px across
}

DeskAnalog::DeskAnalog(Client& c, Output* o) : m_output(o) {
    LayerSurface::Config cfg;
    place(cfg, config().desk_analog_position);
    cfg.width          = (int)std::lround(ANALOG * scale_of("desk_analog_position"));
    cfg.height         = (int)std::lround(ANALOG * scale_of("desk_analog_position"));
    cfg.ns             = "eclipse-desk-analog";
    cfg.output         = o;
    m_surface          = std::make_unique<LayerSurface>(c, cfg);
    m_surface->on_draw = [this](cairo_t* cr, int w, int h) { // drawn at its own size, scaled to the card's (desk_scale)
        const double k = scale_of("desk_analog_position");
        cairo_scale(cr, k, k);
        draw(cr, ANALOG, ANALOG); // (its own size: while its corner is dragged the surface is bigger than it)
    };
    make_draggable(*m_surface, o, "desk_analog_position", nullptr);
    tick();
}

void DeskAnalog::tick() {
    time_t t = time(nullptr);
    tm     lt;
    localtime_r(&t, &lt);
    const int m = lt.tm_hour * 60 + lt.tm_min;
    if (m == m_minute) return;
    m_minute = m;
    m_surface->request_redraw();
}

void DeskAnalog::draw(cairo_t* cr, int w, int h) {
    const double cx = w / 2.0, cy = h / 2.0, R = std::min(w, h) / 2.0 - 8;
    // the face: a circle whose edge rises and falls twelve times
    cairo_new_path(cr);
    for (int i = 0; i <= 360; i++) {
        const double a = i * M_PI / 180, r = R - 5 + 5 * std::cos(12 * a);
        if (i == 0) cairo_move_to(cr, cx + r * std::cos(a), cy + r * std::sin(a));
        else cairo_line_to(cr, cx + r * std::cos(a), cy + r * std::sin(a));
    }
    cairo_close_path(cr);
    draw::color(cr, theme::panel());
    cairo_fill_preserve(cr);
    draw::color(cr, theme::fade(theme::surface0, 0.9));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    // the hours: dots, the quarters a little larger and in the accent
    for (int i = 0; i < 12; i++) {
        const double a = i * M_PI / 6, r = R - 24;
        cairo_arc(cr, cx + r * std::sin(a), cy - r * std::cos(a), i % 3 == 0 ? 3.5 : 2, 0, 2 * M_PI);
        draw::color(cr, i % 3 == 0 ? theme::lavender : theme::fade(theme::overlay0, 0.8));
        cairo_fill(cr);
    }
    time_t t = time(nullptr);
    tm     lt;
    localtime_r(&t, &lt);
    auto hand = [&](double turns, double len, double width, const theme::Color& col) {
        const double a = turns * 2 * M_PI;
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_width(cr, width);
        cairo_move_to(cr, cx - std::sin(a) * width, cy + std::cos(a) * width); // a little past the middle
        cairo_line_to(cr, cx + std::sin(a) * len, cy - std::cos(a) * len);
        draw::color(cr, col);
        cairo_stroke(cr);
    };
    hand((lt.tm_hour % 12 + lt.tm_min / 60.0) / 12.0, R * 0.46, 10, theme::lavender);
    hand(lt.tm_min / 60.0, R * 0.70, 6, theme::teal);
    cairo_arc(cr, cx, cy, 6, 0, 2 * M_PI);
    draw::color(cr, theme::peach);
    cairo_fill(cr);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
}

// ------------------------------------------------------------------ usage rings
namespace {
constexpr int USAGE_W = 300, USAGE_H = 128;

int disk_percent() {
    struct statvfs v{};
    if (statvfs("/", &v) != 0 || v.f_blocks == 0) return -1;
    return (int)std::lround(100.0 * (v.f_blocks - v.f_bavail) / v.f_blocks);
}
}

DeskUsage::DeskUsage(Client& c, Output* o) : m_output(o) {
    LayerSurface::Config cfg;
    place(cfg, config().desk_usage_position);
    cfg.width          = (int)std::lround(USAGE_W * scale_of("desk_usage_position"));
    cfg.height         = (int)std::lround(USAGE_H * scale_of("desk_usage_position"));
    cfg.ns             = "eclipse-desk-usage";
    cfg.output         = o;
    m_surface          = std::make_unique<LayerSurface>(c, cfg);
    m_surface->on_draw = [this](cairo_t* cr, int w, int h) { // drawn at its own size, scaled to the card's (desk_scale)
        const double k = scale_of("desk_usage_position");
        cairo_scale(cr, k, k);
        draw(cr, USAGE_W, USAGE_H); // (its own size: while its corner is dragged the surface is bigger than it)
    };
    make_draggable(*m_surface, o, "desk_usage_position", nullptr);
}

void DeskUsage::update(int cpu, double mem_used, double mem_total) {
    const int now[3] = {std::clamp(cpu, 0, 100), mem_total > 0 ? (int)std::lround(100 * mem_used / mem_total) : 0, disk_percent()};
    if (config().desk_usage_style == "graph") { // every reading moves the graph along
        for (int k = 0; k < 2; k++) {
            std::memmove(m_hist[k], m_hist[k] + 1, HISTORY - 1);
            m_hist[k][HISTORY - 1] = (uint8_t)std::clamp(now[k], 0, 100);
        }
        m_count = std::min(m_count + 1, HISTORY);
    } else if (std::equal(now, now + 3, m_pct)) {
        return;
    }
    std::copy(now, now + 3, m_pct);
    m_surface->request_redraw();
}

// desk_usage_style = graph: the processor and the memory over the last readings, two soft curves
// filled down to the floor, the newest at the right; what they are now in the line above them
void DeskUsage::draw_graph(cairo_t* cr, int w, int h) {
    card(cr, w, h);
    const theme::Color colours[2] = {theme::peach, theme::mauve};
    static const char* names[2] = {"CPU", "Memory"};
    const double px = 16, pw = w - 32, top = 42, bottom = h - 16, ph = bottom - top;
    // the heading: a dot, the name and the level, for each; the disk at the right
    double x = px;
    for (int k = 0; k < 2; k++) {
        cairo_new_path(cr);
        cairo_arc(cr, x + 4, 22, 4, 0, 2 * M_PI);
        draw::color(cr, colours[k]);
        cairo_fill(cr);
        x += 13;
        x += draw::text_vcenter(cr, x, 22, names[k], {theme::font, theme::subtext}) + 6;
        x += draw::text_vcenter(cr, x, 22, m_pct[k] < 0 ? "–" : std::to_string(m_pct[k]) + "%", {theme::font_bold, theme::text}) + 16;
    }
    if (m_pct[2] >= 0) {
        const std::string d = "Disk " + std::to_string(m_pct[2]) + "%";
        int dw, dh;
        draw::measure(d, {theme::font, theme::overlay0}, dw, dh);
        draw::text_vcenter(cr, w - px - dw, 22, d, {theme::font, theme::overlay0});
    }
    for (int g = 1; g <= 3; g++) { // faint lines at a quarter, half and three quarters
        const double y = std::round(bottom - ph * g / 4.0) + 0.5;
        cairo_move_to(cr, px, y);
        cairo_line_to(cr, px + pw, y);
    }
    draw::color(cr, theme::fade(theme::surface1, 0.55));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    if (m_count < 2) return;
    const double dx = pw / (HISTORY - 1);
    for (int k = 1; k >= 0; k--) { // memory behind, the processor in front
        auto pt = [&](int i, double& qx, double& qy) {
            qx = px + pw - (m_count - 1 - i) * dx;
            qy = bottom - ph * m_hist[k][HISTORY - m_count + i] / 100.0;
        };
        auto curve = [&] { // through every reading, each bend eased (the control points level with its ends)
            double x0, y0;
            pt(0, x0, y0);
            cairo_move_to(cr, x0, y0);
            for (int i = 1; i < m_count; i++) {
                double x1, y1;
                pt(i, x1, y1);
                const double mx = (x0 + x1) / 2;
                cairo_curve_to(cr, mx, y0, mx, y1, x1, y1);
                x0 = x1, y0 = y1;
            }
        };
        double first_x, first_y;
        pt(0, first_x, first_y);
        cairo_new_path(cr);
        curve();
        cairo_line_to(cr, px + pw, bottom);
        cairo_line_to(cr, first_x, bottom);
        cairo_close_path(cr);
        cairo_pattern_t* fill = cairo_pattern_create_linear(0, top, 0, bottom);
        const theme::Color c  = colours[k];
        cairo_pattern_add_color_stop_rgba(fill, 0, c.r, c.g, c.b, 0.38);
        cairo_pattern_add_color_stop_rgba(fill, 1, c.r, c.g, c.b, 0.02);
        cairo_set_source(cr, fill);
        cairo_fill(cr);
        cairo_pattern_destroy(fill);
        cairo_new_path(cr);
        curve();
        draw::color(cr, c);
        cairo_set_line_width(cr, 2);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_stroke(cr);
        double lx, ly; // the newest reading: a dot
        pt(m_count - 1, lx, ly);
        cairo_new_path(cr);
        cairo_arc(cr, lx, ly, 3.5, 0, 2 * M_PI);
        cairo_fill(cr);
    }
}

void DeskUsage::draw(cairo_t* cr, int w, int h) {
    if (config().desk_usage_style == "graph") return draw_graph(cr, w, h);
    card(cr, w, h);
    static const char* names[3] = {"Processor", "Memory", "Disk"};
    const theme::Color colours[3] = {theme::peach, theme::mauve, theme::teal};
    const double       r = 30, thick = 7, cy = 54;
    for (int i = 0; i < 3; i++) {
        const double cx  = w * (i + 0.5) / 3.0;
        const int    pct = std::max(0, m_pct[i]);
        cairo_new_path(cr);
        cairo_set_line_width(cr, thick);
        cairo_arc(cr, cx, cy, r, 0, 2 * M_PI); // the track
        draw::color(cr, theme::surface1);
        cairo_stroke(cr);
        if (pct > 0) { // the level, from the top, clockwise, round-ended
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            cairo_arc(cr, cx, cy, r, -M_PI / 2, -M_PI / 2 + 2 * M_PI * pct / 100.0);
            draw::color(cr, pct >= 85 ? theme::red : colours[i]);
            cairo_stroke(cr);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
        }
        const std::string v = m_pct[i] < 0 ? "–" : std::to_string(pct) + "%";
        int tw, th, nw, nh;
        draw::measure(v, {theme::font_bold}, tw, th);
        draw::text_vcenter(cr, std::round(cx - tw / 2.0), cy, v, {theme::font_bold, theme::text});
        draw::measure(names[i], {theme::font}, nw, nh);
        draw::text_vcenter(cr, std::round(cx - nw / 2.0), h - 18, names[i], {theme::font, theme::subtext});
    }
}

// ------------------------------------------------------------------ timer
namespace {
constexpr int TIMER_W = 290, TIMER_H = 200;
}

DeskTimer::DeskTimer(Client& c, Output* o, Timer& t) : m_output(o), m_timer(t) {
    LayerSurface::Config cfg;
    place(cfg, config().desk_timer_position);
    cfg.width          = (int)std::lround(TIMER_W * scale_of("desk_timer_position"));
    cfg.height         = (int)std::lround(TIMER_H * scale_of("desk_timer_position"));
    cfg.ns             = "eclipse-desk-timer";
    cfg.output         = o;
    m_surface          = std::make_unique<LayerSurface>(c, cfg); // (not click-through: it is played with)
    m_surface->on_draw = [this](cairo_t* cr, int w, int h) { // drawn at its own size, scaled to the card's (desk_scale)
        const double k = scale_of("desk_timer_position");
        cairo_scale(cr, k, k);
        draw(cr, TIMER_W, TIMER_H); // (its own size: while its corner is dragged the surface is bigger than it)
    };
    make_draggable(*m_surface, o, "desk_timer_position", [this](uint32_t button, double x, double y) {
        if (button != BTN_LEFT) return;
        static const Timer::Mode modes[3] = {Timer::Mode::Timer, Timer::Mode::Stopwatch, Timer::Mode::Pomodoro};
        for (int i = 0; i < 3; i++)
            if (m_tab[i].in(x, y) && m_timer.mode() != modes[i]) return m_timer.set_mode(modes[i]);
        if (m_play.in(x, y)) m_timer.toggle();
        else if (m_reset.in(x, y)) m_timer.reset();
    });
    m_surface->on_scroll = [this](int dir, double, double) { m_timer.add_minutes(-dir); }; // up: longer
}

void DeskTimer::draw(cairo_t* cr, int w, int h) {
    card(cr, w, h);
    // the tabs
    static const char* names[3] = {"Timer", "Stopwatch", "Pomodoro"};
    const int          cur      = m_timer.mode() == Timer::Mode::Timer ? 0 : m_timer.mode() == Timer::Mode::Stopwatch ? 1 : 2;
    const double       tw       = (w - 28 - 8) / 3.0;
    for (int i = 0; i < 3; i++) {
        m_tab[i] = {14 + i * (tw + 4), 12, tw, 26};
        if (i == cur) draw::fill_rounded(cr, m_tab[i].x, m_tab[i].y, tw, 26, 13, theme::lavender);
        int nw, nh;
        draw::measure(names[i], {i == cur ? theme::font_bold : theme::font}, nw, nh);
        draw::text_vcenter(cr, std::round(m_tab[i].x + (tw - nw) / 2), m_tab[i].y + 13, names[i],
                           {i == cur ? theme::font_bold : theme::font, i == cur ? theme::crust : theme::subtext});
    }
    // the time, large
    const int   s = m_timer.shown_seconds();
    char        t[32];
    if (s >= 3600) snprintf(t, sizeof t, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else snprintf(t, sizeof t, "%02d:%02d", s / 60, s % 60);
    draw::TextOpts big{theme::font_bold, m_timer.running() ? theme::text : theme::subtext};
    big.px = 46;
    int bw, bh;
    draw::measure(t, big, bw, bh);
    draw::text_vcenter(cr, std::round((w - bw) / 2.0), 82, t, big);
    // under it: what it is doing, and how far through (a thin line)
    std::string note;
    if (m_timer.mode() == Timer::Mode::Timer)
        note = m_timer.running() ? std::to_string(m_timer.minutes()) + " min timer" : "scroll to set · " + std::to_string(m_timer.minutes()) + " min";
    else if (m_timer.mode() == Timer::Mode::Pomodoro)
        note = (m_timer.on_break() ? "break" : "focus") + std::string(" · ") + std::to_string(m_timer.rounds()) + " done";
    else note = m_timer.running() ? "running" : "ready";
    int nw, nh;
    draw::measure(note, {theme::font}, nw, nh);
    draw::text_vcenter(cr, std::round((w - nw) / 2.0), 116, note, {theme::font, theme::overlay0});
    // the buttons: reset, and start / pause (the big one)
    const double cy = h - 38;
    auto button = [&](Box& b, double cx, double r, const char* glyph, bool filled) {
        b = {cx - r, cy - r, 2 * r, 2 * r};
        cairo_new_path(cr);
        cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
        draw::color(cr, filled ? theme::lavender : theme::fade(theme::surface1, 0.8));
        cairo_fill(cr);
        int gw, gh;
        draw::measure(glyph, {theme::font_big}, gw, gh);
        draw::text_vcenter(cr, std::round(cx - gw / 2.0), cy, glyph, {theme::font_big, filled ? theme::crust : theme::text});
    };
    button(m_reset, w / 2.0 - 40, 17, icon::restart, false);
    button(m_play, w / 2.0 + 22, 22, m_timer.running() ? icon::pause : icon::play, true);
}

// ------------------------------------------------------------------ weather
// After Serpantinum's widgets/faces/weather/WeatherFaceCompact.qml (AGPL-3.0-or-later, Copyright
// (C) 2026 Illia Miroshnichenko): 250 x 120; the icon at 0.65 of its half, the temperature 0.45.
constexpr int WW = 250, WH = 120;

DeskWeather::DeskWeather(Client& c, Output* o) : m_output(o) {
    LayerSurface::Config cfg;
    place(cfg, config().desk_weather_position);
    cfg.width          = (int)std::lround(WW * scale_of("desk_weather_position"));
    cfg.height         = (int)std::lround(WH * scale_of("desk_weather_position"));
    cfg.ns             = "eclipse-desk-weather";
    cfg.output         = o;
    cfg.paced          = true;
    m_surface          = std::make_unique<LayerSurface>(c, cfg);
    m_surface->on_draw = [this](cairo_t* cr, int w, int h) { // drawn at its own size, scaled to the card's (desk_scale)
        const double k = scale_of("desk_weather_position");
        cairo_scale(cr, k, k);
        draw(cr, WW, WH); // (its own size: while its corner is dragged the surface is bigger than it)
    };
    make_draggable(*m_surface, o, "desk_weather_position", nullptr);
}

void DeskWeather::update(const weather::Report& r) {
    if (r == m_report) return;
    m_report = r;
    m_surface->request_redraw();
}

void DeskWeather::draw(cairo_t* cr, int w, int h) {
    card(cr, w, h);
    const double half = w / 2.0, m = 12;
    if (!m_report.ok) {
        draw::TextOpts o{theme::font, theme::overlay0, w - 30};
        int tw, th;
        draw::measure("No weather yet", o, tw, th);
        draw::text_vcenter(cr, (w - tw) / 2.0, h / 2.0, "No weather yet", o);
        return;
    }
    // the icon in the left half, the accent; the temperature and the sky in the right
    draw::TextOpts io{theme::font_big, theme::lavender};
    io.px = std::min(half, (double)h) * 0.62;
    int iw, ih;
    const char* glyph = weather::icon(m_report.code, m_report.day);
    draw::measure(glyph, io, iw, ih);
    draw::text_vcenter(cr, m + (half - m - iw) / 2.0, h / 2.0, glyph, io);
    draw::TextOpts to{theme::font_bold, theme::text};
    to.px = std::min(half, (double)h) * 0.42;
    const std::string temp = std::to_string(m_report.temp) + "°";
    int tw, th;
    draw::measure(temp, to, tw, th);
    draw::TextOpts so{theme::font, theme::subtext, (int)(half - m)};
    so.px = 11;
    int sw, sh;
    const std::string sky = weather::describe(m_report.code);
    draw::measure(sky, so, sw, sh);
    const double top = (h - th - sh) / 2.0;
    draw::text(cr, half + (half - m - tw) / 2.0, top, temp, to);
    draw::text(cr, half + std::max(0.0, (half - m - sw) / 2.0), top + th, sky, so);
}

// ------------------------------------------------------------------ battery
namespace {
constexpr int BATW = 280, BATH = 112;
std::string duration(long minutes) {
    if (minutes <= 0) return "";
    if (minutes < 60) return std::to_string(minutes) + " min";
    return std::to_string(minutes / 60) + " h" + (minutes % 60 ? " " + std::to_string(minutes % 60) + " min" : "");
}
}

DeskBattery::DeskBattery(Client& c, Output* o) : m_output(o) {
    LayerSurface::Config cfg;
    place(cfg, config().desk_battery_position);
    cfg.width          = (int)std::lround(BATW * scale_of("desk_battery_position"));
    cfg.height         = (int)std::lround(BATH * scale_of("desk_battery_position"));
    cfg.ns             = "eclipse-desk-battery";
    cfg.output         = o;
    cfg.paced          = true; // (the fill's glide)
    m_surface          = std::make_unique<LayerSurface>(c, cfg);
    m_surface->on_draw = [this](cairo_t* cr, int, int) {
        const double k = scale_of("desk_battery_position");
        cairo_scale(cr, k, k);
        draw(cr, BATW, BATH);
    };
    make_draggable(*m_surface, o, "desk_battery_position", nullptr);
}

namespace {
double mono_s() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
}

void DeskBattery::update(const SysInfo::Battery& b) {
    if (b == m_bat && m_since >= 0) return;
    const double to = b.ok ? std::clamp(b.percent, 0, 100) / 100.0 : 0;
    if (m_since < 0 || to != m_to) { // glide from wherever the fill is now
        m_from  = m_since < 0 ? 0 : level_now();
        m_to    = to;
        m_since = mono_s();
    }
    m_bat = b;
    m_surface->request_redraw();
}

double DeskBattery::level_now() {
    constexpr double GLIDE = 0.9;
    const double     t = m_since < 0 ? 1 : std::clamp((mono_s() - m_since) / GLIDE, 0.0, 1.0);
    if (t < 1) m_surface->another_frame();
    const double e = 1 - std::pow(1 - t, 3); // out-cubic
    return m_from + (m_to - m_from) * e;
}

void DeskBattery::draw(cairo_t* cr, int w, int h) {
    card(cr, w, h);
    const auto&  b   = m_bat;
    const double pct = level_now();
    const theme::Color level = !b.ok ? theme::overlay0 : b.charging ? theme::green : b.percent <= 20 ? theme::red : theme::lavender;
    // the battery: a rounded body with a nub, the charge filling it from the left
    const double bx = 20, bw = 100, bh = 56, by = (h - bh) / 2.0, r = 12;
    draw::rounded_rect(cr, bx + 1.5, by + 1.5, bw - 3, bh - 3, r);
    draw::color(cr, theme::fade(theme::text, 0.55));
    cairo_set_line_width(cr, 3);
    cairo_stroke(cr);
    draw::fill_rounded(cr, bx + bw + 3, by + bh / 2 - 11, 6, 22, 3, theme::fade(theme::text, 0.55));
    const double ix = bx + 7, iy = by + 7, iw = bw - 14, ih = bh - 14;
    draw::fill_rounded(cr, ix, iy, iw, ih, r - 6, theme::fade(theme::surface1, 0.6));
    if (pct > 0) {
        cairo_save(cr);
        cairo_rectangle(cr, ix, iy, std::max(2.0 * (r - 6), iw * pct), ih);
        cairo_clip(cr);
        cairo_pattern_t* g = cairo_pattern_create_linear(0, iy, 0, iy + ih); // a little light on top
        cairo_pattern_add_color_stop_rgba(g, 0, std::min(1.0, level.r + 0.08), std::min(1.0, level.g + 0.08), std::min(1.0, level.b + 0.08), 1);
        cairo_pattern_add_color_stop_rgba(g, 1, level.r * 0.85, level.g * 0.85, level.b * 0.85, 1);
        draw::rounded_rect(cr, ix, iy, iw, ih, r - 6);
        cairo_set_source(cr, g);
        cairo_fill(cr);
        cairo_pattern_destroy(g);
        cairo_restore(cr);
    }
    if (b.ok && (b.charging || b.plugged)) { // a lightning bolt across it
        const double cx = bx + bw / 2, cy = by + bh / 2;
        cairo_new_path(cr);
        cairo_move_to(cr, cx + 4, cy - 17);
        cairo_line_to(cr, cx - 9, cy + 3);
        cairo_line_to(cr, cx - 1, cy + 3);
        cairo_line_to(cr, cx - 4, cy + 17);
        cairo_line_to(cr, cx + 9, cy - 3);
        cairo_line_to(cr, cx + 1, cy - 3);
        cairo_close_path(cr);
        draw::color(cr, theme::crust);
        cairo_set_line_width(cr, 3);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_stroke_preserve(cr);
        draw::color(cr, theme::text);
        cairo_fill(cr);
    }
    // the charge, large, and what it is doing under it
    const double tx = bx + bw + 24;
    draw::TextOpts big{theme::font_bold, theme::text};
    big.px = 34;
    const std::string v = b.ok ? std::to_string(b.percent) + "%" : "–";
    int vw, vh;
    draw::measure(v, big, vw, vh);
    const double ty = std::round(h / 2.0 - vh + 6);
    draw::text(cr, tx, ty, v, big);
    std::string what = !b.ok ? "No battery" : b.charging ? "Charging" : b.plugged ? (b.percent >= 99 ? "Full" : "Plugged in") : "On battery";
    const std::string t = b.ok ? duration(b.minutes) : "";
    draw::text(cr, tx, ty + vh + 2, what, {theme::font_bold, level});
    if (!t.empty()) draw::text(cr, tx, ty + vh + 20, t + (b.charging ? " to full" : " left"), {theme::font, theme::subtext});
}
