#include "dock.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <linux/input-event-codes.h>
#include <unistd.h>

#include <algorithm>
#include <sstream>

#include "config.hpp"
#include "draw.hpp"
#include "icons.hpp"
#include "util.hpp"

namespace {

constexpr int ICON = 40, CELL = 54, PAD = 8, H = 62, MARGIN = 8;
constexpr int TRIGGER_H = 2; // auto-hide: the strip at the screen's bottom edge that brings the dock up

bool readable(const std::string& p) { return access(p.c_str(), R_OK) == 0; }

// Find an app's icon file: an absolute path, the hicolor theme, or /usr/share/pixmaps.
std::string find_icon(const std::string& name) {
    if (name.empty()) return "";
    if (name[0] == '/') return readable(name) ? name : "";
    const char* sizes[] = {"64x64", "48x48", "96x96", "128x128", "256x256", "512x512", "32x32", "scalable"};
    for (std::string base : {util::home() + "/.local/share/icons/hicolor", std::string("/usr/share/icons/hicolor")})
        for (auto* size : sizes)
            for (auto* ext : {".png", ".svg"}) {
                std::string p = base + "/" + size + "/apps/" + name + ext;
                if (readable(p)) return p;
            }
    for (auto* ext : {".png", ".svg", ".xpm"}) {
        std::string p = "/usr/share/pixmaps/" + name + ext;
        if (readable(p)) return p;
    }
    return "";
}

// Load an image at px × px into a cairo surface (premultiplied ARGB, as cairo wants).
cairo_surface_t* load_icon(const std::string& path, int px) {
    GError*    err = nullptr;
    GdkPixbuf* pb  = gdk_pixbuf_new_from_file_at_size(path.c_str(), px, px, &err);
    if (!pb) {
        if (err) g_error_free(err);
        return nullptr;
    }
    const int w = gdk_pixbuf_get_width(pb), h = gdk_pixbuf_get_height(pb), nch = gdk_pixbuf_get_n_channels(pb);
    const int rs = gdk_pixbuf_get_rowstride(pb);
    const guchar* px_data = gdk_pixbuf_read_pixels(pb);
    cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    unsigned char*   d = cairo_image_surface_get_data(s);
    const int        ds = cairo_image_surface_get_stride(s);
    for (int y = 0; y < h; y++) {
        auto* row = reinterpret_cast<uint32_t*>(d + (size_t)y * ds);
        for (int x = 0; x < w; x++) {
            const guchar* p = px_data + (size_t)y * rs + (size_t)x * nch;
            uint32_t      a = nch == 4 ? p[3] : 255;
            row[x] = a << 24 | (p[0] * a / 255) << 16 | (p[1] * a / 255) << 8 | (p[2] * a / 255);
        }
    }
    cairo_surface_mark_dirty(s);
    g_object_unref(pb);
    return s;
}

const char* fallback_glyph(const App& a) {
    std::string n = lower(a.id + " " + a.name);
    if (n.find("firefox") != std::string::npos) return "\U000F0239";
    if (n.find("spotify") != std::string::npos) return "\U000F04C7";
    if (n.find("discord") != std::string::npos) return "\U000F066F";
    return "\U000F08C6"; // md-application
}

std::string short_id(const App& a) {
    std::string id = lower(a.id);
    if (id.size() > 8 && id.compare(id.size() - 8, 8, ".desktop") == 0) id.resize(id.size() - 8);
    return id;
}

} // namespace

Dock::Dock(Client& c, Output* o, Hypr* hypr) : m_client(c), m_output(o), m_hypr(hypr) {
    load();
    m_autohide = config().dock == "autohide";
    m_shown    = !m_autohide;

    LayerSurface::Config cfg;
    cfg.layer  = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
    cfg.anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
    cfg.ns     = "eclipse-dock";
    cfg.output = o;
    if (m_shown) {
        cfg.width = width(), cfg.height = H, cfg.margin_bottom = MARGIN, cfg.exclusive = m_autohide ? 0 : H;
    } else {
        cfg.width = width() + 200, cfg.height = TRIGGER_H;
    }
    m_surface = std::make_unique<LayerSurface>(c, cfg);

    m_surface->on_draw   = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
    m_surface->on_motion = [this](double x, double) {
        if (!m_shown) { // pointed at the bottom edge: bring it up
            m_shown = true;
            apply_geometry();
            return;
        }
        int h = at(x);
        if (h != m_hover) { m_hover = h; m_surface->request_redraw(); }
    };
    m_surface->on_leave = [this] {
        m_hover = -1;
        if (m_autohide && m_shown) { m_shown = false; apply_geometry(); }
        else m_surface->request_redraw();
    };
    m_surface->on_click = [this](uint32_t b, double x, double) { click(b, x); };
}

Dock::~Dock() {
    for (auto& e : m_entries)
        if (e.icon) cairo_surface_destroy(e.icon);
}

