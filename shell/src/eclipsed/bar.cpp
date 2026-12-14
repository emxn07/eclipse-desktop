#include "bar.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <map>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <sstream>

#include "config.hpp"
#include "deskwidgets.hpp"
#include "draw.hpp"
#include "icons.hpp"
#include "logo.hpp"
#include "image.hpp"
#include "util.hpp"

namespace {
// Nerd Font glyphs (checked against JetBrainsMono Nerd Font's glyph names)
const char* ICON_CLAUDE     = "\U000F0674"; // sparkles
const char* ICON_SEARCH     = "\U000F0349"; // md-magnify
const char* ICON_WALLPAPER  = "\U000F02F9"; // md-image_multiple
const char* ICON_MUSIC      = "\U000F075A";
const char* ICON_MUSIC_OFF  = "\U000F075B";
const char* ICON_BELL       = "\U000F009C"; // outline
const char* ICON_BELL_BADGE = "\U000F116B";
const char* ICON_BELL_OFF   = "\U000F0A91";
const char* ICON_CLIPBOARD  = "\U000F014C";
const char* ICON_ETH        = "\U000F0200";
const char* ICON_OFFLINE    = "\U000F092D"; // md-wifi_strength_off
const char* ICON_WIFI[4]    = {"\U000F091F", "\U000F0922", "\U000F0925", "\U000F0928"};
const char* ICON_BT         = "\U000F00AF";
const char* ICON_BT_ON      = "\U000F00B1"; // connected
const char* ICON_BT_OFF     = "\U000F00B2";
const char* ICON_VOL_HI     = "\U000F057E";
const char* ICON_VOL_MID    = "\U000F0580";
const char* ICON_VOL_LO     = "\U000F057F";
const char* ICON_VOL_MUTE   = "\U000F075F";
const char* ICON_SUN        = "\U000F05A8";
const char* ICON_PLUG       = "\U000F06A5";
const char* ICON_BAT_CHG    = "\U000F0084";
const char* ICON_BAT_FULL   = "\U000F0079";
const char* ICON_BAT_EMPTY  = "\U000F008E";
const char* ICON_GAUGE      = "\U000F029A";
const char* ICON_MEM        = "\U000F035B";
const char* ICON_POWER      = "\U000F0425";
const char* ICON_APP        = "\U000F08C6"; // a tray app without an icon
const char* ICON_COFFEE     = "\U000F0176"; // md-coffee: staying awake
const char* ICON_KEYBOARD   = "\U000F030C"; // md-keyboard
const char* ICON_COFFEE_OFF = "\U000F06CA"; // md-coffee-outline
const char* ICON_TIMER      = "\U000F051B"; // md-timer_outline
const char* ICON_SAND       = "\U000F051F"; // md-timer_sand: a pomodoro's focus period

constexpr double PAD       = 8;   // inner padding at the bar's ends
constexpr double PILL_H    = 22;
constexpr double GAP       = 4;   // between widgets
constexpr double ISLAND_PAD = 7;  // bar_style = islands: room inside each widget's pill, at its ends
constexpr double ISLAND_GAP = 2 * ISLAND_PAD + 5; // and from one widget to the next (5 px between pills)
constexpr double WS_GAP    = 3;   // between workspace numbers
constexpr int    MEDIA_MAX = 220; // widest the song title gets
constexpr int    MIN_LABEL = 40;  // narrower than this, a flexible label is dropped
constexpr int    TRAY_ICON = 18;  // tray icons, logical px
constexpr int    VIZ_BARS  = 12, VIZ_W = 3, VIZ_GAP = 2; // the visualizer widget
// The Serpantinum-like faces (sizes from its bar, in logical px)
constexpr double WS_DOT = 16, WS_WIDE = 32, WS_DOT_GAP = 7; // bar_workspaces = pills
constexpr double HL_LEAD = 0.30, HL_TRAIL = 0.40;          // the highlight's edges, seconds
constexpr int    ART = 26, MEDIA_COL = 120, BUTTON = 26;    // bar_media = card
constexpr double FILLED_H = 24, FILLED_R = 8;              // bar_pills
constexpr int    NET_NAME_MAX = 70;                        // the network's name in its pill
// bar_pills: tints of the accent (Material You's tonal pills), readable whatever the wallpaper
#define TINT_ON   theme::fade(theme::lavender, 0.20)
#define TINT_FILL theme::fade(theme::lavender, 0.28)
#define TINT_OFF  theme::fade(theme::overlay0, 0.22)

double mono() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
double out_quint(double t) { return 1 - std::pow(1 - std::clamp(t, 0.0, 1.0), 5); }
// heavy text this many px tall (the material clock, the media card)
draw::TextOpts heavy(double px, theme::Color c, double spacing = 0) {
    draw::TextOpts o{theme::font_bold, c};
    o.px = px, o.spacing = spacing;
    return o;
}
int width_of(const std::string& s, const draw::TextOpts& o) {
    int w = 0, h = 0;
    if (!s.empty()) draw::measure(s, o, w, h);
    return w;
}
int height_of(const std::string& s, const draw::TextOpts& o) {
    int w = 0, h = 0;
    draw::measure(s.empty() ? "0" : s, o, w, h);
    return h;
}

std::string battery_icon(const SysInfo::Battery& b) {
    if (b.charging) return ICON_BAT_CHG;
    if (b.plugged) return ICON_PLUG;
    if (b.percent >= 95) return ICON_BAT_FULL;
    if (b.percent < 10) return ICON_BAT_EMPTY;
    // md-battery_10 .. md-battery_90 are consecutive code points from U+F007A
    char32_t    cp = 0xF007A + std::clamp(b.percent / 10 - 1, 0, 8);
    std::string s;
    s += (char)(0xF0 | (cp >> 18));
    s += (char)(0x80 | ((cp >> 12) & 0x3F));
    s += (char)(0x80 | ((cp >> 6) & 0x3F));
    s += (char)(0x80 | (cp & 0x3F));
    return s;
}

} // namespace

double Bar::mono_now() { return mono(); }

