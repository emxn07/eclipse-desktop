#include "notify.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <ctime>

#include "config.hpp"
#include "draw.hpp"
#include "util.hpp"

namespace {

constexpr const char* PATH  = "/org/freedesktop/Notifications";
constexpr const char* IFACE = "org.freedesktop.Notifications";
constexpr const char* NAME  = "org.freedesktop.Notifications";

int m_notify(sd_bus_message* m, void* ud, sd_bus_error*) { return static_cast<Notifier*>(ud)->on_notify(m); }
int m_close(sd_bus_message* m, void* ud, sd_bus_error*) { return static_cast<Notifier*>(ud)->on_close(m); }

int m_caps(sd_bus_message* m, void*, sd_bus_error*) {
    sd_bus_message* reply = nullptr;
    sd_bus_message_new_method_return(m, &reply);
    const char* caps[] = {"body", "actions", "persistence", nullptr};
    sd_bus_message_append_strv(reply, (char**)caps);
    int r = sd_bus_send(nullptr, reply, nullptr);
    sd_bus_message_unref(reply);
    return r;
}

int m_info(sd_bus_message* m, void*, sd_bus_error*) {
    return sd_bus_reply_method_return(m, "ssss", "eclipsed", "emxn", "0.1.0", "1.2");
}

const sd_bus_vtable vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("GetCapabilities", "", "as", m_caps, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Notify", "susssasa{sv}i", "u", m_notify, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("CloseNotification", "u", "", m_close, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetServerInformation", "", "ssss", m_info, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("NotificationClosed", "uu", 0),
    SD_BUS_SIGNAL("ActionInvoked", "us", 0),
    SD_BUS_VTABLE_END,
};

// Strip the few HTML-ish tags apps send in bodies; we render plain text.
std::string strip_tags(const std::string& s) {
    std::string out;
    bool        in_tag = false;
    for (char ch : s) {
        if (ch == '<') in_tag = true;
        else if (ch == '>') in_tag = false;
        else if (!in_tag) out += ch;
    }
    return out;
}

} // namespace

Notifier::Notifier(Client& c) : m_client(c) {}

Notifier::~Notifier() {
    if (m_slot) sd_bus_slot_unref(m_slot);
    if (m_bus) sd_bus_flush_close_unref(m_bus);
}

bool Notifier::start() {
    if (sd_bus_open_user(&m_bus) < 0) {
        fprintf(stderr, "eclipse: no session bus, notifications disabled\n");
        m_bus = nullptr;
        return false;
    }
    if (sd_bus_add_object_vtable(m_bus, &m_slot, PATH, IFACE, vtable, this) < 0) return false;
    int r = sd_bus_request_name(m_bus, NAME, 0);
    if (r < 0) {
        fprintf(stderr, "eclipse: another notification daemon is running (%s), so eclipsed won't show notifications\n",
                strerror(-r));
        sd_bus_flush_close_unref(m_bus);
        m_bus = nullptr;
        return false;
    }
    save_state();
    return true;
}

int   Notifier::fd() const { return m_bus ? sd_bus_get_fd(m_bus) : -1; }
short Notifier::events() const { return m_bus ? (short)sd_bus_get_events(m_bus) : 0; }

void Notifier::process() {
    if (!m_bus) return;
    while (sd_bus_process(m_bus, nullptr) > 0) {}
}

