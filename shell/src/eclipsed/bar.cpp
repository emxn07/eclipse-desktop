#include "bar.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "config.hpp"
#include "draw.hpp"
#include "util.hpp"

namespace {
// Nerd Font glyphs
const char* ICON_CLAUDE   = "\U000F0674"; // sparkles
const char* ICON_CPU      = "";
const char* ICON_MEM      = "\U000F035B";
const char* ICON_ETH      = "\U000F0200";
const char* ICON_OFFLINE  = "\U000F0318";
const char* ICON_WIFI[4]  = {"\U000F091F", "\U000F0922", "\U000F0925", "\U000F0928"};
const char* ICON_VOL_HI   = "\U000F057E";
const char* ICON_VOL_MID  = "\U000F0580";
const char* ICON_VOL_LO   = "\U000F057F";
const char* ICON_VOL_MUTE = "\U000F075F";
const char* ICON_POWER    = "\U000F0425";

constexpr double PAD      = 8;   // inner padding at the bar's ends
constexpr double PILL_H   = 22;
constexpr double MOD_GAP  = 4;   // between right-hand modules
} // namespace

Bar::Bar(Client& c, Output* o, BarState& st, SysInfo& sys) : m_client(c), m_output(o), m_state(st), m_sys(sys) {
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
        const Region* before = at(m_hover_x);
        m_hover_x            = x;
        if (at(x) != before) m_surface->request_redraw();
    };
    m_surface->on_leave = [this] {
        m_hover_x = -1;
        m_surface->request_redraw();
    };
    m_surface->on_click  = [this](uint32_t b, double x, double) { click(b, x); };
    m_surface->on_scroll = [this](int dir, double x, double) { scroll(dir, x); };
}

const Bar::Region* Bar::at(double x) const {
    for (auto& r : m_regions)
        if (x >= r.x0 && x < r.x1) return &r;
    return nullptr;
}

// Draws one right-aligned module ending at right_x; returns its width.
int Bar::module(cairo_t* cr, double right_x, double cy, Hit hit, const std::string& icon, const std::string& label,
                const theme::Color& icon_color) {
    int iw, ih, lw = 0, lh;
    draw::TextOpts io{theme::font_big, icon_color};
    draw::TextOpts lo{theme::font, theme::text};
    draw::measure(icon, io, iw, ih);
    if (!label.empty()) draw::measure(label, lo, lw, lh);
    const double inner = iw + (label.empty() ? 0 : 7 + lw);
    const double w     = inner + 20;
    const double x     = right_x - w;

    bool hovered = m_hover_x >= x && m_hover_x < right_x;
    if (hovered) draw::fill_rounded(cr, x, cy - PILL_H / 2, w, PILL_H, 7, theme::surface0);

    draw::text_vcenter(cr, x + 10, cy, icon, io);
    if (!label.empty()) draw::text_vcenter(cr, x + 10 + iw + 7, cy, label, lo);
    m_regions.push_back({hit, x, right_x});
    return (int)w;
}