Bar::Bar(Client& c, Output* o, BarState& st) : m_client(c), m_output(o), m_state(st) {
    m_born = mono();
    LayerSurface::Config cfg;
    cfg.layer        = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
    const auto g     = bar_geometry();
    cfg.anchor       = (g.bottom ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    cfg.height       = g.height;
    cfg.exclusive    = g.height;
    cfg.margin_top    = g.bottom ? 0 : g.edge;
    cfg.margin_bottom = g.bottom ? g.edge : 0;
    cfg.margin_left  = g.side;
    cfg.margin_right = g.side;
    m_vertical = g.vertical;
    if (m_vertical) { // down one side, the whole height, its ends this far from the screen's corners
        cfg.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                     (g.right ? ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT : ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
        cfg.width  = g.height;
        cfg.height = 0;
        cfg.margin_top = cfg.margin_bottom = g.side;
        cfg.margin_left  = g.right ? 0 : g.edge;
        cfg.margin_right = g.right ? g.edge : 0;
    }
    m_autohide = m_tucked = g.autohide;
    if (m_autohide) { // start as the strip along the edge, reserving nothing
        cfg.height    = 1;
        cfg.exclusive = 0;
        cfg.margin_top = cfg.margin_bottom = cfg.margin_left = cfg.margin_right = 0;
    }
    cfg.ns           = "eclipse-bar";
    cfg.paced        = true; // the visualizer: never more frames than the screen shows
    cfg.output       = o;
    m_surface        = std::make_unique<LayerSurface>(c, cfg);

    m_surface->on_draw   = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
    m_surface->on_motion = [this](double x, double y) {
        if (m_vertical) x = y; // along the bar
        m_inside = true;
        if (m_tucked) { // touched the edge: out it comes
            peek();
            return;
        }
        if (m_press && !m_drag && !m_drag_widget.empty() && std::abs(x - m_press_x) > 8) { // a drag, not a click
            m_drag = true;
            if (m_state.tooltip) m_state.tooltip(m_output, 0, "");
        }
        if (m_drag) {
            m_drag_x = x;
            redraw();
            return;
        }
        const Piece* before = at(m_hover_x);
        m_hover_x           = x;
        const Piece* now    = at(x);
        if (now != before) {
            m_surface->request_redraw();
            if (m_state.tooltip) m_state.tooltip(m_output, now ? (int)(now->x + now->w / 2) : 0, now ? now->tip : "");
        }
    };
    m_surface->on_leave = [this] {
        m_inside = false;
        if (m_drag) redraw(); // dragged off the bar: nothing moves
        m_press = m_drag = false;
        if (m_state.tooltip) m_state.tooltip(m_output, 0, "");
        m_hover_x = -1;
        m_surface->request_redraw();
        if (m_autohide && !m_tucked && m_state.autohide_soon) m_state.autohide_soon();
    };
    // Visualizer frames come thirty times a second: send only that small patch, not the bar
    m_surface->damage_hint = [this](int w, int h, double& x, double& y, double& dw, double& dh) {
        const Piece* v = m_viz_only && !m_full ? viz_piece() : nullptr;
        if (!v) return false;
        if (m_vertical) x = 0, y = v->x, dw = w, dh = v->w;
        else x = v->x, y = 0, dw = v->w, dh = h;
        return true;
    };
    m_surface->on_click  = [this](uint32_t b, double x, double y) {
        if (m_vertical) x = y;
        if (m_state.tooltip) m_state.tooltip(m_output, 0, ""); // a click answers the question the tooltip was for
        if (b == BTN_LEFT) { // on letting go: a click, or the end of a drag
            const Piece* p = at(x);
            m_press = true, m_drag = false, m_press_x = x;
            m_drag_widget = p ? p->widget : "";
            return;
        }
        click(b, x);
    };
    m_surface->on_release = [this](uint32_t b, double, double) {
        if (b != BTN_LEFT || !m_press) return;
        m_press = false;
        if (m_drag) {
            m_drag = false;
            drop();
            redraw();
        } else {
            click(BTN_LEFT, m_press_x);
        }
    };
    m_surface->on_scroll = [this](int dir, double x, double y) { scroll(dir, m_vertical ? y : x); };
}

Bar::~Bar() {
    if (m_art) cairo_surface_destroy(m_art);
}

void Bar::load_art() {
    const std::string path = desk::art_file(m_state.media.ok ? m_state.media.art : "", m_art_waiting);
    if (path == m_art_path) return;
    if (m_art) cairo_surface_destroy(m_art);
    m_art      = nullptr;
    m_art_path = path;
    if (path.empty()) return;
    const int px = ART * std::max(1, m_output ? m_output->scale : 1);
    if (cairo_surface_t* img = image::load(path, px, px)) {
        m_art       = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
        cairo_t* cr = cairo_create(m_art);
        image::paint_cover(cr, img, px, px);
        cairo_destroy(cr);
        cairo_surface_destroy(img);
    }
}

// bar_autohide. Out: the bar's full size, plus the gap between it and the screen edge (drawn
// clear), so a pointer resting against the edge is still on it.
void Bar::peek() {
    if (!m_tucked) return;
    const auto g = bar_geometry();
    m_tucked     = false;
    m_surface->set_margins(0, g.side, 0, g.side);
    m_surface->set_size(0, g.edge + g.height);
    redraw();
}

void Bar::tuck() {
    if (!m_autohide || m_tucked || m_inside) return;
    m_tucked = true;
    if (m_state.tooltip) m_state.tooltip(m_output, 0, "");
    m_pieces.clear();
    m_surface->set_margins(0, 0, 0, 0);
    m_surface->set_size(0, 1);
    redraw();
}

const Bar::Piece* Bar::at(double x) const {
    for (auto& p : m_pieces)
        if (x >= p.x && x < p.x + p.w) return &p;
    return nullptr;
}

// ------------------------------------------------------------------ widgets
std::vector<Bar::Piece> Bar::build(const std::string& names) {
    std::vector<Piece> out;
    auto add = [&](Hit hit, std::string icon, theme::Color ic, std::string label = "",
                   theme::Color lc = theme::text) {
        Piece p;
        p.hit         = hit;
        p.icon        = std::move(icon);
        p.icon_color  = ic;
        p.label       = std::move(label);
        p.label_color = lc;
        out.push_back(std::move(p));
        return &out.back();
    };

    const auto&        s = m_state;
    std::istringstream in(names);
    std::string        name;
    while (in >> name) {
        struct Tag { // whichever way this widget's turn ends, its pieces carry its name
            std::vector<Piece>& v; size_t from; const std::string& n;
            ~Tag() { for (size_t k = from; k < v.size(); k++) v[k].widget = n; }
        } tag{out, out.size(), name};
        if (name == "claude") { // the app's logo, always; while the agent works, a yellow line under it
            Piece* c = add(Hit::Claude, ICON_CLAUDE, s.agent_busy ? theme::yellow : theme::peach);
            c->image  = s.agent_icon;
            c->active = s.agent_busy;
        }
        else if (name == "logo") {
            const auto& mark = logo::pick(config().bar_logo);
            add(Hit::Logo, mark.glyph, theme::hex(mark.rgb));
        }
        else if (name == "search") add(Hit::Search, ICON_SEARCH, theme::blue);
        else if (name == "control") add(Hit::Control, icon::tune, theme::lavender);
        else if (name == "wallpaper") add(Hit::Wallpaper, ICON_WALLPAPER, theme::blue);
        else if (name == "workspaces") {
            Hypr* hy = s.hypr;
            if (!hy || !hy->available()) continue;
            int active = 0;
            for (auto& m : hy->monitors)
                if (m.name == m_output->name) active = m.active_ws;
            // persistent 1..N plus anything else that exists on this monitor
            std::vector<int> ids;
            for (int i = 1; i <= config().persistent_workspaces; i++) ids.push_back(i);
            for (auto& ws : hy->workspaces)
                if ((ws.monitor == m_output->name || hy->monitors.size() <= 1) &&
                    std::find(ids.begin(), ids.end(), ws.id) == ids.end())
                    ids.push_back(ws.id);
            std::sort(ids.begin(), ids.end());
            for (int id : ids) {
                Piece p;
                p.hit   = Hit::Workspace;
                p.ws    = id;
                const std::string& style = config().bar_workspaces;
                if (style == "pills") p.face = 1;
                else if (style == "pacman") p.face = 2;
                else p.label = std::to_string(id);
                p.ws_active = id == active;
                for (auto& ws : hy->workspaces)
                    if (ws.id == id) p.ws_occupied = ws.windows > 0;
                out.push_back(p);
            }
        } else if (name == "title") {
            if (s.hypr && !s.hypr->active_title.empty()) {
                auto* p     = add(Hit::Title, "", theme::subtext, s.hypr->active_title, theme::subtext);
                p->flexible = true;
            }
        } else if (name == "clock") {
            Piece* p = add(Hit::Clock, "", theme::text, s.clock);
            p->bold  = true;
            if (config().bar_clock == "material") { // the parts, from the clock itself (clock_format says 12 or 24 hours, date or not)
                const std::string& f   = config().clock_format;
                const bool         h12 = f.find("%I") != std::string::npos || f.find("%l") != std::string::npos ||
                                 f.find("%p") != std::string::npos || f.find("%r") != std::string::npos;
                const bool date = f.find("%d") != std::string::npos || f.find("%e") != std::string::npos;
                time_t     now  = time(nullptr);
                tm         lt;
                localtime_r(&now, &lt);
                auto part = [&](const char* fmt, bool upper = false) {
                    char buf[32] = "";
                    strftime(buf, sizeof buf, fmt, &lt);
                    std::string v = buf;
                    v.erase(0, v.find_first_not_of(' '));
                    if (upper)
                        for (auto& ch : v) ch = (char)toupper((unsigned char)ch);
                    return v;
                };
                p->face  = 1;
                p->parts = {part(h12 ? "%l" : "%H"), part("%M"), h12 ? part("%p", true) : "",
                            date ? part("%e") : "", date ? part("%a", true) : "", date ? part("%b", true) : ""};
            }
        } else if (name == "media" && config().bar_media == "card") {
            Piece* p = add(Hit::Media, "", theme::text, s.media.ok ? (s.media.title.empty() ? "Unknown" : s.media.title) : "Nothing playing",
                           s.media.ok ? theme::text : theme::overlay0);
            p->face  = 1;
            p->parts = {s.media.ok ? s.media.artist : ""};
            load_art();
            if (s.media.ok)
                for (int i = 0; i < 3; i++) {
                    Piece* b = add(Hit::MediaButton, i == 0 ? icon::prev : i == 2 ? icon::next : s.media.playing ? icon::pause : icon::play,
                                   i == 1 ? theme::crust : theme::text);
                    b->sub   = i;
                }
        } else if (name == "media") {
            Piece* p;
            if (!s.media.ok) p = add(Hit::Media, ICON_MUSIC_OFF, theme::overlay0, "Nothing Playing", theme::overlay0);
            else {
                std::string t = s.media.title.empty() ? "Unknown" : s.media.title;
                if (!s.media.artist.empty()) t = s.media.artist + " - " + t;
                p = add(Hit::Media, ICON_MUSIC, s.media.playing ? theme::teal : theme::overlay0, t,
                        s.media.playing ? theme::text : theme::subtext);
            }
            p->flexible = true;
        } else if (name == "notifications") {
            Notifier* n = s.notes;
            if (!n) continue;
            if (n->dnd()) add(Hit::Notifications, ICON_BELL_OFF, theme::overlay0);
            else if (n->unread() > 0)
                add(Hit::Notifications, ICON_BELL_BADGE, theme::peach, std::to_string(n->unread()));
            else add(Hit::Notifications, ICON_BELL, theme::subtext);
        } else if (name == "clipboard") add(Hit::Clipboard, ICON_CLIPBOARD, theme::subtext);
        else if (name == "network" && config().bar_pills == "on") {
            const auto& n  = s.net;
            const char* ic = !n.up ? ICON_OFFLINE : n.wireless ? ICON_WIFI[std::clamp(n.signal / 25, 0, 3)] : ICON_ETH;
            const theme::Color on = n.up ? theme::lavender : theme::subtext;
            Piece* p = add(Hit::Net, ic, on, !n.up ? "Offline" : !n.name.empty() ? n.name : n.wireless ? std::to_string(n.signal) + "%" : "Wired", on);
            p->face  = 1;
            p->fill  = n.up ? TINT_ON : TINT_OFF;
        } else if (name == "network") {
            const auto& n = s.net;
            if (!n.up) add(Hit::Net, ICON_OFFLINE, theme::overlay0, "offline", theme::overlay0);
            else if (n.wireless)
                add(Hit::Net, ICON_WIFI[std::clamp(n.signal / 25, 0, 3)], theme::teal,
                    n.name.empty() ? std::to_string(n.signal) + "%" : n.name);
            else add(Hit::Net, ICON_ETH, theme::teal, n.name.empty() ? "wired" : n.name);
        } else if (name == "bluetooth") {
            const auto& b = s.bt;
            if (!b.ok) continue;
            if (config().bar_pills == "on") {
                Piece* p = add(Hit::Bluetooth, !b.powered ? ICON_BT_OFF : b.connected ? ICON_BT_ON : ICON_BT,
                               b.powered ? theme::lavender : theme::subtext, b.powered ? "" : "Off", theme::subtext);
                p->face  = 1;
                p->fill  = b.powered ? TINT_ON : TINT_OFF;
            } else if (!b.powered) add(Hit::Bluetooth, ICON_BT_OFF, theme::overlay0);
            else if (b.connected) add(Hit::Bluetooth, ICON_BT_ON, theme::blue);
            else add(Hit::Bluetooth, ICON_BT, theme::blue);
        } else if (name == "volume") {
            const auto& v = s.vol;
            if (!v.ok) continue;
            const char* icon = v.muted ? ICON_VOL_MUTE : v.percent > 60 ? ICON_VOL_HI : v.percent > 25 ? ICON_VOL_MID : ICON_VOL_LO;
            if (config().bar_pills == "on") {
                const theme::Color on = v.muted ? theme::subtext : theme::lavender;
                Piece* p = add(Hit::Volume, icon, on, v.muted ? "Muted" : std::to_string(v.percent) + "%", on);
                p->face  = 1;
                p->fill  = v.muted ? TINT_OFF : TINT_ON;
            } else
                add(Hit::Volume, icon, v.muted ? theme::overlay0 : theme::blue,
                    v.muted ? "muted" : std::to_string(v.percent) + "%");
        } else if (name == "brightness") {
            if (s.bright.ok) add(Hit::Brightness, ICON_SUN, theme::yellow, std::to_string(s.bright.percent) + "%");
        } else if (name == "battery") {
            const auto& b = s.bat;
            if (!b.ok) continue;
            theme::Color c = b.plugged ? theme::green : b.percent <= 15 ? theme::red : b.percent <= 30 ? theme::peach : theme::green;
            Piece* p = add(Hit::Battery, battery_icon(b), c, std::to_string(b.percent) + "%");
            if (config().bar_pills == "on") { // a pill filling up with the charge, in the accent; red only when low
                const bool low = !b.plugged && b.percent <= 15;
                p->face  = 1;
                p->fill  = low ? theme::fade(theme::red, 0.30) : TINT_FILL;
                p->level = std::clamp(b.percent / 100.0, 0.0, 1.0);
                p->icon_color  = low ? theme::red : theme::lavender;
                p->label_color = theme::text;
                p->bold  = true;
            }
        } else if (name == "cpu") add(Hit::Cpu, ICON_GAUGE, theme::peach, std::to_string(s.cpu) + "%");
        else if (name == "memory") {
            char mem[32];
            snprintf(mem, sizeof mem, "%.1fG", s.mem_used);
            add(Hit::Mem, ICON_MEM, theme::mauve, mem);
        } else if (name == "power") add(Hit::Power, ICON_POWER, theme::red);
        else if (name == "taskbar") {
            if (!s.taskbar) continue;
            for (auto& e : s.taskbar->entries(m_output->name)) {
                Piece p;
                p.hit    = Hit::Task;
                p.window = e.address;
                p.image  = e.icon;
                p.active = e.active;
                p.dim    = e.minimised;
                p.tip    = (e.title.empty() ? std::string("Window") : e.title) + (e.minimised ? "  (minimised: click to bring back)" : "");
                if (!p.image) p.icon = ICON_APP, p.icon_color = theme::subtext;
                out.push_back(p);
            }
        } else if (name == "visualizer") {
            if (!s.viz || !s.viz->running()) continue; // only while music plays
            Piece p;
            p.hit = Hit::Viz;
            out.push_back(p);
        } else if (name == "keyboard") {
            if (!s.hypr || s.hypr->layouts.empty()) continue;
            const int   i    = std::clamp(s.hypr->layout_index, 0, (int)s.hypr->layouts.size() - 1);
            std::string code = s.hypr->layouts[i];
            for (auto& ch : code) ch = (char)toupper((unsigned char)ch);
            add(Hit::Layout, ICON_KEYBOARD, theme::subtext, code);
        } else if (name == "privacy") { // only while something is recording
            std::string icons;
            auto        put = [&](const char* g) { icons += (icons.empty() ? "" : "  ") + std::string(g); };
            if (!s.privacy.mic.empty()) put(icon::mic);
            if (!s.privacy.camera.empty() || !s.camera_apps.empty()) put(icon::video);
            if (s.privacy.screen) put(icon::monitor);
            if (!icons.empty()) add(Hit::Privacy, icons, theme::red);
        } else if (name.rfind("custom.", 0) == 0) { // your own (eclipsed/custom.hpp); hidden while it says nothing
            const Custom::Shown* sh = s.custom ? s.custom->shown(name.substr(7)) : nullptr;
            if (!sh || sh->text.empty()) continue;
            auto c = config().customs.find(name.substr(7));
            Piece* p  = add(Hit::Custom, c != config().customs.end() ? c->second.icon : "", theme::lavender, sh->text);
            p->window = name.substr(7); // which one, for clicks
            p->tip    = sh->tip;
        } else if (name == "lock_keys") { // only while Caps Lock is on
            if (s.caps_lock) add(Hit::LockKeys, icon::caps_lock, theme::peach, "CAPS", theme::peach)->tip = "Caps Lock is on";
        } else if (name == "weather") {
            if (s.weather.ok) add(Hit::Weather, weather::icon(s.weather.code, s.weather.day), theme::yellow, std::to_string(s.weather.temp) + "°");
            else if (!s.weather_problem.empty()) add(Hit::Weather, weather::icon(3, true), theme::overlay0);
        } else if (name == "focus") { // the timer or pomodoro, while it runs or is paused part-way
            const Timer* tm = s.timer;
            if (!tm || !tm->active()) continue;
            const int secs = tm->shown_seconds();
            char      buf[32];
            if (secs >= 3600) snprintf(buf, sizeof buf, "%d:%02d:%02d", secs / 3600, secs / 60 % 60, secs % 60);
            else snprintf(buf, sizeof buf, "%02d:%02d", secs / 60, secs % 60);
            const bool         pomo = tm->mode() == Timer::Mode::Pomodoro, rest = pomo && tm->on_break();
            const theme::Color c    = !tm->running() ? theme::overlay0 : rest ? theme::teal : theme::peach;
            add(Hit::Focus, rest ? ICON_COFFEE : pomo ? ICON_SAND : ICON_TIMER, c, buf, tm->running() ? theme::text : theme::overlay0)->bold = true;
        } else if (name == "awake") {
            add(Hit::Awake, s.awake ? ICON_COFFEE : ICON_COFFEE_OFF, s.awake ? theme::peach : theme::subtext)->tip =
                s.awake ? "Staying awake: the screen won't lock or turn off. Click to stop" : "Click to stay awake (no locking or screen-off)";
        } else if (name == "tray") {
            if (!s.tray) continue;
            const auto& items = s.tray->items();
            for (size_t i = 0; i < items.size(); i++) {
                if (!items[i]->visible()) continue;
                Piece p;
                p.hit   = Hit::Tray;
                p.tray  = (int)i;
                p.image = items[i]->icon;
                p.tip   = items[i]->title;
                if (!p.image) p.icon = ICON_APP, p.icon_color = theme::subtext;
                out.push_back(p);
            }
        }
        else {
            static std::string warned;
            if (warned.find(" " + name + " ") == std::string::npos) {
                fprintf(stderr, "eclipse: unknown bar widget `%s`\n", name.c_str());
                warned += " " + name + " ";
            }
        }
    }
    if (config().bar_pills == "on") // one colour: the other icons in the accent too (the power button stays red, alerts keep theirs)
        for (auto& p : out)
            if (p.hit == Hit::Brightness || p.hit == Hit::Cpu || p.hit == Hit::Mem || p.hit == Hit::Weather ||
                p.hit == Hit::Control || p.hit == Hit::Clipboard || p.hit == Hit::Awake || p.hit == Hit::Layout ||
                p.hit == Hit::Custom || p.hit == Hit::Search || p.hit == Hit::Wallpaper ||
                p.hit == Hit::Focus ||
                (p.hit == Hit::Notifications && p.label.empty()))
                if (p.icon_color.r != theme::overlay0.r || p.icon_color.g != theme::overlay0.g) p.icon_color = theme::lavender;
    for (auto& p : out)
        if (p.tip.empty()) p.tip = tip_for(p);
    return out;
}

std::string Bar::tip_for(const Piece& p) const {
    const auto& s = m_state;
    auto pct      = [](int v) { return std::to_string(v) + "%"; };
    auto hm       = [](long min) { return min >= 60 ? std::to_string(min / 60) + " h " + std::to_string(min % 60) + " min" : std::to_string(min) + " min"; };
    switch (p.hit) {
        case Hit::Claude:
            return s.agent_busy ? "Claude is working on: " + s.agent_question
                                : "Ask Claude  ·  right-click: Claude Code (SUPER + A)";
        case Hit::Logo: return "Apps  ·  right-click: Settings";
        case Hit::Search: return "Search apps, windows, sums  (tap SUPER)";
        case Hit::Control: return "Control centre";
        case Hit::Wallpaper: return "Change the wallpaper";
        case Hit::Title: return s.hypr ? s.hypr->active_title : ""; // the whole of it, when the bar cuts it short
        case Hit::Workspace: {
            int n = 0;
            if (s.hypr)
                for (auto& w : s.hypr->workspaces)
                    if (w.id == p.ws) n = w.windows;
            return "Workspace " + std::to_string(p.ws) + (n ? "  ·  " + std::to_string(n) + (n == 1 ? " window" : " windows") : "  ·  empty");
        }
        case Hit::Clock: {
            char   buf[64];
            time_t t = time(nullptr);
            tm     lt;
            localtime_r(&t, &lt);
            strftime(buf, sizeof buf, "%A %d %B %Y  ·  click: calendar", &lt);
            return s.next_event.empty() ? std::string(buf) : std::string(buf) + "\nNext: " + s.next_event;
        }
        case Hit::Media:
            if (!s.media.ok) return "Nothing is playing";
            return (s.media.artist.empty() ? "" : s.media.artist + " – ") + (s.media.title.empty() ? "Unknown track" : s.media.title) +
                   "  ·  " + s.media.name + "  ·  scroll: next / previous";
        case Hit::Notifications:
            if (!s.notes) return "";
            if (s.notes->dnd()) return "Do Not Disturb is on  ·  right-click turns it off";
            if (s.notes->unread()) return std::to_string(s.notes->unread()) + " new  ·  right-click: Do Not Disturb";
            return "Notifications  ·  right-click: Do Not Disturb";
        case Hit::Clipboard: return "Clipboard history  (SUPER + V)";
        case Hit::Net:
            if (!s.net.up) return "Not connected  ·  click: Wi-Fi networks";
            if (s.net.wireless) return "Wi-Fi: " + (s.net.name.empty() ? s.net.iface : s.net.name) + "  ·  signal " + pct(s.net.signal) +
                                       "  ·  right-click: more settings";
            return "Wired: " + (s.net.name.empty() ? s.net.iface : s.net.name);
        case Hit::Bluetooth:
            if (!s.bt.powered) return "Bluetooth is off  ·  right-click turns it on";
            return std::string("Bluetooth is on") +
                   (s.bt.connected ? "  ·  " + std::to_string(s.bt.connected) + " connected" : "") + "  ·  right-click turns it off";
        case Hit::Volume:
            if (s.vol.muted) return "Muted  ·  right-click to unmute";
            return "Volume " + pct(s.vol.percent) + "  ·  scroll to change, right-click to mute";
        case Hit::Brightness: return "Screen brightness " + pct(s.bright.percent) + "  ·  scroll to change";
        case Hit::Battery: {
            const auto& b = s.bat;
            std::string t = pct(b.percent);
            if (b.charging) t += b.minutes ? "  ·  full in about " + hm(b.minutes) : "  ·  charging";
            else if (b.plugged) t += "  ·  plugged in";
            else if (b.minutes) t += "  ·  about " + hm(b.minutes) + " left";
            return t + "  ·  click: power modes";
        }
        case Hit::Cpu: return "Processor " + pct(s.cpu) + " busy  ·  click: system  ·  right-click: system monitor";
        case Hit::Mem: {
            char buf[96];
            snprintf(buf, sizeof buf, "Memory: %.1f of %.1f GB in use  ·  click: system  ·  right-click: system monitor", s.mem_used, s.mem_total);
            return buf;
        }
        case Hit::Power: return "Lock, log out, suspend, restart, shut down";
        case Hit::Privacy: {
            auto list = [](const std::vector<std::string>& v) {
                std::string t;
                for (auto& x : v) t += (t.empty() ? "" : ", ") + x;
                return t;
            };
            std::vector<std::string> cams = s.camera_apps;
            for (auto& v : s.privacy.video_apps)
                if (std::find(cams.begin(), cams.end(), v) == cams.end()) cams.push_back(v);
            std::string t;
            if (!s.privacy.mic.empty()) t += "Microphone: " + list(s.privacy.mic);
            if (!s.privacy.camera.empty() || !s.camera_apps.empty())
                t += (t.empty() ? "" : "  ·  ") + std::string("Camera") + (cams.empty() ? "" : ": " + list(cams));
            if (s.privacy.screen) t += (t.empty() ? "" : "  ·  ") + std::string("Screen shared") + (s.privacy.video_apps.empty() ? "" : " with " + list(s.privacy.video_apps));
            return t + "  ·  click: sound";
        }
        case Hit::Weather: {
            if (!s.weather.ok) return s.weather_problem;
            const auto& w = s.weather;
            std::string t = std::string(weather::describe(w.code)) + "  ·  " + std::to_string(w.temp) + w.unit;
            if (w.feels != w.temp) t += ", feels like " + std::to_string(w.feels) + "°";
            if (!w.days.empty()) t += "  ·  today " + std::to_string(w.days[0].hi) + "° / " + std::to_string(w.days[0].lo) + "°";
            return t + "  ·  " + w.place + "  ·  click: forecast";
        }
        case Hit::MediaButton: return p.sub == 0 ? "Previous" : p.sub == 2 ? "Next" : s.media.playing ? "Pause" : "Play";
        case Hit::Focus: {
            if (!s.timer) return "";
            const auto  m    = s.timer->mode();
            std::string what = m == Timer::Mode::Stopwatch ? "Stopwatch" : m == Timer::Mode::Timer ? "Timer"
                             : s.timer->on_break()        ? "Pomodoro: a break"
                                                          : "Pomodoro: focus";
            return what + (s.timer->running() ? "" : " (paused)") + "  ·  click: " + (s.timer->running() ? "pause" : "go on") + "  ·  right-click: reset";
        }
        case Hit::Layout:
            if (!s.hypr) return "";
            return "Keyboard: " + s.hypr->layout_name + (s.hypr->layouts.size() > 1 ? "  ·  click: next layout" : "");
        default: return "";
    }
}

void Bar::set_label_width(Piece& p, int lw) {
    p.label_w = lw;
    if (p.hit == Hit::Title) p.w = lw;
    else p.w = p.icon_w + (lw > 0 ? (p.icon.empty() ? 0 : 7) + lw : 0) + 20;
}

void Bar::measure(Piece& p) {
    int w = 0, h = 0;
    if (p.hit == Hit::Workspace && p.face) {
        p.w = p.face == 2 ? 18 : p.ws_active ? WS_WIDE : WS_DOT; // (Pac-Man's: an 18 wide slot each)
        return;
    }
    if (p.hit == Hit::MediaButton) {
        p.w = BUTTON;
        return;
    }
    if (p.hit == Hit::Clock && p.face) { // hour, minutes lower beside it [am/pm]  |  day  weekday over month
        const auto& v = p.parts;
        double      cw = width_of(v[0], heavy(20, theme::text, -0.8)) + 1 + width_of(v[1], heavy(16, theme::text, -0.5));
        if (!v[2].empty()) cw += 2 + width_of(v[2], heavy(9, theme::text));
        if (!v[3].empty())
            cw += 8 + 2 + 8 + width_of(v[3], heavy(15, theme::text, -0.5)) + 3 +
                  std::max(width_of(v[4], heavy(8, theme::text, 0.2)), width_of(v[5], heavy(9, theme::text, -0.2)));
        p.w = std::ceil(cw) + 20;
        return;
    }
    if (p.hit == Hit::Media && p.face) { // art, then title over artist
        const int tw = std::max(width_of(p.label, heavy(12, theme::text)), width_of(p.parts[0], heavy(10, theme::text)));
        p.label_w    = std::clamp(tw, 48, MEDIA_COL);
        p.w          = 4 + ART + 8 + p.label_w + 8;
        return;
    }
    if (p.hit == Hit::Workspace) {
        draw::measure(p.label, {p.ws_active ? theme::font_bold : theme::font}, w, h);
        p.label_w = w;
        p.w       = std::max(26, w + 14); // the same for all: the highlight slides from one to the next
        return;
    }
    if (p.hit == Hit::Tray || p.hit == Hit::Task || (p.hit == Hit::Claude && p.image)) {
        p.w = TRAY_ICON + (p.hit == Hit::Task ? 14 : 10);
        return;
    }
    if (p.hit == Hit::Viz) {
        p.w = VIZ_BARS * (VIZ_W + VIZ_GAP) - VIZ_GAP + 16;
        return;
    }
    p.icon_w = 0;
    if (!p.icon.empty()) draw::measure(p.icon, {theme::font_big}, p.icon_w, h);
    if (p.face && !p.icon.empty()) p.icon_w += 2; // a filled pill: wide glyphs (Wi-Fi) need the room
    int lw = 0;
    if (!p.label.empty()) draw::measure(p.label, {p.bold ? theme::font_bold : theme::font}, lw, h);
    if (p.hit == Hit::Media) lw = std::min(lw, MEDIA_MAX);
    if (p.hit == Hit::Net && p.face) lw = std::min(lw, NET_NAME_MAX);
    set_label_width(p, lw);
}

void Bar::paint(cairo_t* cr, const Piece& p, double cy) {
    bool hovered = m_vertical ? m_paint_hover : m_hover_x >= p.x && m_hover_x < p.x + p.w;
    if (p.hit == Hit::Viz) { // pairs of cava's bars, mirrored round the middle line
        if (!m_state.viz) return;
        const auto&  lv = m_state.viz->levels();
        const double h  = PILL_H - 4;
        for (int i = 0; i < VIZ_BARS; i++) {
            const int    a = lv.size() >= (size_t)(2 * i + 2) ? (lv[2 * i] + lv[2 * i + 1]) / 2 : 0;
            const double bh = std::max(2.0, h * a / 255.0);
            draw::fill_rounded(cr, p.x + 8 + i * (VIZ_W + VIZ_GAP), cy - bh / 2, VIZ_W, bh, 1.5, theme::fade(theme::teal, 0.9));
        }
        return;
    }

    if (p.hit == Hit::Workspace && p.face == 2) { // Pac-Man's: a pellet (every other one a power pellet), a ghost where there are windows
        if (p.ws_active) return; // (he is there)
        const double cx = p.x + p.w / 2;
        if (p.ws_occupied) {
            const double r = 9, top = cy - r, bot = cy + r * 0.95;
            cairo_new_path(cr);
            cairo_arc(cr, cx, top + r, r, M_PI, 0);
            cairo_line_to(cr, cx + r, bot);
            for (int k = 0; k < 3; k++) { // the wavy hem: three points down, two up
                const double x1 = cx + r - (2 * r) * (k + 0.5) / 3, x2 = cx + r - (2 * r) * (k + 1) / 3;
                cairo_line_to(cr, x1, bot - 3);
                cairo_line_to(cr, x2, bot);
            }
            cairo_close_path(cr);
            draw::color(cr, hovered ? theme::overlay0 : theme::fade(theme::overlay0, 0.75));
            cairo_fill(cr);
            for (double ex : {cx - 3.2, cx + 3.2}) {
                cairo_new_path(cr);
                cairo_arc(cr, ex, cy - 2, 2.3, 0, 2 * M_PI);
                draw::color(cr, theme::text);
                cairo_fill(cr);
                cairo_new_path(cr);
                cairo_arc(cr, ex + 0.8, cy - 1.6, 1.1, 0, 2 * M_PI);
                draw::color(cr, theme::crust);
                cairo_fill(cr);
            }
        } else {
            const double r = p.ws % 2 == 0 ? 6 : 4.5;
            cairo_new_path(cr);
            cairo_arc(cr, cx, cy, hovered ? r + 1 : r, 0, 2 * M_PI);
            draw::color(cr, theme::fade(theme::overlay0, 0.6));
            cairo_fill(cr);
        }
        return;
    }
    if (p.hit == Hit::Workspace && p.face) { // a dot (lighter with windows on it); the current one is the sliding highlight
        if (!p.ws_active)
            draw::fill_rounded(cr, p.x, cy - WS_DOT / 2, p.w, WS_DOT, WS_DOT / 2,
                               hovered ? theme::overlay0 : theme::fade(theme::overlay0, p.ws_occupied ? 0.75 : 0.35));
        return;
    }
    if (p.hit == Hit::MediaButton) {
        const double r = BUTTON / 2.0;
        if (p.sub == 1) draw::fill_rounded(cr, p.x, cy - r, BUTTON, BUTTON, r, hovered ? theme::fade(theme::lavender, 0.85) : theme::lavender);
        else if (hovered) draw::fill_rounded(cr, p.x, cy - r, BUTTON, BUTTON, r, theme::surface0);
        const draw::TextOpts o{theme::font_big, p.icon_color};
        draw::text_vcenter(cr, p.x + (BUTTON - width_of(p.icon, o)) / 2.0, cy, p.icon, o);
        return;
    }
    if (p.hit == Hit::Clock && p.face) {
        if (hovered) draw::fill_rounded(cr, p.x, cy - PILL_H / 2, p.w, PILL_H, 7, theme::surface0);
        const auto& v  = p.parts;
        const auto  ho = heavy(20, theme::lavender, -0.8), mo = heavy(16, theme::text, -0.5);
        const int   hw = width_of(v[0], ho), mw = width_of(v[1], mo), hh = height_of(v[0], ho), mh = height_of(v[1], mo);
        const double drop = 7, top = std::round(cy - std::max<double>(hh, drop + mh) / 2.0);
        double       x = p.x + 10;
        draw::text(cr, x, top, v[0], ho);
        draw::text(cr, x + hw + 1, top + drop, v[1], mo);
        x += hw + 1 + mw;
        if (!v[2].empty()) {
            const auto ao = heavy(9, theme::subtext);
            draw::text(cr, x + 2, top + drop + mh - height_of(v[2], ao) - 1, v[2], ao);
            x += 2 + width_of(v[2], ao);
        }
        if (v[3].empty()) return;
        x += 8;
        draw::fill_rounded(cr, x, cy - 8, 2, 16, 1, theme::fade(theme::overlay0, 0.7));
        x += 2 + 8;
        const auto dayo = heavy(15, theme::teal, -0.5);
        draw::text_vcenter(cr, x, cy, v[3], dayo);
        x += width_of(v[3], dayo) + 3;
        const auto wo = heavy(8, theme::subtext, 0.2), mono_ = heavy(9, theme::text, -0.2);
        const int  wh = height_of(v[4], wo), moh = height_of(v[5], mono_);
        const double t2 = std::round(cy - (wh + moh - 2) / 2.0);
        draw::text(cr, x, t2, v[4], wo);
        draw::text(cr, x, t2 + wh - 2, v[5], mono_);
        return;
    }
    if (p.hit == Hit::Media && p.face) { // the card: art (a note while there is none), title over artist
        if (hovered) draw::fill_rounded(cr, p.x, cy - PILL_H / 2, p.w, PILL_H, 7, theme::surface0);
        const double ax = p.x + 4, ay = std::round(cy - ART / 2.0), r = 9;
        draw::fill_rounded(cr, ax, ay, ART, ART, r, theme::surface1);
        if (m_art) {
            cairo_save(cr);
            draw::rounded_rect(cr, ax, ay, ART, ART, r);
            cairo_clip(cr);
            cairo_translate(cr, ax, ay);
            const double k = (double)ART / cairo_image_surface_get_width(m_art);
            cairo_scale(cr, k, k);
            cairo_set_source_surface(cr, m_art, 0, 0);
            cairo_paint(cr);
            cairo_restore(cr);
        } else {
            const draw::TextOpts o{theme::font, theme::subtext};
            draw::text_vcenter(cr, ax + (ART - width_of(icon::music, o)) / 2.0, cy, icon::music, o);
        }
        draw::rounded_rect(cr, ax + 0.5, ay + 0.5, ART - 1, ART - 1, r);
        draw::color(cr, m_state.media.ok && m_state.media.playing ? theme::lavender : theme::surface1);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
        auto       to = heavy(12, p.label_color), ao = heavy(10, theme::subtext);
        to.max_width = ao.max_width = p.label_w;
        const double tx = ax + ART + 8;
        if (p.parts[0].empty()) {
            draw::text_vcenter(cr, tx, cy, p.label, to);
            return;
        }
        const int    th = height_of(p.label, to), ah = height_of(p.parts[0], ao);
        const double ty = std::round(cy - (th + ah - 2) / 2.0);
        draw::text(cr, tx, ty, p.label, to);
        draw::text(cr, tx, ty + th - 2, p.parts[0], ao);
        return;
    }
    if (p.face && (p.hit == Hit::Net || p.hit == Hit::Volume || p.hit == Hit::Battery || p.hit == Hit::Bluetooth)) {
        const double y = cy - FILLED_H / 2;
        auto content = [&](theme::Color ic, theme::Color lc) {
            double x = p.x + 10;
            if (!p.icon.empty()) {
                draw::text_vcenter(cr, x, cy, p.icon, {theme::font_big, ic});
                x += p.icon_w + 7;
            }
            if (p.label_w > 0) draw::text_vcenter(cr, x, cy, p.label, {p.bold ? theme::font_bold : theme::font, lc, p.label_w});
        };
        if (p.level < 0) { // a tint of the accent while it's on, grey while off
            draw::fill_rounded(cr, p.x, y, p.w, FILLED_H, FILLED_R, p.fill);
            if (hovered) draw::fill_rounded(cr, p.x, y, p.w, FILLED_H, FILLED_R, theme::fade(theme::text, 0.08));
            content(p.icon_color, p.label_color);
            return;
        }
        // the battery: a faint pill, the tint filling it from the left as far as the charge
        draw::fill_rounded(cr, p.x, y, p.w, FILLED_H, FILLED_R, TINT_OFF);
        const double fw = std::round(p.w * p.level);
        if (fw > 0) {
            cairo_save(cr);
            cairo_rectangle(cr, p.x, y, fw, FILLED_H);
            cairo_clip(cr);
            draw::fill_rounded(cr, p.x, y, p.w, FILLED_H, FILLED_R, p.fill);
            cairo_restore(cr);
        }
        if (hovered) draw::fill_rounded(cr, p.x, y, p.w, FILLED_H, FILLED_R, theme::fade(theme::text, 0.08));
        content(p.icon_color, p.label_color);
        return;
    }
    if (p.hit == Hit::Workspace) {
        draw::TextOpts o{p.ws_active ? theme::font_bold : theme::font};
        if (p.ws_active) {
            o.color = theme::crust; // (on the highlight, which slides there: drawn before the numbers)
        } else {
            if (hovered) draw::fill_rounded(cr, p.x, cy - PILL_H / 2, p.w, PILL_H, 7, theme::surface0);
            o.color = p.ws_occupied ? theme::text : theme::overlay0;
        }
        draw::text_vcenter(cr, p.x + (p.w - p.label_w) / 2, cy, p.label, o);
        if (!p.ws_active && p.ws_occupied) // a small dot under occupied workspaces
            draw::fill_rounded(cr, p.x + p.w / 2 - 2, cy + 9, 4, 2, 1, theme::mauve);
        return;
    }

    const bool clickable = p.hit != Hit::Title;
    if (hovered && clickable) draw::fill_rounded(cr, p.x, cy - PILL_H / 2, p.w, PILL_H, 7, theme::surface0);
    if (p.hit == Hit::Task) { // the focused window: a short line under it; minimised ones: faded
        if (p.active) draw::fill_rounded(cr, p.x + p.w / 2 - 6, cy + 9, 12, 2.5, 1.25, theme::lavender);
    }
    if (p.hit == Hit::Claude && p.active) // the agent is working
        draw::fill_rounded(cr, p.x + p.w / 2 - 6, cy + 9, 12, 2.5, 1.25, theme::yellow);
    if (p.hit == Hit::Tray || p.hit == Hit::Task || (p.hit == Hit::Claude && p.image)) {
        const double alpha = p.dim ? 0.4 : 1.0;
        if (p.image) {
            const double k = (double)TRAY_ICON / cairo_image_surface_get_width(p.image);
            cairo_save(cr);
            cairo_translate(cr, std::round(p.x + (p.w - TRAY_ICON) / 2), std::round(cy - TRAY_ICON / 2.0));
            cairo_scale(cr, k, k);
            cairo_set_source_surface(cr, p.image, 0, 0);
            cairo_paint_with_alpha(cr, alpha);
            cairo_restore(cr);
        } else {
            int tw, th;
            draw::measure(p.icon, {theme::font_big}, tw, th);
            draw::text_vcenter(cr, p.x + (p.w - tw) / 2.0, cy, p.icon, {theme::font_big, theme::fade(p.icon_color, alpha)});
        }
        return;
    }
    if (p.hit == Hit::Logo && p.label_w == 0) { // the distro mark: centred by what it draws
        draw::glyph_centered(cr, p.x + p.w / 2.0, cy, p.icon, {theme::font_big, p.icon_color});
        return;
    }
    double x = p.x + (p.hit == Hit::Title ? 0 : 10);
    if (!p.icon.empty()) {
        draw::text_vcenter(cr, x, cy, p.icon, {theme::font_big, p.icon_color});
        x += p.icon_w + 7;
    }
    if (p.label_w > 0)
        draw::text_vcenter(cr, x, cy, p.label, {p.bold ? theme::font_bold : theme::font, p.label_color, p.label_w});
}

const Bar::Piece* Bar::viz_piece() const {
    for (auto& p : m_pieces)
        if (p.hit == Hit::Viz) return &p;
    return nullptr;
}

// bar_workspaces = pills: the wide pill over the current workspace. When it changes the pill
// slides there, the leading edge quicker than the trailing one, so it stretches on the way
// (Serpantinum's motion: an out-quint ease, 0.3 and 0.4 s). One frame each screen refresh
// while it moves; none after.
void Bar::pill_highlight(cairo_t* cr, double cy, const Piece* a, int style) {
    if (!a) {
        m_hl_l = -1;
        return;
    }
    // where it goes: the pill or cell itself; for Pac-Man the slot's middle (both edges together)
    const double tl = style == 2 ? a->x + a->w / 2 : a->x, tr = style == 2 ? tl : a->x + a->w, now = mono();
    if (m_hl_l < 0) { // first time: just there
        m_hl_l = m_hl_from_l = m_hl_to_l = tl;
        m_hl_r = m_hl_from_r = m_hl_to_r = tr;
        m_hl_start = now - 1;
    } else if (tl != m_hl_to_l || tr != m_hl_to_r) {
        m_hl_from_l = m_hl_l, m_hl_from_r = m_hl_r;
        m_hl_to_l = tl, m_hl_to_r = tr;
        m_hl_start = now;
        if (tl != m_hl_from_l) m_pac_left = tl < m_hl_from_l;
    }
    const bool   right = m_hl_to_l > m_hl_from_l;
    const double t     = now - m_hl_start;
    if (style == 2) { // Pac-Man: slides there (0.32 s, out-quint) chomping three times on the way
        const double x = m_hl_from_l + (m_hl_to_l - m_hl_from_l) * out_quint(t / 0.32);
        m_hl_l = m_hl_r = x;
        const double rest  = 0.18 * M_PI;
        const double mouth = t < 0.48 ? rest * std::abs(std::cos(M_PI * t / 0.16)) + 0.02 : rest;
        if (t < 0.48) m_surface->another_frame();
        const double r = 10.4, dir = m_pac_left ? M_PI : 0;
        cairo_new_path(cr);
        cairo_move_to(cr, x, cy);
        cairo_arc(cr, x, cy, r, dir + mouth, dir + 2 * M_PI - mouth);
        cairo_close_path(cr);
        draw::color(cr, theme::lavender);
        cairo_fill(cr);
        cairo_new_path(cr);
        cairo_arc(cr, x + (m_pac_left ? -1 : 1) * 1.5, cy - r * 0.5, 1.7, 0, 2 * M_PI); // his eye
        draw::color(cr, theme::crust);
        cairo_fill(cr);
        return;
    }
    // pills: the leading edge 0.3 s, the trailing 0.4 s; numbers (Serpantinum's): 0.2 and 0.35
    const double lead = style == 0 ? 0.20 : HL_LEAD, trail = style == 0 ? 0.35 : HL_TRAIL;
    m_hl_l = m_hl_from_l + (m_hl_to_l - m_hl_from_l) * out_quint(t / (right ? trail : lead));
    m_hl_r = m_hl_from_r + (m_hl_to_r - m_hl_from_r) * out_quint(t / (right ? lead : trail));
    if (t < trail) m_surface->another_frame();
    if (style == 0) draw::fill_rounded(cr, m_hl_l, cy - PILL_H / 2, m_hl_r - m_hl_l, PILL_H, 7, theme::lavender);
    else draw::fill_rounded(cr, m_hl_l, cy - WS_DOT / 2, m_hl_r - m_hl_l, WS_DOT, WS_DOT / 2, theme::lavender);
}

void Bar::redraw_visualizer() {
    if (!viz_piece()) {
        if (m_state.viz && m_state.viz->running()) redraw(); // it just started: make room for it
        return;
    }
    if (!m_full) m_viz_only = true;
    m_surface->request_redraw();
}

void Bar::draw(cairo_t* cr, int w, int h) {
    if (m_vertical) return draw_vertical(cr, w, h);
    if (m_autohide) {
        if (m_tucked) { // the strip: nothing to see (the surface starts each frame clear)
            m_full = false, m_viz_only = false;
            return;
        }
        const auto g = bar_geometry(); // out: leave the gap at the edge clear, draw the bar past it
        if (!g.bottom) cairo_translate(cr, 0, g.edge);
        h = g.height;
    }
    const double cy = h / 2.0;
    const bool islands = config().bar_style == "islands";
    if (m_viz_only && !m_full) { // a visualizer frame: only its patch (the surface clips to it)
        m_viz_only = false;
        if (const Piece* v = viz_piece()) { // the surface has already clipped to this patch (and a pixel round it)
            if (islands) draw::fill_rounded(cr, v->x - ISLAND_PAD, 2, v->w + 2 * ISLAND_PAD, h - 4, (h - 4) / 2.0, theme::bar_bg());
            else draw::fill_rounded(cr, 0, 0, w, h, bar_geometry().radius, theme::bar_bg());
            paint(cr, *v, cy);
            return;
        }
    }
    m_full = false, m_viz_only = false;

    // background: one strip, or (islands) none, each widget getting its own pill below
    const double radius = bar_geometry().radius;
    if (!islands) {
        draw::fill_rounded(cr, 0, 0, w, h, radius, theme::bar_bg());
        draw::rounded_rect(cr, 0.5, 0.5, w - 1, h - 1, radius);
        draw::color(cr, theme::fade(theme::surface0, 0.9));
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
    }

    auto& cfg    = config();
    auto  left   = build(cfg.bar_widgets("left", m_output->name));
    auto  center = build(cfg.bar_widgets("center", m_output->name));
    auto  right  = build(cfg.bar_widgets("right", m_output->name));
    for (auto* v : {&left, &center, &right})
        for (auto& p : *v) measure(p);

    // Pieces of one widget (the workspace numbers, tray icons, open windows) stay together;
    // with islands, a widget and the next are a pill's width of padding apart
    auto same_widget = [](const Piece& a, const Piece& b) {
        if (b.hit == Hit::MediaButton) return a.hit == Hit::Media || a.hit == Hit::MediaButton;
        return a.hit == b.hit && (a.hit == Hit::Workspace || a.hit == Hit::Tray || a.hit == Hit::Task);
    };
    auto gap_after = [&](const std::vector<Piece>& v, size_t i) {
        if (i + 1 < v.size() && same_widget(v[i], v[i + 1]))
            return v[i].hit == Hit::Workspace ? (v[i].face == 2 ? 8.0 : v[i].face ? WS_DOT_GAP : WS_GAP) : GAP;
        return islands ? ISLAND_GAP : GAP;
    };
    auto span = [&](const std::vector<Piece>& v) {
        double t = 0;
        for (size_t i = 0; i < v.size(); i++) t += v[i].w + (i + 1 < v.size() ? gap_after(v, i) : 0);
        return t;
    };

    // centre
    double cw = span(center);
    double cx = std::round((w - cw) / 2.0), x = cx;
    for (size_t i = 0; i < center.size(); i++) {
        center[i].x = x;
        x += center[i].w + gap_after(center, i);
    }
    const double centre_l = center.empty() ? w / 2.0 : cx - 16;
    const double centre_r = center.empty() ? w / 2.0 : cx + cw + 16;

    // right: if it would run into the centre, shrink the song title first
    double excess = PAD + span(right) - (w - centre_r);
    for (auto& p : right) {
        if (excess <= 0) break;
        if (!p.flexible || p.label_w == 0) continue;
        int lw = std::max(0, p.label_w - (int)std::ceil(excess));
        if (lw < MIN_LABEL) lw = 0;
        excess -= p.label_w - lw;
        set_label_width(p, lw);
    }
    // still too wide (a narrow screen, islands): leave out whole widgets, the least needed
    // first, until it fits. They come back as soon as there is room again.
    static const Hit drop_order[] = {Hit::Viz,   Hit::Clipboard, Hit::Awake, Hit::Mem,   Hit::Cpu,  Hit::Custom,
                                     Hit::Layout, Hit::Brightness, Hit::Weather, Hit::MediaButton, Hit::Media, Hit::Focus, Hit::Bluetooth, Hit::Notifications,
                                     Hit::Tray, Hit::Net, Hit::Volume}; // battery and power always stay
    for (Hit h : drop_order) {
        if (PAD + span(right) - (w - centre_r) <= 0) break;
        std::erase_if(right, [h](const Piece& p) { return p.hit == h; });
    }
    x = w - PAD;
    for (size_t i = right.size(); i-- > 0;) {
        x -= right[i].w;
        right[i].x = x;
        if (i > 0) x -= gap_after(right, i - 1); // (the gap before it)
    }

    // left: likewise, the widgets besides the window title (which shrinks) must end before the centre
    {
        auto fixed = [&] {
            double t = 0;
            for (size_t i = 0; i < left.size(); i++)
                if (!left[i].flexible) t += left[i].w + (i + 1 < left.size() ? gap_after(left, i) : 0);
            return t;
        };
        for (Hit h : {Hit::Task, Hit::Wallpaper, Hit::Search, Hit::Claude, Hit::Control}) {
            if (PAD + fixed() <= centre_l) break;
            std::erase_if(left, [h](const Piece& p) { return p.hit == h; });
        }
    }
    // left: the window title takes whatever room the other widgets leave before the centre
    x = PAD;
    for (size_t i = 0; i < left.size(); i++) {
        auto& p = left[i];
        if (p.flexible) {
            double rest = 0; // widgets still to come after this one
            for (size_t j = i + 1; j < left.size(); j++)
                if (!left[j].flexible) rest += left[j].w + gap_after(left, j);
            int lw = std::max(0, (int)std::min<double>(p.label_w, centre_l - x - rest - GAP));
            // a short title that fits is fine; a long one squeezed to a stub isn't worth showing
            set_label_width(p, lw == p.label_w || lw >= MIN_LABEL ? lw : 0);
        }
        p.x = x;
        if (p.w > 0) x += p.w + gap_after(left, i);
    }

    // A new bar's widgets rise into place one after another, left to right (Serpantinum's start:
    // 15 px up over 0.65 s, out-quint; fading in over 0.45 s; each 50 ms after the one before,
    // from 0.1 s). Only then: after that, no groups and no extra frames.
    std::map<const Piece*, int> order; // which widget a piece belongs to, counted left to right
    {
        int n = -1;
        for (auto* v : {&left, &center, &right})
            for (size_t i = 0; i < v->size(); i++)
                order[&(*v)[i]] = (i > 0 && same_widget((*v)[i - 1], (*v)[i])) ? n : ++n;
    }
    const double since = mono() - m_born;
    const bool   intro = since < 0.1 + 0.05 * (int)order.size() + 0.65;
    if (intro) m_surface->another_frame();
    auto rise = [&](const Piece* p, double& alpha) { // how far this widget has come: its drop now, and how faded
        const double t0 = since - 0.1 - 0.05 * order[p];
        alpha           = std::clamp(t0 / 0.45, 0.0, 1.0);
        alpha           = 1 - std::pow(1 - alpha, 3);
        return 15 * (1 - (1 - std::pow(1 - std::clamp(t0 / 0.65, 0.0, 1.0), 5)));
    };
    auto begin_rise = [&](const Piece* p) {
        if (!intro) return 1.0;
        double a;
        const double dy = rise(p, a);
        cairo_push_group(cr);
        cairo_translate(cr, 0, dy);
        return a;
    };
    auto end_rise = [&](double a) {
        if (!intro) return;
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, a);
    };

    if (islands) // a pill behind each widget, drawn first
        for (auto* v : {&left, &center, &right})
            for (size_t i = 0; i < v->size(); i++) {
                if ((*v)[i].w <= 0) continue;
                size_t j = i; // the last piece of this widget
                while (j + 1 < v->size() && same_widget((*v)[j], (*v)[j + 1])) j++;
                const double x0 = (*v)[i].x - ISLAND_PAD, x1 = (*v)[j].x + (*v)[j].w + ISLAND_PAD, ph = h - 4;
                const double a  = begin_rise(&(*v)[i]);
                draw::fill_rounded(cr, x0, 2, x1 - x0, ph, ph / 2, theme::bar_bg());
                draw::rounded_rect(cr, x0 + 0.5, 2.5, x1 - x0 - 1, ph - 1, ph / 2);
                draw::color(cr, theme::fade(theme::surface0, 0.9));
                cairo_set_line_width(cr, 1);
                cairo_stroke(cr);
                end_rise(a);
                i = j;
            }
    const Piece* active_ws = nullptr; // the current workspace's piece, for its highlight (or Pac-Man)
    for (auto* v : {&left, &center, &right})
        for (auto& p : *v)
            if (p.hit == Hit::Workspace && p.ws_active) active_ws = &p;
    const std::string& ws_style = cfg.bar_workspaces;
    const int          ws_kind  = ws_style == "pills" ? 1 : ws_style == "pacman" ? 2 : 0;
    if (ws_kind == 0) { // numbers: the highlight behind them (rising with them at the start)
        const double a = active_ws ? begin_rise(active_ws) : 1.0;
        pill_highlight(cr, cy, active_ws, 0);
        if (active_ws) end_rise(a);
    }
    m_pieces.clear();
    for (auto* v : {&left, &center, &right})
        for (auto& p : *v)
            if (p.w > 0) {
                const double a = begin_rise(&p);
                paint(cr, p, cy);
                end_rise(a);
                m_pieces.push_back(p);
            }
    if (ws_kind != 0) { // pills' highlight and Pac-Man on top of theirs (rising with them at the start)
        const double a = active_ws ? begin_rise(active_ws) : 1.0;
        pill_highlight(cr, cy, active_ws, ws_kind);
        if (active_ws) end_rise(a);
    }

    if (m_drag) { // rearranging: where it would go
        struct W { std::string name; double x0, x1; };
        auto widgets = [&](const std::vector<Piece>& v) {
            std::vector<W> out;
            for (auto& p : v) {
                if (p.w <= 0) continue;
                if (!out.empty() && out.back().name == p.widget) out.back().x1 = p.x + p.w;
                else out.push_back({p.widget, p.x, p.x + p.w});
            }
            return out;
        };
        const std::vector<W> sides[3] = {widgets(left), widgets(center), widgets(right)};
        const char*          names[3] = {"left", "center", "right"};
        const int            s = m_drag_x < w / 3.0 ? 0 : m_drag_x > 2 * w / 3.0 ? 2 : 1;
        int    index = 0;
        double mx    = s == 0 ? PAD : s == 1 ? w / 2.0 : w - PAD;
        const W* last = nullptr;
        m_drop_before.clear(), m_drop_after.clear();
        for (auto& wd : sides[s]) {
            if (wd.name == m_drag_widget) continue;
            if ((wd.x0 + wd.x1) / 2 < m_drag_x) { index++; last = &wd; mx = wd.x1 + 6; m_drop_after = wd.name; }
            else { if (!last) mx = wd.x0 - 6; else mx = (last->x1 + wd.x0) / 2; m_drop_before = wd.name; break; }
        }
        m_drop_side = names[s], m_drop_index = index;
        for (auto& v : sides) // the widget being moved, dimmed where it is
            for (auto& wd : v)
                if (wd.name == m_drag_widget) draw::fill_rounded(cr, wd.x0 - 4, 2, wd.x1 - wd.x0 + 8, h - 4, (h - 4) / 2.0, theme::fade(theme::base, 0.65));
        draw::fill_rounded(cr, mx - 1.5, 4, 3, h - 8, 1.5, theme::lavender);
        int lw, lh;
        draw::measure(m_drag_widget, {theme::font_bold}, lw, lh);
        const double gx = std::clamp(m_drag_x - (lw + 20) / 2.0, 2.0, w - lw - 22.0);
        draw::fill_rounded(cr, gx, cy - 11, lw + 20, 22, 11, theme::lavender);
        draw::text_vcenter(cr, gx + 10, cy, m_drag_widget, {theme::font_bold, theme::crust});
    }
}

// Put the dragged widget where the last frame showed: out of its side's list, into the other at
// that place. A screen with its own list for a side has that list changed, else the shared one.
void Bar::drop() {
    if (m_drag_widget.empty() || m_drop_side.empty() || m_drop_index < 0) return;
    auto& cfg = config();
    const char* sides[3] = {"left", "center", "right"};
    std::vector<std::string> lists[3];
    for (int s = 0; s < 3; s++) {
        std::istringstream in(cfg.bar_widgets(sides[s], m_output->name));
        for (std::string n; in >> n;) lists[s].push_back(n);
    }
    int from = -1;
    for (int s = 0; s < 3 && from < 0; s++)
        if (auto it = std::find(lists[s].begin(), lists[s].end(), m_drag_widget); it != lists[s].end()) {
            lists[s].erase(it);
            from = s;
        }
    if (from < 0) return;
    const int to = m_drop_side == "left" ? 0 : m_drop_side == "center" ? 1 : 2;
    // next to the shown widget it was dropped by (counting only shown ones would put it out of
    // place among widgets hidden just now: privacy, focus, Caps Lock...)
    auto& dst = lists[to];
    auto  at  = dst.end();
    if (!m_drop_before.empty()) at = std::find(dst.begin(), dst.end(), m_drop_before);
    else if (!m_drop_after.empty()) {
        at = std::find(dst.begin(), dst.end(), m_drop_after);
        if (at != dst.end()) ++at;
    } else if (to == 0) at = dst.begin(); // an empty-looking left side: at its start
    dst.insert(at, m_drag_widget);
    for (int s : {from, to}) {
        std::string joined;
        for (auto& n : lists[s]) joined += (joined.empty() ? "" : " ") + n;
        const bool own = cfg.bar_on.count(std::string(sides[s]) + "." + m_output->name);
        config_set(std::string("bar_") + sides[s] + (own ? "." + m_output->name : ""), joined); // eclipsed sees the file change
    }
}

// ------------------------------------------------------------------ the side bar
// bar_position = left / right (after Serpantinum's SideBar). The same widgets, one above another:
// bar_left at the top, bar_center in the middle, bar_right at the bottom. Each is a cell for its
// icon, a few with a short value under it (the battery's charge, the weather's temperature); the
// clock is the hours over the minutes; the workspaces a column. Pieces keep their x and w, but
// down the bar: hit testing, tooltips, panels and rearranging work as they do across it.
namespace {
size_t glyphs(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
}
constexpr double V_ICON = 30, V_VALUE = 42, V_GAP = 6; // cell heights, and between widgets
} // namespace

std::string Bar::short_value(const Piece& p) const {
    switch (p.hit) {
        case Hit::Battery: case Hit::Weather: case Hit::Volume: case Hit::Brightness: case Hit::Cpu: case Hit::Mem: case Hit::Focus:
            return glyphs(p.label) <= 4 ? p.label : "";
        default: return "";
    }
}

void Bar::measure_v(Piece& p, double W) {
    switch (p.hit) {
        case Hit::Title: p.w = 0; return; // no room for it
        case Hit::Workspace: p.w = p.face == 1 ? (p.ws_active ? WS_WIDE : WS_DOT) : p.face == 2 ? 20 : 26; return;
        case Hit::MediaButton: p.w = BUTTON; return;
        case Hit::Viz: p.w = VIZ_BARS / 2 * 5 - 2 + 10; return;
        case Hit::Tray: case Hit::Task: p.w = TRAY_ICON + 12; return;
        case Hit::Claude: if (p.image) { p.w = TRAY_ICON + 12; return; } break;
        case Hit::Clock: {
            const int hh = height_of("0", heavy(15, theme::text));
            p.w = 6 + 2 * hh - 4 + 6;
            if (p.face && !p.parts[3].empty()) p.w += 10 + height_of("0", heavy(13, theme::text)) + height_of("A", heavy(8, theme::text)) - 2;
            return;
        }
        default: break;
    }
    if (p.icon.empty() && p.hit != Hit::Media) { // a widget of only words (your own): if they are short
        p.w = !p.label.empty() && width_of(p.label, heavy(10, theme::text)) <= W - 8 ? V_ICON : 0;
        return;
    }
    p.w = short_value(p).empty() ? V_ICON : V_VALUE;
}

void Bar::paint_v(cairo_t* cr, const Piece& p, double W) {
    const bool   hovered = m_hover_x >= p.x && m_hover_x < p.x + p.w;
    const double cx = W / 2, cy = p.x + p.w / 2;
    auto hover_cell = [&] {
        if (hovered) draw::fill_rounded(cr, 4, p.x, W - 8, p.w, 8, theme::surface0);
    };
    auto centred = [&](const std::string& s, double y, const draw::TextOpts& o) { draw::text(cr, std::round(cx - width_of(s, o) / 2.0), y, s, o); };

    if (p.hit == Hit::Clock) { // the hours over the minutes; the material clock: the day under them
        hover_cell();
        const std::string& f   = config().clock_format;
        const bool         h12 = f.find("%I") != std::string::npos || f.find("%l") != std::string::npos || f.find("%p") != std::string::npos;
        time_t now = time(nullptr);
        tm     lt;
        localtime_r(&now, &lt);
        auto part = [&](const char* fmt) {
            char buf[16] = "";
            strftime(buf, sizeof buf, fmt, &lt);
            return std::string(buf);
        };
        const auto ho = heavy(15, theme::lavender, -0.5), mo = heavy(15, theme::text, -0.5);
        const int  hh = height_of("0", ho);
        double     y  = p.x + 6;
        centred(part(h12 ? "%I" : "%H"), y, ho);
        centred(part("%M"), y + hh - 4, mo);
        if (p.face && !p.parts[3].empty()) {
            y += 2 * hh - 4 + 4;
            draw::fill_rounded(cr, cx - 8, y, 16, 2, 1, theme::fade(theme::overlay0, 0.7));
            const auto dayo = heavy(13, theme::teal, -0.5), wo = heavy(8, theme::subtext, 0.2);
            centred(p.parts[3], y + 6, dayo);
            centred(p.parts[4], y + 6 + height_of("0", dayo) - 2, wo);
        }
        return;
    }
    if (p.hit == Hit::Workspace && p.face == 1) { // pills: dots down the bar, the current one long
        const double d = WS_DOT;
        if (p.ws_active) draw::fill_rounded(cr, cx - d / 2, p.x, d, p.w, d / 2, theme::lavender);
        else draw::fill_rounded(cr, cx - d / 2, p.x, d, p.w, d / 2, hovered ? theme::overlay0 : theme::fade(theme::overlay0, p.ws_occupied ? 0.75 : 0.35));
        return;
    }
    if (p.hit == Hit::Workspace && p.face == 2 && p.ws_active) { // Pac-Man, heading down the bar
        const double r = 9, mouth = 0.55 * (0.5 + 0.5 * std::sin(mono() * 9));
        cairo_new_path(cr);
        cairo_move_to(cr, cx, cy);
        cairo_arc(cr, cx, cy, r, M_PI / 2 + mouth, M_PI / 2 - mouth + 2 * M_PI);
        cairo_close_path(cr);
        draw::color(cr, theme::yellow);
        cairo_fill(cr);
        m_surface->another_frame();
        return;
    }
    if (p.hit == Hit::Viz) { // cava's bars as rows, from the middle out
        if (!m_state.viz) return;
        const auto& lv = m_state.viz->levels();
        for (int i = 0; i < VIZ_BARS / 2; i++) {
            int a = 0;
            for (int k = 0; k < 4; k++)
                if (lv.size() > (size_t)(4 * i + k)) a += lv[4 * i + k];
            const double len = std::max(2.0, (W - 14) * a / 4 / 255.0);
            draw::fill_rounded(cr, cx - len / 2, p.x + 5 + i * 5, len, 3, 1.5, theme::fade(theme::teal, 0.9));
        }
        return;
    }
    if (p.hit == Hit::Media && p.face && m_art) { // the album art
        hover_cell();
        const double ax = std::round(cx - ART / 2.0), ay = std::round(cy - ART / 2.0), r = 8;
        cairo_save(cr);
        draw::rounded_rect(cr, ax, ay, ART, ART, r);
        cairo_clip(cr);
        cairo_translate(cr, ax, ay);
        const double k = (double)ART / cairo_image_surface_get_width(m_art);
        cairo_scale(cr, k, k);
        cairo_set_source_surface(cr, m_art, 0, 0);
        cairo_paint(cr);
        cairo_restore(cr);
        return;
    }
    if (p.icon.empty() && p.hit != Hit::Media && p.hit != Hit::Workspace && p.hit != Hit::Tray && p.hit != Hit::Task) { // only words
        hover_cell();
        const auto o = heavy(10, p.label_color);
        draw::text_vcenter(cr, std::round(cx - width_of(p.label, o) / 2.0), cy, p.label, o);
        return;
    }

    // the rest: painted as across the bar, the icon alone, centred in its cell
    Piece q = p;
    const std::string value = short_value(p);
    if (q.hit != Hit::Workspace) q.label.clear();
    if (q.hit == Hit::Media && q.face) { // the card's piece has no icon of its own
        q.face = 0, q.icon = m_state.media.ok ? ICON_MUSIC : ICON_MUSIC_OFF;
        q.icon_color = m_state.media.ok && m_state.media.playing ? theme::teal : theme::overlay0;
    }
    measure(q);
    q.x = std::round(cx - q.w / 2);
    if (q.hit == Hit::Workspace && q.ws_active && !q.face) // numbers: the current one on its highlight
        draw::fill_rounded(cr, cx - 12, cy - 12, 24, 24, 8, theme::lavender);
    const double icy = value.empty() ? cy : p.x + 15;
    m_paint_hover = hovered;
    if (!value.empty() && hovered) draw::fill_rounded(cr, 4, p.x, W - 8, p.w, 8, theme::surface0);
    if (!value.empty()) m_paint_hover = false; // (the whole cell is lit, above)
    paint(cr, q, icy);
    m_paint_hover = false;
    if (!value.empty()) centred(value, p.x + 27, heavy(9, theme::subtext));
}

void Bar::draw_vertical(cairo_t* cr, int w, int h) {
    const double W = w;
    const bool islands = config().bar_style == "islands";
    const double radius = std::min<double>(bar_geometry().radius + 4, W / 2);
    auto background = [&] {
        if (islands) return;
        draw::fill_rounded(cr, 0, 0, w, h, radius, theme::bar_bg());
        draw::rounded_rect(cr, 0.5, 0.5, w - 1, h - 1, radius);
        draw::color(cr, theme::fade(theme::surface0, 0.9));
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
    };
    if (m_viz_only && !m_full) { // a visualizer frame: only its patch (the surface clips to it)
        m_viz_only = false;
        if (const Piece* v = viz_piece()) {
            if (islands) draw::fill_rounded(cr, 2, v->x - ISLAND_PAD, W - 4, v->w + 2 * ISLAND_PAD, (W - 4) / 2, theme::bar_bg());
            else draw::fill_rounded(cr, 0, 0, w, h, radius, theme::bar_bg());
            paint_v(cr, *v, W);
            return;
        }
    }
    m_full = false, m_viz_only = false;
    background();

    auto& cfg    = config();
    auto  top    = build(cfg.bar_widgets("left", m_output->name));
    auto  middle = build(cfg.bar_widgets("center", m_output->name));
    auto  bottom = build(cfg.bar_widgets("right", m_output->name));
    for (auto* v : {&top, &middle, &bottom}) {
        for (auto& p : *v) measure_v(p, W);
        std::erase_if(*v, [](const Piece& p) { return p.w <= 0; });
    }
    auto same_widget = [](const Piece& a, const Piece& b) {
        if (b.hit == Hit::MediaButton) return a.hit == Hit::Media || a.hit == Hit::MediaButton;
        return a.hit == b.hit && (a.hit == Hit::Workspace || a.hit == Hit::Tray || a.hit == Hit::Task);
    };
    auto gap_after = [&](const std::vector<Piece>& v, size_t i) {
        if (i + 1 < v.size() && same_widget(v[i], v[i + 1])) return v[i].hit == Hit::Workspace && v[i].face == 1 ? WS_DOT_GAP - 2 : 2.0;
        return islands ? ISLAND_GAP : V_GAP;
    };
    auto span = [&](const std::vector<Piece>& v) {
        double t = 0;
        for (size_t i = 0; i < v.size(); i++) t += v[i].w + (i + 1 < v.size() ? gap_after(v, i) : 0);
        return t;
    };
    // too tall for the screen: leave out whole widgets, the least needed first, as across
    static const Hit drop_order[] = {Hit::Viz, Hit::Clipboard, Hit::Awake, Hit::Mem, Hit::Cpu, Hit::Custom, Hit::Layout, Hit::Brightness,
                                     Hit::Weather, Hit::MediaButton, Hit::Media, Hit::Focus, Hit::Task, Hit::Wallpaper, Hit::Search,
                                     Hit::Claude, Hit::Bluetooth, Hit::Notifications, Hit::Tray, Hit::Net, Hit::Volume};
    auto total = [&] { return 2 * PAD + span(top) + span(middle) + span(bottom) + 2 * 16; };
    for (Hit hh : drop_order) {
        if (total() <= h) break;
        for (auto* v : {&bottom, &top, &middle}) std::erase_if(*v, [hh](const Piece& p) { return p.hit == hh; });
    }
    double y = PAD;
    for (size_t i = 0; i < top.size(); i++) top[i].x = y, y += top[i].w + gap_after(top, i);
    const double top_end = y + 16;
    y = h - PAD;
    for (size_t i = bottom.size(); i-- > 0;) {
        y -= bottom[i].w;
        bottom[i].x = y;
        if (i > 0) y -= gap_after(bottom, i - 1); // (the gap before it)
    }
    const double bottom_start = bottom.empty() ? h - PAD : bottom.front().x;
    // the middle: centred, unless the top or the bottom is long enough to push it along
    y = std::max(top_end, std::min(std::round((h - span(middle)) / 2.0), bottom_start - 16 - span(middle)));
    for (size_t i = 0; i < middle.size(); i++) middle[i].x = y, y += middle[i].w + gap_after(middle, i);

    // the start: each widget slides in from the screen's edge and fades in, one after another
    std::map<const Piece*, int> order;
    {
        int n = -1;
        for (auto* v : {&top, &middle, &bottom})
            for (size_t i = 0; i < v->size(); i++) order[&(*v)[i]] = (i > 0 && same_widget((*v)[i - 1], (*v)[i])) ? n : ++n;
    }
    const double since = mono() - m_born;
    const bool   intro = since < 0.1 + 0.05 * (int)order.size() + 0.65;
    if (intro) m_surface->another_frame();
    const double out = bar_geometry().right ? 1 : -1; // towards the screen's edge
    auto begin_rise = [&](const Piece* p) {
        if (!intro) return 1.0;
        const double t0 = since - 0.1 - 0.05 * order[p];
        const double a  = 1 - std::pow(1 - std::clamp(t0 / 0.45, 0.0, 1.0), 3);
        cairo_push_group(cr);
        cairo_translate(cr, out * 15 * (1 - out_quint(t0 / 0.65)), 0);
        return a;
    };
    auto end_rise = [&](double a) {
        if (!intro) return;
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, a);
    };

    if (islands)
        for (auto* v : {&top, &middle, &bottom})
            for (size_t i = 0; i < v->size(); i++) {
                size_t j = i;
                while (j + 1 < v->size() && same_widget((*v)[j], (*v)[j + 1])) j++;
                const double y0 = (*v)[i].x - ISLAND_PAD, y1 = (*v)[j].x + (*v)[j].w + ISLAND_PAD, pw = W - 4;
                const double a  = begin_rise(&(*v)[i]);
                draw::fill_rounded(cr, 2, y0, pw, y1 - y0, pw / 2, theme::bar_bg());
                draw::rounded_rect(cr, 2.5, y0 + 0.5, pw - 1, y1 - y0 - 1, pw / 2);
                draw::color(cr, theme::fade(theme::surface0, 0.9));
                cairo_set_line_width(cr, 1);
                cairo_stroke(cr);
                end_rise(a);
                i = j;
            }
    m_pieces.clear();
    for (auto* v : {&top, &middle, &bottom})
        for (auto& p : *v) {
            const double a = begin_rise(&p);
            paint_v(cr, p, W);
            end_rise(a);
            m_pieces.push_back(p);
        }

    if (m_drag) { // rearranging: where it would go (the top, middle or bottom third)
        struct Wd { std::string name; double y0, y1; };
        auto widgets = [&](const std::vector<Piece>& v) {
            std::vector<Wd> o;
            for (auto& p : v) {
                if (!o.empty() && o.back().name == p.widget) o.back().y1 = p.x + p.w;
                else o.push_back({p.widget, p.x, p.x + p.w});
            }
            return o;
        };
        const std::vector<Wd> sides[3] = {widgets(top), widgets(middle), widgets(bottom)};
        const char*           names[3] = {"left", "center", "right"};
        const int             s = m_drag_x < h / 3.0 ? 0 : m_drag_x > 2 * h / 3.0 ? 2 : 1;
        int       index = 0;
        double    my    = s == 0 ? PAD : s == 1 ? h / 2.0 : h - PAD;
        const Wd* last  = nullptr;
        m_drop_before.clear(), m_drop_after.clear();
        for (auto& wd : sides[s]) {
            if (wd.name == m_drag_widget) continue;
            if ((wd.y0 + wd.y1) / 2 < m_drag_x) { index++; last = &wd; my = wd.y1 + 3; m_drop_after = wd.name; }
            else { my = last ? (last->y1 + wd.y0) / 2 : wd.y0 - 3; m_drop_before = wd.name; break; }
        }
        m_drop_side = names[s], m_drop_index = index;
        for (auto& v : sides)
            for (auto& wd : v)
                if (wd.name == m_drag_widget) draw::fill_rounded(cr, 2, wd.y0 - 3, W - 4, wd.y1 - wd.y0 + 6, 8, theme::fade(theme::base, 0.65));
        draw::fill_rounded(cr, 4, my - 1.5, W - 8, 3, 1.5, theme::lavender);
    }
}