int Notifier::on_notify(sd_bus_message* m) {
    const char *app = "", *icon = "", *summary = "", *body = "";
    uint32_t    replaces = 0;
    int32_t     timeout  = -1;
    int         r        = sd_bus_message_read(m, "susss", &app, &replaces, &icon, &summary, &body);
    if (r < 0) return r;

    Note n;
    n.app     = app;
    n.summary = summary;
    n.body    = strip_tags(body);

    // actions: pairs of (key, label)
    if ((r = sd_bus_message_enter_container(m, 'a', "s")) < 0) return r;
    const char* act;
    bool        is_key = true;
    while ((r = sd_bus_message_read(m, "s", &act)) > 0) {
        if (is_key && !strcmp(act, "default")) n.has_default_action = true;
        is_key = !is_key;
    }
    sd_bus_message_exit_container(m);

    // hints: we only care about urgency
    if ((r = sd_bus_message_enter_container(m, 'a', "{sv}")) < 0) return r;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char* key;
        sd_bus_message_read(m, "s", &key);
        if (!strcmp(key, "urgency") && sd_bus_message_enter_container(m, 'v', "y") > 0) {
            uint8_t u = 0;
            sd_bus_message_read(m, "y", &u);
            n.critical = u == 2;
            sd_bus_message_exit_container(m);
        } else {
            sd_bus_message_skip(m, "v");
        }
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    sd_bus_message_read(m, "i", &timeout);

    if (timeout < 0) timeout = n.critical ? 0 : config().notify_timeout_ms;
    if (timeout > 0) n.expires = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);

    // replace an existing notification in place, or add a new one on top
    auto it = std::find_if(m_notes.begin(), m_notes.end(), [&](auto& x) { return replaces && x.id == replaces; });
    if (it != m_notes.end()) {
        n.id = it->id;
        *it  = n;
    } else {
        n.id = replaces ? replaces : m_next_id++;
        // Do Not Disturb: keep it in the history but don't pop it up (critical ones still show)
        if (!m_dnd || n.critical) m_notes.insert(m_notes.begin(), n);
        m_history.insert(m_history.begin(), {(long)time(nullptr), n.app, n.summary, n.body});
        if ((int)m_history.size() > HISTORY) m_history.resize(HISTORY);
        m_unread++;
        save_history();
        changed();
    }
    layout();
    return sd_bus_reply_method_return(m, "u", n.id);
}

int Notifier::on_close(sd_bus_message* m) {
    uint32_t id = 0;
    int      r  = sd_bus_message_read(m, "u", &id);
    if (r < 0) return r;
    remove(id, 3);
    return sd_bus_reply_method_return(m, "");
}

void Notifier::remove(uint32_t id, uint32_t reason) {
    auto it = std::find_if(m_notes.begin(), m_notes.end(), [&](auto& x) { return x.id == id; });
    if (it == m_notes.end()) return;
    m_notes.erase(it);
    if (m_bus) sd_bus_emit_signal(m_bus, PATH, IFACE, "NotificationClosed", "uu", id, reason);
    layout();
}

void Notifier::tick() {
    auto now = std::chrono::steady_clock::now();
    std::vector<uint32_t> expired;
    for (auto& n : m_notes)
        if (n.expires.time_since_epoch().count() && now >= n.expires) expired.push_back(n.id);
    for (auto id : expired) remove(id, 1);
}

std::string Notifier::history_path() {
    return util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-notifications";
}

void Notifier::save_history() const {
    auto esc = [](const std::string& s) {
        std::string o;
        for (char c : s) {
            if (c == '\\') o += "\\\\";
            else if (c == '\t') o += "\\t";
            else if (c == '\n') o += "\\n";
            else o += c;
        }
        return o;
    };
    std::string tmp = history_path() + ".tmp";
    FILE*       f   = fopen(tmp.c_str(), "w");
    if (!f) return;
    for (auto& p : m_history)
        fprintf(f, "%ld\t%s\t%s\t%s\n", p.when, esc(p.app).c_str(), esc(p.summary).c_str(), esc(p.body).c_str());
    fclose(f);
    rename(tmp.c_str(), history_path().c_str());
}

void Notifier::set_dnd(bool on) {
    if (on == m_dnd) return;
    m_dnd = on;
    save_state();
    if (on) { // hide what's showing, except critical ones
        std::vector<uint32_t> ids;
        for (auto& n : m_notes)
            if (!n.critical) ids.push_back(n.id);
        for (auto id : ids) remove(id, 2);
    }
    changed();
}

void Notifier::save_state() const {
    std::string path = util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-state";
    if (FILE* f = fopen(path.c_str(), "w")) {
        fprintf(f, "dnd=%d\n", m_dnd ? 1 : 0);
        fclose(f);
    }
}

