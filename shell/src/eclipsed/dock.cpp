// The dock. Its defaults and behaviour follow Serpantinum's dock
// (github.com/ilyamiro/serpantinum, src/quickshell/dock; Copyright (C) 2026 Illia Miroshnichenko,
// AGPL-3.0-or-later), translated to Eclipse's C++.
#include "dock.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cmath>
#include <sstream>

#include "config.hpp"
#include "draw.hpp"
#include "icons.hpp"
#include "util.hpp"

namespace {
constexpr int ICON = 44, CELL = 58, PAD = 10, BODY_H = 64, GROW = 12, H = BODY_H + GROW, MARGIN = 6;
constexpr int TRIGGER = 2;        // tucked: the strip along the bottom edge that brings it up
constexpr double HOVER = 1.2;     // the icon under the pointer

// Above the bar when they share the bottom edge and the bar reserves no space (auto-hide); a bar
// that reserves its space already keeps the dock above it (as Serpantinum's barOffset)
int lift() {
    const auto g = bar_geometry();
    return g.bottom && g.autohide ? g.outer() : 0;
}
}

Dock::Dock(Client& c, Output* o, Hypr& hypr) : m_client(c), m_output(o), m_hypr(hypr) {
    load();
    m_mode  = config().dock;
    m_shown = m_mode == "on" || (m_mode == "smart" && !busy());
    LayerSurface::Config cfg;
    cfg.layer     = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
    cfg.anchor    = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
    cfg.ns        = "eclipse-dock";
    cfg.output    = o;
    cfg.exclusive = 0; // over the windows, reserving nothing (as Serpantinum's)
    cfg.width     = width();
    cfg.height    = m_shown ? H : TRIGGER;
    cfg.margin_bottom = m_shown ? MARGIN + lift() : lift();
    m_surface     = std::make_unique<LayerSurface>(c, cfg);
    int scale     = std::max(1, o ? o->scale : 1);
    m_icons       = std::make_unique<Icons>((int)std::ceil(ICON * HOVER) * scale);

    m_surface->on_draw   = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
    m_surface->on_motion = [this](double x, double) {
        m_inside = true;
        if (!m_shown) { // touched the bottom edge: up it comes
            m_shown = true;
            apply();
            return;
        }
        const int h = at(x);
        if (h != m_hover) {
            m_hover = h;
            m_surface->request_redraw();
        }
    };
    m_surface->on_leave = [this] {
        m_inside = false;
        m_hover  = -1;
        m_surface->request_redraw();
        if (m_mode != "on" && autohide_soon) autohide_soon();
    };
    m_surface->on_click = [this](uint32_t b, double x, double) { click(b, x); };
}

Dock::~Dock() = default;

void Dock::load() {
    const auto all = load_apps();
    std::istringstream in(config().dock_apps);
    for (std::string key; in >> key;)
        if (const App* a = find_app(all, key)) {
            Entry e;
            e.app  = *a;
            e.name = key;
            e.key  = lower(a->id);
            if (e.key.size() > 8 && e.key.compare(e.key.size() - 8, 8, ".desktop") == 0) e.key.resize(e.key.size() - 8);
            m_entries.push_back(std::move(e));
        }
}

int Dock::width() const { return std::max(1, (int)m_entries.size()) * CELL + 2 * PAD; }

bool Dock::busy() const {
    for (auto& m : m_hypr.monitors)
        if (m.name == (m_output ? m_output->name : "") || m_hypr.monitors.size() == 1)
            for (auto& w : m_hypr.workspaces)
                if (w.id == m.active_ws) return w.windows > 0;
    return false;
}

void Dock::apply() {
    m_surface->set_size(width(), m_shown ? H : TRIGGER);
    m_surface->set_margins(0, 0, m_shown ? MARGIN + lift() : lift(), 0);
    m_surface->request_redraw();
}

void Dock::update() {
    if (m_mode == "smart" && !m_inside) {
        const bool want = !busy();
        if (want != m_shown) {
            m_shown = want;
            apply();
            return;
        }
    }
    m_surface->request_redraw(); // the dots
}

void Dock::tuck() {
    if (m_inside || !m_shown || m_mode == "on") return;
    if (m_mode == "smart" && !busy()) return; // an empty workspace: it stays
    m_shown = false;
    apply();
}