// ------------------------------------------------------------------ input
// Open one of eclipse-launch's panels, dropped down under this widget.
void Bar::open_panel(const char* panel, const Piece& p, const std::vector<std::string>& more) {
    int x = bar_geometry().side + (int)(p.x + p.w / 2); // the bar sits this far in from the screen edge
    std::vector<std::string> args{panel, "--at", std::to_string(x), "--output", m_output->name};
    args.insert(args.end(), more.begin(), more.end());
    if (m_state.launch) m_state.launch(args);
}

// Left click opens a panel for almost everything (like Noctalia); right and middle
// click are shortcuts for the most common action.
void Bar::click(uint32_t button, double x) {
    const Piece* p = at(x);
    if (!p) return;
    auto& cfg  = config();
    auto& s    = m_state;
    bool  left = button == BTN_LEFT;
    switch (p->hit) {
        case Hit::Claude: // the Claude panel (the agent's answers); right-click: Claude Code in a terminal
            if (button == BTN_RIGHT || !s.launch) open_claude();
            else s.launch({"--agent"});
            break;
        case Hit::Logo: open_panel(button == BTN_RIGHT ? "--settings" : "--apps", *p); break;
        case Hit::Control: open_panel("--control", *p); break;
        case Hit::Search:
            if (s.launch) s.launch({});
            break;
        case Hit::Wallpaper: open_panel("--wallpaper", *p); break;
        case Hit::Workspace:
            if (s.hypr) s.hypr->focus_workspace(p->ws);
            break;
        case Hit::Clock: // dashboard = on: the dashboard, right-click the calendar (with its events)
            open_panel(cfg.dashboard == "on" && button != BTN_RIGHT ? "--dashboard" : "--calendar", *p);
            break;
        case Hit::MediaButton:
            if (!s.status || !s.media.ok) break;
            s.status->media_command(s.media.player, p->sub == 0 ? "Previous" : p->sub == 2 ? "Next" : "PlayPause");
            s.media = s.status->media();
            redraw();
            break;
        case Hit::Focus:
            if (!s.timer) break;
            if (button == BTN_RIGHT) s.timer->reset();
            else if (left) s.timer->toggle();
            redraw();
            break;
        case Hit::Media:
            if (left || !s.status || !s.media.ok) { open_panel("--media", *p); break; }
            s.status->media_command(s.media.player, button == BTN_RIGHT ? "Next" : "Previous");
            s.media = s.status->media();
            m_surface->request_redraw();
            break;
        case Hit::Notifications:
            if (!s.notes) break;
            if (button == BTN_RIGHT) s.notes->set_dnd(!s.notes->dnd());
            else if (button == BTN_MIDDLE) s.notes->clear_history();
            else {
                s.notes->mark_read();
                open_panel("--notifications", *p);
            }
            break;
        case Hit::Clipboard: open_panel("--clipboard", *p); break;
        case Hit::Net:
            if (left) open_panel("--wifi", *p);
            else util::spawn(cfg.network);
            break;
        case Hit::Bluetooth:
            if (button == BTN_RIGHT && s.status) {
                s.status->bluetooth_toggle(); // BlueZ announces the change; the bar and the popup follow that
            } else {
                open_panel("--bluetooth", *p);
            }
            break;
        case Hit::Volume:
            if (left) open_panel("--audio", *p);
            else if (s.audio) s.audio->toggle_mute(Audio::Kind::Output); // right click: mute (the bar redraws on the change)
            break;
        case Hit::Brightness: open_panel("--brightness", *p); break;
        case Hit::Battery: open_panel("--battery", *p); break;
        case Hit::Cpu:
        case Hit::Mem: // the system panel; right-click: the full system monitor
            if (left) open_panel("--system", *p);
            else util::spawn(cfg.system_mon);
            break;
        case Hit::Power: open_panel("--power", *p); break;
        case Hit::Task:
            if (!s.taskbar) break;
            if (button == BTN_RIGHT) s.taskbar->toggle_minimise(p->window);
            else if (button == BTN_MIDDLE) s.taskbar->close(p->window);
            else s.taskbar->click(p->window);
            break;
        case Hit::Awake:
            if (s.toggle_awake) s.toggle_awake();
            break;
        case Hit::Privacy: open_panel("--audio", *p); break;
        case Hit::Custom:
            if (s.custom) s.custom->click(p->window, button == BTN_RIGHT);
            break;
        case Hit::Weather: open_panel("--weather", *p); break;
        case Hit::Layout:
            if (s.hypr) s.hypr->next_layout();
            break;
        case Hit::Tray: {
            if (!s.tray || p->tray < 0 || p->tray >= (int)s.tray->items().size()) break;
            const Tray::Item& it = *s.tray->items()[p->tray];
            const auto g = bar_geometry();
            int        sx = g.side + (int)(p->x + p->w / 2), sy = g.outer();
            if (m_vertical) sy = sx, sx = g.outer(); // (beside a side bar; on the right the app is told the left)
            auto menu = [&] { // the app's own menu, shown as one of our panels; or let the app try
                if (!it.menu.empty()) open_panel("--tray-menu", *p, {"--service", it.service, "--menu", it.menu});
                else s.tray->context_menu(it, sx, sy);
            };
            if (button == BTN_MIDDLE) s.tray->secondary(it, sx, sy);
            else if (button == BTN_RIGHT || (it.menu_only && !it.menu.empty())) menu();
            else s.tray->activate(it, sx, sy);
            break;
        }
        default: break;
    }
}