void Bar::draw(cairo_t* cr, int w, int h) {
    m_regions.clear();
    const double cy = h / 2.0;

    // background
    draw::fill_rounded(cr, 0, 0, w, h, 10, theme::hex(0x1e1e2e, 0.92));
    draw::rounded_rect(cr, 0.5, 0.5, w - 1, h - 1, 10);
    draw::color(cr, theme::hex(0x313244, 0.9));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);

    // ---- left: Claude, workspaces, window title
    double x = PAD;
    {
        int  iw, ih;
        draw::TextOpts o{theme::font_big, theme::peach};
        draw::measure(ICON_CLAUDE, o, iw, ih);
        double bw      = iw + 16;
        bool   hovered = m_hover_x >= x && m_hover_x < x + bw;
        if (hovered) draw::fill_rounded(cr, x, cy - PILL_H / 2, bw, PILL_H, 7, theme::surface0);
        draw::text_vcenter(cr, x + 8, cy, ICON_CLAUDE, o);
        m_regions.push_back({Hit::Claude, x, x + bw});
        x += bw + 6;
    }

    Hypr* hy = m_state.hypr;
    if (hy && hy->available()) {
        int active = 0;
        for (auto& m : hy->monitors)
            if (m.name == m_output->name) active = m.active_ws;

        // Persistent 1..N plus anything else that exists on this monitor.
        std::vector<int> ids;
        for (int i = 1; i <= config().persistent_workspaces; i++) ids.push_back(i);
        for (auto& ws : hy->workspaces)
            if ((ws.monitor == m_output->name || hy->monitors.size() <= 1) &&
                std::find(ids.begin(), ids.end(), ws.id) == ids.end())
                ids.push_back(ws.id);
        std::sort(ids.begin(), ids.end());

        for (int id : ids) {
            int windows = 0;
            for (auto& ws : hy->workspaces)
                if (ws.id == id) windows = ws.windows;
            bool        is_active = id == active;
            std::string label     = std::to_string(id);
            int         tw, th;
            draw::TextOpts o{is_active ? theme::font_bold : theme::font};
            draw::measure(label, o, tw, th);
            double pw = is_active ? std::max(34, tw + 22) : std::max(24, tw + 14);

            if (is_active) {
                draw::fill_rounded(cr, x, cy - PILL_H / 2, pw, PILL_H, 7, theme::lavender);
                o.color = theme::crust;
            } else {
                bool hovered = m_hover_x >= x && m_hover_x < x + pw;
                if (hovered) draw::fill_rounded(cr, x, cy - PILL_H / 2, pw, PILL_H, 7, theme::surface0);
                o.color = windows > 0 ? theme::text : theme::overlay0;
            }
            draw::text_vcenter(cr, x + (pw - tw) / 2, cy, label, o);
            if (!is_active && windows > 0) // a small dot under occupied workspaces
                draw::fill_rounded(cr, x + pw / 2 - 2, cy + 9, 4, 2, 1, theme::mauve);
            m_regions.push_back({Hit::Workspace, x, x + pw, id});
            x += pw + 3;
        }
        x += 10;
    }

    // ---- centre: clock
    int cw, ch;
    draw::TextOpts co{theme::font_bold, theme::text};
    draw::measure(m_state.clock, co, cw, ch);
    double clock_x = std::round((w - cw) / 2.0);
    draw::text_vcenter(cr, clock_x, cy, m_state.clock, co);
    m_regions.push_back({Hit::Clock, clock_x, clock_x + cw});

    // window title fills the gap between workspaces and the clock
    if (hy && !hy->active_title.empty()) {
        int maxw = (int)(clock_x - 24 - x);
        if (maxw > 40) {
            draw::TextOpts to{theme::font, theme::subtext, maxw};
            draw::text_vcenter(cr, x, cy, hy->active_title, to);
        }
    }

    // ---- right: modules, laid out from the right edge inwards
    double r = w - PAD;
    r -= module(cr, r, cy, Hit::Power, ICON_POWER, "", theme::red) + MOD_GAP;

    const auto& v = m_state.vol;
    if (v.ok) {
        const char* icon = v.muted ? ICON_VOL_MUTE : v.percent > 60 ? ICON_VOL_HI : v.percent > 25 ? ICON_VOL_MID : ICON_VOL_LO;
        r -= module(cr, r, cy, Hit::Volume, icon, v.muted ? "muted" : std::to_string(v.percent) + "%",
                    v.muted ? theme::overlay0 : theme::blue) + MOD_GAP;
    }

    const auto& n = m_state.net;
    if (!n.up) r -= module(cr, r, cy, Hit::Net, ICON_OFFLINE, "offline", theme::overlay0) + MOD_GAP;
    else if (n.wireless)
        r -= module(cr, r, cy, Hit::Net, ICON_WIFI[std::clamp(n.signal / 25, 0, 3)], std::to_string(n.signal) + "%",
                    theme::teal) + MOD_GAP;
    else r -= module(cr, r, cy, Hit::Net, ICON_ETH, "wired", theme::teal) + MOD_GAP;

    char mem[32];
    snprintf(mem, sizeof mem, "%.1fG", m_state.mem_used);
    r -= module(cr, r, cy, Hit::Mem, ICON_MEM, mem, theme::mauve) + MOD_GAP;
    module(cr, r, cy, Hit::Cpu, ICON_CPU, std::to_string(m_state.cpu) + "%", theme::peach);
}

void Bar::click(uint32_t button, double x) {
    const Region* reg = at(x);
    if (!reg) return;
    auto& cfg = config();
    switch (reg->hit) {
        case Hit::Claude: util::spawn(cfg.claude); break;
        case Hit::Workspace:
            if (m_state.hypr) m_state.hypr->focus_workspace(reg->ws);
            break;
        case Hit::Cpu:
        case Hit::Mem: util::spawn(cfg.system_mon); break;
        case Hit::Net: util::spawn(cfg.network); break;
        case Hit::Volume:
            if (button == BTN_RIGHT) util::spawn(cfg.audio);
            else {
                m_sys.toggle_mute();
                m_state.vol = m_sys.volume();
                m_surface->request_redraw();
            }
            break;
        case Hit::Power: util::spawn(cfg.power_menu); break;
        default: break;
    }
}

void Bar::scroll(int dir, double x) {
    const Region* reg = at(x);
    if (!reg) return;
    if (reg->hit == Hit::Volume) {
        m_sys.change_volume(dir > 0 ? -5 : 5);
        m_state.vol = m_sys.volume();
        m_surface->request_redraw();
    } else if (reg->hit == Hit::Workspace && m_state.hypr) {
        m_state.hypr->request(std::string("dispatch hl.dsp.focus({ workspace = \"") + (dir > 0 ? "e+1" : "e-1") + "\" })");
    }
}
