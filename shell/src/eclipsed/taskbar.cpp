#include "taskbar.hpp"

#include <algorithm>

Taskbar::Taskbar(Hypr& hypr, int icon_px) : m_hypr(hypr), m_icons(icon_px) {}

Hypr::Window* Taskbar::find(const std::string& address) {
    for (auto& w : m_hypr.windows)
        if (w.address == address) return &w;
    return nullptr;
}

// Which installed app a window belongs to, by the names apps give their windows:
// StartupWMClass, the desktop file's name ("code" for code.desktop, also the last part of
// "org.gnome.Nautilus"), or the app's display name. Failing all that, the window's class
// is tried as an icon name, which is often right.
cairo_surface_t* Taskbar::icon_for(const Hypr::Window& w) {
    const std::string cls = lower(w.cls.empty() ? w.initial_class : w.cls);
    if (auto it = m_by_class.find(cls); it != m_by_class.end()) return it->second;
    if (!m_apps_loaded) {
        m_apps        = load_apps();
        m_apps_loaded = true;
    }
    std::string icon;
    for (auto& a : m_apps) {
        std::string id = lower(a.id);
        if (id.size() > 8 && id.compare(id.size() - 8, 8, ".desktop") == 0) id.resize(id.size() - 8);
        const std::string tail = id.substr(id.rfind('.') == std::string::npos ? 0 : id.rfind('.') + 1);
        if ((!a.wm_class.empty() && lower(a.wm_class) == cls) || id == cls || tail == cls || lower(a.name) == cls) {
            icon = a.icon;
            break;
        }
    }
    cairo_surface_t* s = m_icons.get(icon.empty() ? cls : icon);
    return m_by_class[cls] = s;
}

std::vector<Taskbar::Entry> Taskbar::entries(const std::string& monitor) {
    int mon = -1;
    for (auto& m : m_hypr.monitors)
        if (m.name == monitor) mon = m.id;
    const bool one = m_hypr.monitors.size() <= 1;
    std::vector<Entry> out;
    for (auto& w : m_hypr.windows) {
        if (!one && w.monitor != mon) continue;
        Entry e;
        e.address   = w.address;
        e.title     = w.title;
        e.icon      = icon_for(w);
        e.active    = w.address == m_hypr.active_address;
        e.minimised = w.workspace == HIDDEN;
        out.push_back(e);
    }
    return out;
}

void Taskbar::restore(Hypr::Window& w) {
    int here = 0; // the workspace on screen on the focused monitor
    for (auto& m : m_hypr.monitors)
        if (m.focused) here = m.active_ws;
    m_hypr.request("dispatch hl.dsp.window.move({ workspace = " + std::to_string(here) + ", window = \"address:" + w.address +
                   "\", follow = false })");
    w.workspace = std::to_string(here); // ours is right at once; Hyprland's event confirms it a moment later
}

void Taskbar::click(const std::string& address) {
    Hypr::Window* w = find(address);
    if (!w) return;
    if (w->workspace == HIDDEN) restore(*w);
    m_hypr.request("dispatch hl.dsp.focus({ window = \"address:" + address + "\" })");
}

void Taskbar::toggle_minimise(const std::string& address) {
    Hypr::Window* w = find(address);
    if (!w) return;
    if (w->workspace == HIDDEN) {
        click(address);
        return;
    }
    m_hypr.request(std::string("dispatch hl.dsp.window.move({ workspace = \"") + HIDDEN + "\", window = \"address:" + address +
                   "\", follow = false })");
    w->workspace = HIDDEN;
}

void Taskbar::close(const std::string& address) {
    m_hypr.request("dispatch hl.dsp.window.close({ window = \"address:" + address + "\" })");
}
