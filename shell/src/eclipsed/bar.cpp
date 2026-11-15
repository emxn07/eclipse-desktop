#include "bar.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "config.hpp"
#include "draw.hpp"
#include "util.hpp"

namespace {
// Nerd Font glyphs (checked against JetBrainsMono Nerd Font's glyph names)
const char* ICON_CLAUDE     = "\U000F0674"; // sparkles
const char* ICON_ARCH       = "";     // linux-archlinux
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

constexpr double PAD       = 8;   // inner padding at the bar's ends
constexpr double PILL_H    = 22;
constexpr double GAP       = 4;   // between widgets
constexpr double WS_GAP    = 3;   // between workspace numbers
constexpr int    MEDIA_MAX = 220; // widest the song title gets
constexpr int    MIN_LABEL = 40;  // narrower than this, a flexible label is dropped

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

Bar::Bar(Client& c, Output* o, BarState& st) : m_client(c), m_output(o), m_state(st) {
    LayerSurface::Config cfg;
    cfg.layer        = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
    cfg.anchor       = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    cfg.height       = HEIGHT;
    cfg.exclusive    = HEIGHT;
    cfg.margin_top   = 8;
    cfg.margin_left  = 12;
    cfg.margin_right = 12;
    cfg.ns           = "eclipse-bar";
    cfg.output       = o;
    m_surface        = std::make_unique<LayerSurface>(c, cfg);

    m_surface->on_draw   = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
    m_surface->on_motion = [this](double x, double) {
        const Piece* before = at(m_hover_x);
        m_hover_x           = x;
        if (at(x) != before) m_surface->request_redraw();
    };
    m_surface->on_leave = [this] {
        m_hover_x = -1;
        m_surface->request_redraw();
    };
    m_surface->on_click  = [this](uint32_t b, double x, double) { click(b, x); };
    m_surface->on_scroll = [this](int dir, double x, double) { scroll(dir, x); };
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
        if (name == "claude") add(Hit::Claude, ICON_CLAUDE, theme::peach);
        else if (name == "logo") add(Hit::Logo, ICON_ARCH, theme::hex(0x1793d1));
        else if (name == "search") add(Hit::Search, ICON_SEARCH, theme::blue);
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
                p.label = std::to_string(id);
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
            add(Hit::Clock, "", theme::text, s.clock)->bold = true;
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
        else if (name == "network") {
            const auto& n = s.net;
            if (!n.up) add(Hit::Net, ICON_OFFLINE, theme::overlay0, "offline", theme::overlay0);
            else if (n.wireless)
                add(Hit::Net, ICON_WIFI[std::clamp(n.signal / 25, 0, 3)], theme::teal,
                    n.name.empty() ? std::to_string(n.signal) + "%" : n.name);
            else add(Hit::Net, ICON_ETH, theme::teal, n.name.empty() ? "wired" : n.name);
        } else if (name == "bluetooth") {
            const auto& b = s.bt;
            if (!b.ok) continue;
            if (!b.powered) add(Hit::Bluetooth, ICON_BT_OFF, theme::overlay0);
            else if (b.connected) add(Hit::Bluetooth, ICON_BT_ON, theme::blue);
            else add(Hit::Bluetooth, ICON_BT, theme::blue);
        } else if (name == "volume") {
            const auto& v = s.vol;
            if (!v.ok) continue;
            const char* icon = v.muted ? ICON_VOL_MUTE : v.percent > 60 ? ICON_VOL_HI : v.percent > 25 ? ICON_VOL_MID : ICON_VOL_LO;
            add(Hit::Volume, icon, v.muted ? theme::overlay0 : theme::blue,
                v.muted ? "muted" : std::to_string(v.percent) + "%");
        } else if (name == "brightness") {
            if (s.bright.ok) add(Hit::Brightness, ICON_SUN, theme::yellow, std::to_string(s.bright.percent) + "%");
        } else if (name == "battery") {
            const auto& b = s.bat;
            if (!b.ok) continue;
            theme::Color c = b.plugged ? theme::green : b.percent <= 15 ? theme::red : b.percent <= 30 ? theme::peach : theme::green;
            add(Hit::Battery, battery_icon(b), c, std::to_string(b.percent) + "%");
        } else if (name == "cpu") add(Hit::Cpu, ICON_GAUGE, theme::peach, std::to_string(s.cpu) + "%");
        else if (name == "memory") {
            char mem[32];
            snprintf(mem, sizeof mem, "%.1fG", s.mem_used);
            add(Hit::Mem, ICON_MEM, theme::mauve, mem);
        } else if (name == "power") add(Hit::Power, ICON_POWER, theme::red);
        else {
            static std::string warned;
            if (warned.find(" " + name + " ") == std::string::npos) {
                fprintf(stderr, "eclipse: unknown bar widget `%s`\n", name.c_str());
                warned += " " + name + " ";
            }
        }
    }
    return out;
}

void Bar::set_label_width(Piece& p, int lw) {
    p.label_w = lw;
    if (p.hit == Hit::Title) p.w = lw;
    else p.w = p.icon_w + (lw > 0 ? (p.icon.empty() ? 0 : 7) + lw : 0) + 20;
}