void Dock::load() {
    auto apps  = load_apps(); // read once, keep only the pinned ones
    int  scale = std::max(1, m_output ? m_output->scale : 1);
    std::istringstream in(config().dock_apps);
    for (std::string key; in >> key;) {
        const App* a = find_app(apps, key);
        if (!a) {
            fprintf(stderr, "eclipse: dock: no app called `%s` (use its .desktop file name)\n", key.c_str());
            continue;
        }
        Entry e;
        e.app = *a;
        std::string path = find_icon(a->icon);
        if (!path.empty()) e.icon = load_icon(path, ICON * scale);
        if (!e.icon) e.glyph = fallback_glyph(*a);
        m_entries.push_back(std::move(e));
    }
}

int Dock::width() const { return PAD * 2 + std::max<int>(1, m_entries.size()) * CELL; }

void Dock::apply_geometry() {
    if (m_shown) m_surface->set_geometry(width(), H, m_autohide ? 0 : H, MARGIN);
    else m_surface->set_geometry(width() + 200, TRIGGER_H, 0, 0);
}

int Dock::at(double x) const {
    int i = (int)((x - PAD) / CELL);
    return x >= PAD && i >= 0 && i < (int)m_entries.size() ? i : -1;
}

// Does this window belong to the app? Matches the class the app announces, its desktop
// file name, or (for apps like Spotify that leave the class empty) the first window title.
std::vector<const Hypr::Window*> Dock::windows_of(const App& a) const {
    std::vector<const Hypr::Window*> out;
    if (!m_hypr) return out;
    std::string id = short_id(a), wm = lower(a.wm_class), name = lower(a.name);
    for (auto& w : m_hypr->windows) {
        std::string c = lower(w.cls), ic = lower(w.initial_class), it = lower(w.initial_title);
        bool        mine = (!wm.empty() && (c == wm || ic == wm)) || c == id || ic == id || (!c.empty() && c == name) ||
                    (c.empty() && !name.empty() && it.rfind(name, 0) == 0);
        if (mine) out.push_back(&w);
    }
    return out;
}

void Dock::draw(cairo_t* cr, int w, int h) {
    if (!m_shown) return; // just the invisible strip along the bottom edge
    draw::fill_rounded(cr, 0, 0, w, h, 16, theme::hex(0x1e1e2e, 0.92));
    draw::rounded_rect(cr, 0.5, 0.5, w - 1, h - 1, 16);
    draw::color(cr, theme::hex(0x313244, 0.9));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);

    for (size_t i = 0; i < m_entries.size(); i++) {
        auto&        e  = m_entries[i];
        const double cx = PAD + i * CELL + CELL / 2.0, cy = h / 2.0 - 3;
        if ((int)i == m_hover) draw::fill_rounded(cr, cx - CELL / 2.0 + 3, 5, CELL - 6, h - 10, 12, theme::surface0);

        if (e.icon) {
            int iw = cairo_image_surface_get_width(e.icon), ih = cairo_image_surface_get_height(e.icon);
            cairo_save(cr);
            cairo_translate(cr, cx - ICON / 2.0, cy - ICON / 2.0);
            cairo_scale(cr, (double)ICON / iw, (double)ICON / ih);
            cairo_set_source_surface(cr, e.icon, 0, 0);
            cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
            cairo_paint(cr);
            cairo_restore(cr);
        } else {
            int tw, th;
            draw::TextOpts o{"JetBrainsMono Nerd Font 22", theme::lavender};
            draw::measure(e.glyph, o, tw, th);
            draw::text_vcenter(cr, cx - tw / 2.0, cy, e.glyph, o);
        }

        // running: a dot; the app you're using: a wider bar
        auto wins = windows_of(e.app);
        if (!wins.empty()) {
            bool focused = m_hypr && std::any_of(wins.begin(), wins.end(), [&](auto* w) { return w->address == m_hypr->active_address; });
            double dw    = focused ? 16 : 6;
            draw::fill_rounded(cr, cx - dw / 2, h - 7, dw, 3, 1.5, focused ? theme::lavender : theme::overlay0);
        }
    }
}

void Dock::click(uint32_t button, double x) {
    int i = at(x);
    if (i < 0) return;
    const App& a = m_entries[i].app;
    auto       wins = windows_of(a);
    if (button == BTN_MIDDLE || wins.empty() || !m_hypr) { // start it (or another window of it)
        util::spawn(a.terminal ? config().terminal + " " + a.exec : a.exec);
        return;
    }
    // Jump to it; if you're already in it, go to its next window
    size_t      next = 0;
    std::string id   = short_id(a);
    for (size_t k = 0; k < wins.size(); k++)
        if (wins[k]->address == m_hypr->active_address) next = (k + 1) % wins.size();
    m_cycle[id] = next;
    m_hypr->request("dispatch hl.dsp.focus({ window = \"address:" + wins[next]->address + "\" })");
}