int Dock::at(double x) const {
    const int i = (int)std::floor((x - PAD) / CELL);
    return i >= 0 && i < (int)m_entries.size() ? i : -1;
}

std::vector<const Hypr::Window*> Dock::windows_of(const Entry& e) const {
    std::vector<const Hypr::Window*> out;
    const std::string tail = e.key.substr(e.key.rfind('.') == std::string::npos ? 0 : e.key.rfind('.') + 1);
    for (auto& w : m_hypr.windows) {
        const std::string cls = lower(w.cls.empty() ? w.initial_class : w.cls);
        if (cls.empty()) continue;
        if (cls == e.key || cls == tail || (!e.app.wm_class.empty() && lower(e.app.wm_class) == cls) || lower(e.app.name) == cls)
            out.push_back(&w);
    }
    return out;
}

void Dock::draw(cairo_t* cr, int w, int h) {
    if (!m_shown) return; // the strip: nothing to see
    // the body: a rounded panel along the bottom, room above it for an icon growing under the pointer
    const double by = GROW;
    draw::fill_rounded(cr, 0, by, w, BODY_H, 20, theme::panel());
    draw::rounded_rect(cr, 0.5, by + 0.5, w - 1, BODY_H - 1, 20);
    draw::color(cr, theme::fade(theme::surface0, 0.9));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    const std::string active = m_hypr.active_address;
    for (size_t i = 0; i < m_entries.size(); i++) {
        const auto&  e    = m_entries[i];
        const bool   hov  = (int)i == m_hover;
        const double size = hov ? ICON * HOVER : ICON;
        const double cx   = PAD + i * CELL + CELL / 2.0, cy = by + BODY_H / 2.0 - 3 - (hov ? GROW / 2.0 : 0);
        if (cairo_surface_t* icon = m_icons->get(e.app.icon.empty() ? e.key : e.app.icon)) {
            const double px = cairo_image_surface_get_width(icon);
            cairo_save(cr);
            cairo_translate(cr, std::round(cx - size / 2), std::round(cy - size / 2));
            cairo_scale(cr, size / px, size / px);
            cairo_set_source_surface(cr, icon, 0, 0);
            cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
            cairo_paint(cr);
            cairo_restore(cr);
        } else { // no icon anywhere: a glyph
            int gw, gh;
            draw::measure(icon::app, {theme::font_big}, gw, gh);
            draw::text_vcenter(cr, cx - gw / 2.0, cy, icon::app, {theme::font_big, theme::subtext});
        }
        // running: a dot; the focused app: a short bar in the accent
        const auto wins = windows_of(e);
        if (!wins.empty()) {
            bool focused = false;
            for (auto* win : wins) focused |= win->address == active;
            const double dy = by + BODY_H - 7;
            if (focused) draw::fill_rounded(cr, cx - 8, dy - 1.5, 16, 3, 1.5, theme::lavender);
            else {
                cairo_new_path(cr);
                cairo_arc(cr, cx, dy, 2.2, 0, 2 * M_PI);
                draw::color(cr, theme::subtext);
                cairo_fill(cr);
            }
        }
    }
    (void)h;
}

void Dock::click(uint32_t button, double x) {
    const int i = at(x);
    if (i < 0) return;
    const auto& e    = m_entries[i];
    const auto  wins = windows_of(e);
    auto launch = [&] { util::spawn(e.app.terminal ? config().terminal + " " + e.app.exec : e.app.exec); };
    if (button == BTN_RIGHT) {
        if (menu) menu(e.name, PAD + i * CELL + CELL / 2, width());
        return;
    }
    if (button == BTN_MIDDLE || wins.empty()) return launch();
    if (button != BTN_LEFT) return;
    size_t& next = m_cycle[e.key]; // focused already: on to its next window
    for (size_t k = 0; k < wins.size(); k++)
        if (wins[k]->address == m_hypr.active_address) next = k + 1;
    const auto* win = wins[next % wins.size()];
    if (win->workspace.rfind("special:", 0) == 0) { // minimised: back to the workspace on screen
        int here = 0;
        for (auto& m : m_hypr.monitors)
            if (m.focused) here = m.active_ws;
        m_hypr.request("dispatch hl.dsp.window.move({ workspace = " + std::to_string(here) + ", window = \"address:" + win->address +
                       "\", follow = false })");
    }
    m_hypr.request("dispatch hl.dsp.focus({ window = \"address:" + win->address + "\" })");
}