void Bar::measure(Piece& p) {
    int w = 0, h = 0;
    if (p.hit == Hit::Workspace) {
        draw::measure(p.label, {p.ws_active ? theme::font_bold : theme::font}, w, h);
        p.label_w = w;
        p.w       = p.ws_active ? std::max(34, w + 22) : std::max(24, w + 14);
        return;
    }
    p.icon_w = 0;
    if (!p.icon.empty()) draw::measure(p.icon, {theme::font_big}, p.icon_w, h);
    int lw = 0;
    if (!p.label.empty()) draw::measure(p.label, {p.bold ? theme::font_bold : theme::font}, lw, h);
    if (p.hit == Hit::Media) lw = std::min(lw, MEDIA_MAX);
    set_label_width(p, lw);
}

void Bar::paint(cairo_t* cr, const Piece& p, double cy) {
    bool hovered = m_hover_x >= p.x && m_hover_x < p.x + p.w;

    if (p.hit == Hit::Workspace) {
        draw::TextOpts o{p.ws_active ? theme::font_bold : theme::font};
        if (p.ws_active) {
            draw::fill_rounded(cr, p.x, cy - PILL_H / 2, p.w, PILL_H, 7, theme::lavender);
            o.color = theme::crust;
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
    double x = p.x + (p.hit == Hit::Title ? 0 : 10);
    if (!p.icon.empty()) {
        draw::text_vcenter(cr, x, cy, p.icon, {theme::font_big, p.icon_color});
        x += p.icon_w + 7;
    }
    if (p.label_w > 0)
        draw::text_vcenter(cr, x, cy, p.label, {p.bold ? theme::font_bold : theme::font, p.label_color, p.label_w});
}

void Bar::draw(cairo_t* cr, int w, int h) {
    const double cy = h / 2.0;

    // background
    draw::fill_rounded(cr, 0, 0, w, h, 10, theme::hex(0x1e1e2e, 0.92));
    draw::rounded_rect(cr, 0.5, 0.5, w - 1, h - 1, 10);
    draw::color(cr, theme::hex(0x313244, 0.9));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);

    auto& cfg    = config();
    auto  left   = build(cfg.bar_left);
    auto  center = build(cfg.bar_center);
    auto  right  = build(cfg.bar_right);
    for (auto* v : {&left, &center, &right})
        for (auto& p : *v) measure(p);

    auto gap_after = [](const std::vector<Piece>& v, size_t i) {
        return i + 1 < v.size() && v[i].hit == Hit::Workspace && v[i + 1].hit == Hit::Workspace ? WS_GAP : GAP;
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
    x = w - PAD;
    for (size_t i = right.size(); i-- > 0;) {
        x -= right[i].w;
        right[i].x = x;
        x -= gap_after(right, i);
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

    m_pieces.clear();
    for (auto* v : {&left, &center, &right})
        for (auto& p : *v)
            if (p.w > 0) {
                paint(cr, p, cy);
                m_pieces.push_back(p);
            }
}

// ------------------------------------------------------------------ input
// Open one of eclipse-launch's panels, dropped down under this widget.
void Bar::open_panel(const char* panel, const Piece& p) {
    int x = 12 + (int)(p.x + p.w / 2); // the bar sits 12 px in from the screen edge
    util::spawn(config().launcher + " " + panel + " --at " + std::to_string(x) + " --output '" + m_output->name + "'");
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
        case Hit::Claude: util::spawn(cfg.claude); break;
        case Hit::Logo: open_panel(button == BTN_RIGHT ? "--settings" : "--apps", *p); break;
        case Hit::Search: util::spawn(cfg.launcher); break;
        case Hit::Wallpaper: open_panel("--wallpaper", *p); break;
        case Hit::Workspace:
            if (s.hypr) s.hypr->focus_workspace(p->ws);
            break;
        case Hit::Clock: open_panel("--calendar", *p); break;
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
                s.status->bluetooth_toggle();
                s.bt = s.status->bluetooth();
                m_surface->request_redraw();
            } else {
                open_panel("--bluetooth", *p);
            }
            break;
        case Hit::Volume:
            if (left) open_panel("--audio", *p);
            else if (s.sys) { // right click: mute
                s.sys->toggle_mute();
                s.vol = s.sys->volume();
                m_surface->request_redraw();
            }
            break;
        case Hit::Brightness: open_panel("--brightness", *p); break;
        case Hit::Battery: open_panel("--battery", *p); break;
        case Hit::Cpu:
        case Hit::Mem: util::spawn(cfg.system_mon); break;
        case Hit::Power: open_panel("--power", *p); break;
        default: break;
    }
}

void Bar::scroll(int dir, double x) {
    const Piece* p = at(x);
    if (!p) return;
    auto& s = m_state;
    if (p->hit == Hit::Volume && s.sys) {
        s.sys->change_volume(dir > 0 ? -5 : 5);
        s.vol = s.sys->volume();
        if (!s.vol.muted) play_volume_sound();
        m_surface->request_redraw();
    } else if (p->hit == Hit::Brightness && s.sys) {
        s.sys->change_brightness(dir > 0 ? -5 : 5);
        s.bright = s.sys->brightness();
        m_surface->request_redraw();
    } else if (p->hit == Hit::Media && s.status && s.media.ok) {
        s.status->media_command(s.media.player, dir > 0 ? "Next" : "Previous");
        s.media = s.status->media();
        m_surface->request_redraw();
    } else if (p->hit == Hit::Workspace && s.hypr) {
        s.hypr->request(std::string("dispatch hl.dsp.focus({ workspace = \"") + (dir > 0 ? "e+1" : "e-1") + "\" })");
    }
}