void Bar::scroll(int dir, double x) {
    const Piece* p = at(x);
    if (!p) return;
    auto& s = m_state;
    if (p->hit == Hit::Volume && s.audio) {
        const int step = std::max(1, config().volume_step);
        s.audio->change_volume(Audio::Kind::Output, dir > 0 ? -step : step); // applied at once; the bar redraws on the change
        if (!s.vol.muted) play_volume_sound();
    } else if (p->hit == Hit::Brightness && s.status) {
        backlight::set(s.status->system_bus(), std::max(1, backlight::read().percent + (dir > 0 ? -5 : 5)));
        s.bright = backlight::read();
        m_surface->request_redraw();
    } else if (p->hit == Hit::Media && s.status && s.media.ok) {
        s.status->media_command(s.media.player, dir > 0 ? "Next" : "Previous");
        s.media = s.status->media();
        m_surface->request_redraw();
    } else if (p->hit == Hit::Tray && s.tray && p->tray >= 0 && p->tray < (int)s.tray->items().size()) {
        s.tray->scroll(*s.tray->items()[p->tray], dir > 0 ? -1 : 1);
    } else if (p->hit == Hit::Workspace && s.hypr) {
        s.hypr->request(std::string("dispatch hl.dsp.focus({ workspace = \"") + (dir > 0 ? "e+1" : "e-1") + "\" })");
    }
}