void Notifier::post(const std::string& app, const std::string& summary, const std::string& body, int timeout_ms) {
    Note n;
    n.id      = m_next_id++;
    n.app     = app;
    n.summary = summary;
    n.body    = body;
    if (timeout_ms > 0) n.expires = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    m_notes.insert(m_notes.begin(), n);
    layout();
}

void Notifier::mark_read() {
    if (m_unread == 0) return;
    m_unread = 0;
    changed();
}

void Notifier::clear_history() {
    m_history.clear();
    m_unread = 0;
    save_history();
    changed();
}

void Notifier::dismiss_all() {
    std::vector<uint32_t> ids;
    for (auto& n : m_notes) ids.push_back(n.id);
    for (auto id : ids) remove(id, 2);
}

void Notifier::layout() {
    if (m_notes.empty()) {
        // No popups: drop the surface, but only after the current callback has returned.
        if (m_surface) m_dead = std::move(m_surface);
        return;
    }
    int total = 0, shown = 0;
    for (auto& n : m_notes) {
        if (shown++ == MAX_SHOWN) break;
        int w, h, height = 14; // top padding
        draw::measure(n.app, {theme::font, theme::overlay0}, w, h);
        height += h + 2;
        draw::measure(n.summary, {theme::font_bold, theme::text, WIDTH - 28, 2}, w, h);
        height += h;
        if (!n.body.empty()) {
            draw::measure(n.body, {theme::font, theme::subtext, WIDTH - 28, 4}, w, h);
            height += 4 + h;
        }
        n.height = height + 14;
        total += n.height + GAP;
    }
    total -= GAP;

    if (!m_surface) {
        LayerSurface::Config cfg;
        cfg.layer        = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
        cfg.anchor       = ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
        cfg.width        = WIDTH;
        cfg.height       = total;
        cfg.margin_top   = 8;
        cfg.margin_right = 12;
        cfg.ns           = "eclipse-notifications";
        m_surface        = std::make_unique<LayerSurface>(m_client, cfg);
        m_surface->on_draw  = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
        m_surface->on_click = [this](uint32_t b, double, double y) { click(b, y); };
    } else {
        m_surface->set_size(WIDTH, total);
    }
    m_surface->request_redraw();
}

void Notifier::draw(cairo_t* cr, int w, int) {
    double y     = 0;
    int    shown = 0;
    for (auto& n : m_notes) {
        if (shown++ == MAX_SHOWN) break;
        draw::fill_rounded(cr, 0, y, w, n.height, 10, theme::hex(0x1e1e2e, 0.96));
        draw::rounded_rect(cr, 0.5, y + 0.5, w - 1, n.height - 1, 10);
        draw::color(cr, n.critical ? theme::red : theme::surface1);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
        if (n.critical) draw::fill_rounded(cr, 0, y + 10, 3, n.height - 20, 1.5, theme::red);

        double ty = y + 14;
        int    tw, th;
        draw::TextOpts ao{theme::font, theme::overlay0};
        draw::measure(n.app.empty() ? " " : n.app, ao, tw, th);
        draw::text(cr, 14, ty, n.app, ao);
        ty += th + 2;
        draw::TextOpts so{theme::font_bold, theme::text, w - 28, 2};
        draw::measure(n.summary, so, tw, th);
        draw::text(cr, 14, ty, n.summary, so);
        ty += th;
        if (!n.body.empty()) draw::text(cr, 14, ty + 4, n.body, {theme::font, theme::subtext, w - 28, 4});
        y += n.height + GAP;
    }
}

void Notifier::click(uint32_t button, double y) {
    double top   = 0;
    int    shown = 0;
    for (auto& n : m_notes) {
        if (shown++ == MAX_SHOWN) break;
        if (y >= top && y < top + n.height) {
            uint32_t id = n.id;
            if (button == BTN_LEFT && n.has_default_action && m_bus)
                sd_bus_emit_signal(m_bus, PATH, IFACE, "ActionInvoked", "us", id, "default");
            remove(id, 2);
            return;
        }
        top += n.height + GAP;
    }
}
