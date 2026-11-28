#include "notify.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <ctime>

#include <sys/stat.h>

#include <filesystem>
#include <fstream>
#include <sstream>

#include "config.hpp"
#include "draw.hpp"
#include "icons.hpp"
#include "image.hpp"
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
    const char* caps[] = {"body", "actions", "icon-static", "persistence", nullptr};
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
    load_history(); // what came in before the last logout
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
    std::string key;
    bool        is_key = true;
    while ((r = sd_bus_message_read(m, "s", &act)) > 0) {
        if (is_key) key = act;
        else if (key == "default") n.has_default_action = true;
        else if (n.actions.size() < 3) n.actions.push_back({key, *act ? act : key}); // more than three won't fit
        is_key = !is_key;
    }
    sd_bus_message_exit_container(m);

    // hints: urgency, and the picture to show. The spec's order of preference is
    // image-data, image-path, the app_icon argument, icon_data; desktop-entry names the app.
    std::shared_ptr<cairo_surface_t> image_data, image_path, legacy_data;
    std::string                      desktop_entry;
    if ((r = sd_bus_message_enter_container(m, 'a', "{sv}")) < 0) return r;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char* hint;
        sd_bus_message_read(m, "s", &hint);
        if (!strcmp(hint, "urgency") && sd_bus_message_enter_container(m, 'v', "y") > 0) {
            uint8_t u = 0;
            sd_bus_message_read(m, "y", &u);
            n.critical = u == 2;
            sd_bus_message_exit_container(m);
        } else if ((!strcmp(hint, "image-data") || !strcmp(hint, "image_data") || !strcmp(hint, "icon_data")) &&
                   sd_bus_message_enter_container(m, 'v', "(iiibiiay)") > 0) {
            (hint[0] == 'i' && hint[1] == 'c' ? legacy_data : image_data) = picture(m);
            sd_bus_message_exit_container(m);
        } else if ((!strcmp(hint, "image-path") || !strcmp(hint, "image_path")) && sd_bus_message_enter_container(m, 'v', "s") > 0) {
            const char* p = "";
            sd_bus_message_read(m, "s", &p);
            image_path = picture(p);
            sd_bus_message_exit_container(m);
        } else if (!strcmp(hint, "desktop-entry") && sd_bus_message_enter_container(m, 'v', "s") > 0) {
            const char* d = "";
            sd_bus_message_read(m, "s", &d);
            desktop_entry = d;
            sd_bus_message_exit_container(m);
        } else {
            sd_bus_message_skip(m, "v");
        }
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    n.icon = image_data ? image_data : image_path ? image_path : *icon ? picture(icon) : legacy_data;
    if (!n.icon && !desktop_entry.empty()) n.icon = picture(desktop_entry);
    sd_bus_message_read(m, "i", &timeout);

    // The person's rules for this app (eclipse.conf: notify_app.NAME)
    const std::string rule = config().notify_rule(n.app, desktop_entry);
    if (rule == "ignore") return sd_bus_reply_method_return(m, "u", replaces ? replaces : m_next_id++);
    const bool silent = rule == "silent";
    if (!rule.empty() && isdigit((unsigned char)rule[0]) && !n.critical) timeout = atoi(rule.c_str());

    if (timeout < 0) timeout = n.critical ? 0 : config().notify_timeout_ms;
    if (timeout > 0) n.expires = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout), n.duration_ms = timeout;

    // replace an existing notification in place, or add a new one on top
    auto it = std::find_if(m_notes.begin(), m_notes.end(), [&](auto& x) { return replaces && x.id == replaces; });
    if (it != m_notes.end()) {
        n.id = it->id;
        *it  = n;
    } else {
        n.id = replaces ? replaces : m_next_id++;
        // Do Not Disturb: keep it in the history but don't pop it up (critical ones still show)
        // Silenced apps likewise
        if ((!m_dnd && !silent) || n.critical) m_notes.insert(m_notes.begin(), n);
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
    m_own.erase(id);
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

int Notifier::next_expiry_ms() const {
    long best = -1;
    auto now  = std::chrono::steady_clock::now();
    for (auto& n : m_notes) {
        if (!n.expires.time_since_epoch().count()) continue;
        long ms = std::chrono::duration_cast<std::chrono::milliseconds>(n.expires - now).count();
        ms      = std::max(0L, ms) + 1;
        if (best < 0 || ms < best) best = ms;
    }
    return (int)best;
}

std::string Notifier::history_path() {
    if (config().notify_history == "off") return util::env_or("XDG_RUNTIME_DIR", "/tmp") + "/eclipse-notifications";
    return util::env_or("XDG_STATE_HOME", util::home() + "/.local/state") + "/eclipse/notifications";
}

// ------------------------------------------------------------------ pictures
// A file path, a file:// URI, or an icon name from the theme; drawn once at popup size.
std::shared_ptr<cairo_surface_t> Notifier::picture(const std::string& what) {
    if (what.empty()) return nullptr;
    std::string path = what.rfind("file://", 0) == 0 ? what.substr(7) : what;
    int scale = 1;
    for (auto& o : m_client.outputs) scale = std::max(scale, o->scale);
    const int px = ICON * scale;
    if (path[0] != '/') { // an icon name: the theme lookup and its disk cache do the work
        if (!m_icons || m_icons->px() != px) m_icons = std::make_unique<Icons>(px);
        cairo_surface_t* s = m_icons->get(path);
        if (!s) return nullptr;
        cairo_surface_reference(s); // the Icons cache keeps its own reference
        return {s, cairo_surface_destroy};
    }
    cairo_surface_t* img = image::load(path, px, px);
    if (!img) return nullptr;
    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
    cairo_t*         cr  = cairo_create(out);
    // fill the square (a photo is cropped to it), with rounded corners
    draw::rounded_rect(cr, 0, 0, px, px, px * 0.18);
    cairo_clip(cr);
    image::paint_cover(cr, img, px, px);
    cairo_destroy(cr);
    cairo_surface_destroy(img);
    return {out, cairo_surface_destroy};
}

// image-data: (width, height, rowstride, has_alpha, bits_per_sample, channels, data), RGB(A) bytes.
std::shared_ptr<cairo_surface_t> Notifier::picture(sd_bus_message* m) {
    int32_t     w = 0, h = 0, stride = 0, alpha = 0, bits = 0, ch = 0;
    const void* data = nullptr;
    size_t      size = 0;
    if (sd_bus_message_enter_container(m, 'r', "iiibiiay") <= 0) return nullptr;
    sd_bus_message_read(m, "iiibii", &w, &h, &stride, &alpha, &bits, &ch);
    sd_bus_message_read_array(m, 'y', &data, &size);
    sd_bus_message_exit_container(m);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || bits != 8 || (ch != 3 && ch != 4) || stride < w * ch ||
        size < (size_t)stride * (h - 1) + (size_t)w * ch)
        return nullptr;
    cairo_surface_t* src = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    unsigned char*   dst = cairo_image_surface_get_data(src);
    const int        ds  = cairo_image_surface_get_stride(src);
    for (int y = 0; y < h; y++) {
        const auto* in  = static_cast<const unsigned char*>(data) + (size_t)y * stride;
        auto*       row = reinterpret_cast<uint32_t*>(dst + (size_t)y * ds);
        for (int x = 0; x < w; x++) {
            const unsigned char* p = in + (size_t)x * ch;
            const uint32_t       a = ch == 4 && alpha ? p[3] : 255;
            row[x] = a << 24 | (p[0] * a / 255) << 16 | (p[1] * a / 255) << 8 | (p[2] * a / 255);
        }
    }
    cairo_surface_mark_dirty(src);
    // the same treatment as a picture from a file
    int scale = 1;
    for (auto& o : m_client.outputs) scale = std::max(scale, o->scale);
    const int        px  = ICON * scale;
    cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
    cairo_t*         cr  = cairo_create(out);
    draw::rounded_rect(cr, 0, 0, px, px, px * 0.18);
    cairo_clip(cr);
    image::paint_cover(cr, src, px, px);
    cairo_destroy(cr);
    cairo_surface_destroy(src);
    return {out, cairo_surface_destroy};
}

void Notifier::load_history() {
    std::ifstream f(history_path());
    auto unescape = [](const std::string& s) {
        std::string o;
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                char n = s[++i];
                o += n == 't' ? '\t' : n == 'n' ? '\n' : n;
            } else o += s[i];
        }
        return o;
    };
    for (std::string line; std::getline(f, line) && (int)m_history.size() < HISTORY;) {
        std::vector<std::string> col;
        std::stringstream        ss(line);
        for (std::string c; std::getline(ss, c, '\t');) col.push_back(c);
        if (col.size() < 4) continue;
        m_history.push_back({atol(col[0].c_str()), unescape(col[1]), unescape(col[2]), unescape(col[3])});
    }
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
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(history_path()).parent_path(), ec);
    std::string tmp = history_path() + ".tmp";
    FILE*       f   = fopen(tmp.c_str(), "w");
    if (!f) return;
    fchmod(fileno(f), 0600); // what people were sent is nobody else's business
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

void Notifier::post(const std::string& app, const std::string& summary, const std::string& body, int timeout_ms,
                    const std::string& picture_path, const std::vector<std::pair<std::string, std::string>>& actions,
                    std::function<void(const std::string&)> on_action) {
    Note n;
    n.id                 = m_next_id++;
    n.app                = app;
    n.summary            = summary;
    n.body               = body;
    n.has_default_action = true;
    n.icon               = picture(picture_path);
    for (auto& a : actions)
        if (n.actions.size() < 3) n.actions.push_back(a);
    if (timeout_ms > 0) n.expires = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms), n.duration_ms = timeout_ms;
    m_own[n.id] = std::move(on_action);
    m_notes.insert(m_notes.begin(), n);
    layout();
}

void Notifier::post(const std::string& app, const std::string& summary, const std::string& body, int timeout_ms) {
    Note n;
    n.id      = m_next_id++;
    n.app     = app;
    n.summary = summary;
    n.body    = body;
    if (timeout_ms > 0) n.expires = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms), n.duration_ms = timeout_ms;
    m_notes.insert(m_notes.begin(), n);
    layout();
}

void Notifier::record(const std::string& app, const std::string& summary, const std::string& body) {
    m_history.insert(m_history.begin(), {(long)time(nullptr), app, summary, body});
    if ((int)m_history.size() > HISTORY) m_history.resize(HISTORY);
    m_unread++;
    save_history();
    changed();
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

void Notifier::forget(long when, const std::string& summary) {
    auto it = std::find_if(m_history.begin(), m_history.end(), [&](const Past& p) { return p.when == when && p.summary == summary; });
    if (it == m_history.end()) return;
    m_history.erase(it);
    save_history();
    changed();
}

void Notifier::dismiss_all() {
    std::vector<uint32_t> ids;
    for (auto& n : m_notes) ids.push_back(n.id);
    for (auto id : ids) remove(id, 2);
}

namespace {
// the card's text (Serpantinum: the title 13 px bold, the message 12 px, up to four lines)
draw::TextOpts card_title(int w) { draw::TextOpts o{theme::font_bold, theme::text, w, 2}; o.px = 13; return o; }
draw::TextOpts card_body(int w) { draw::TextOpts o{theme::font, theme::subtext, w, 4}; o.px = 12; return o; }
} // namespace

void Notifier::layout() {
    if (m_notes.empty()) {
        // No popups: drop the surface, but only after the current callback has returned.
        if (m_surface) m_dead = std::move(m_surface);
        return;
    }
    int total = 0, shown = 0;
    for (auto& n : m_notes) {
        if (shown++ == MAX_SHOWN) break;
        const int text_w = WIDTH - 28 - (BOX + 10);
        int w, h, height = 14; // top padding
        draw::measure(n.summary.empty() ? n.app : n.summary, card_title(text_w), w, h);
        height += h;
        if (!n.body.empty()) {
            draw::measure(n.body, card_body(text_w), w, h);
            height += 2 + h;
        }
        height = std::max(height, 14 + BOX);
        if (!n.actions.empty()) height += 10 + BUTTON_H;
        n.height = height + 14 + 2; // (and room for the card's shadow)
        total += n.height + GAP;
    }
    total -= GAP;

    // Where they go (notify_position); a surface can't move corners, so a new one if it changed
    const std::string& pos = config().notify_position;
    if (m_surface && m_position != pos) m_dead = std::move(m_surface);
    if (!m_surface) {
        const bool bottom = pos.rfind("bottom", 0) == 0;
        const bool left   = pos.find("left") != std::string::npos;
        const bool centre = pos.find("center") != std::string::npos || pos.find("centre") != std::string::npos;
        LayerSurface::Config cfg;
        cfg.layer         = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
        cfg.anchor        = (bottom ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) |
                     (centre ? 0 : left ? ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT : ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
        cfg.width         = WIDTH;
        cfg.height        = total;
        cfg.margin_top    = bottom ? 0 : 8;
        cfg.margin_bottom = bottom ? 8 : 0;
        cfg.margin_left   = left ? 12 : 0;
        cfg.margin_right  = centre || left ? 0 : 12;
        m_position        = pos;
        cfg.ns           = "eclipse-notifications";
        cfg.paced        = true; // the countdown lines: a frame when the screen shows one, none while covered
        m_surface        = std::make_unique<LayerSurface>(m_client, cfg);
        m_surface->on_draw  = [this](cairo_t* cr, int w, int h) { draw(cr, w, h); };
        m_surface->on_click = [this](uint32_t b, double x, double y) { click(b, x, y); };
    } else {
        m_surface->set_size(WIDTH, total);
    }
    m_surface->request_redraw();
}

void Notifier::draw(cairo_t* cr, int w, int) {
    double y     = 0;
    int    shown = 0;
    bool   counting = false;
    for (auto& n : m_notes) {
        if (shown++ == MAX_SHOWN) break;
        const double h = n.height - 2;
        // the card: a shadow a little below it, the card, and for an urgent one a red edge and tint
        draw::fill_rounded(cr, 0, y + 1.5, w, h, 14, theme::Color{0, 0, 0, 0.12});
        draw::fill_rounded(cr, 0, y, w, h, 14, theme::fade(theme::base, std::min(1.0, theme::opacity + 0.03)));
        if (n.critical) {
            draw::fill_rounded(cr, 0, y, w, h, 14, theme::fade(theme::red, 0.07));
            draw::rounded_rect(cr, 0.75, y + 0.75, w - 1.5, h - 1.5, 14);
            draw::color(cr, theme::fade(theme::red, 0.7));
            cairo_set_line_width(cr, 1.5);
            cairo_stroke(cr);
        }
        // the icon in a raised box (a bell when the app sent none)
        const double bx = 14, by = y + 14;
        draw::fill_rounded(cr, bx, by + 1.5, BOX, BOX, 10, theme::Color{0, 0, 0, 0.12});
        draw::fill_rounded(cr, bx, by, BOX, BOX, 10, n.critical ? theme::fade(theme::red, 0.25) : theme::surface1);
        if (n.icon) {
            const double k = (double)ICON / cairo_image_surface_get_width(n.icon.get());
            cairo_save(cr);
            draw::rounded_rect(cr, bx + 5, by + 5, ICON, ICON, 5);
            cairo_clip(cr);
            cairo_translate(cr, bx + 5, by + 5);
            cairo_scale(cr, k, k);
            cairo_set_source_surface(cr, n.icon.get(), 0, 0);
            cairo_paint(cr);
            cairo_restore(cr);
        } else {
            int gw, gh;
            draw::measure(icon::bell, {theme::font_big}, gw, gh);
            draw::text_vcenter(cr, bx + (BOX - gw) / 2.0, by + BOX / 2.0, icon::bell, {theme::font_big, n.critical ? theme::red : theme::lavender});
        }
        // title • app, then the message
        const double tx = bx + BOX + 10;
        const int    text_w = w - (int)tx - 14;
        double       ty = y + 14;
        int          tw, th;
        const std::string title = n.summary.empty() ? n.app : n.summary;
        auto so = card_title(text_w);
        draw::measure(title, so, tw, th);
        draw::text(cr, tx, ty, title, so);
        if (!n.summary.empty() && !n.app.empty() && tw + 24 < text_w) { // "• app" after a title that leaves room
            draw::TextOpts ao{theme::font, theme::subtext, text_w - tw - 12};
            ao.px = 11;
            int aw, ah;
            draw::measure("• " + n.app, ao, aw, ah);
            draw::text(cr, tx + tw + 8, ty + (th - ah) / 2.0, "• " + n.app, ao);
        }
        ty += th;
        if (!n.body.empty()) draw::text(cr, tx, ty + 2, n.body, card_body(text_w));

        if (!n.actions.empty()) { // buttons, sharing the width under the text
            const double ay = y + h - 14 - BUTTON_H, aw = (w - tx - 14 - 6.0 * (n.actions.size() - 1)) / n.actions.size();
            for (size_t i = 0; i < n.actions.size(); i++) {
                const double ax = tx + i * (aw + 6);
                draw::fill_rounded(cr, ax, ay, aw, BUTTON_H, 10, theme::surface0);
                draw::TextOpts lo{theme::font, theme::text, (int)aw - 12};
                draw::measure(n.actions[i].second, lo, tw, th);
                draw::text_vcenter(cr, ax + (aw - tw) / 2, ay + BUTTON_H / 2.0, n.actions[i].second, lo);
            }
        }
        // the time it has left: a thin line along the bottom, shrinking to the middle
        if (n.duration_ms > 0) {
            const double left = std::chrono::duration<double, std::milli>(n.expires - std::chrono::steady_clock::now()).count() / n.duration_ms;
            const double f = std::clamp(left, 0.0, 1.0), full = w - 40, lw = full * f;
            if (lw > 1) draw::fill_rounded(cr, (w - lw) / 2, y + h - 6, lw, 2.5, 1.25, theme::fade(n.critical ? theme::red : theme::lavender, 0.55 + 0.35 * f));
            counting = true;
        }
        y += n.height + GAP;
    }
    if (counting) m_surface->another_frame();
}

void Notifier::invoke(uint32_t id, const std::string& key) {
    if (auto own = m_own.find(id); own != m_own.end()) { // one of ours: handled here, not over D-Bus
        auto f = std::move(own->second);
        m_own.erase(own);
        remove(id, 2);
        if (f) f(key);
        return;
    }
    if (m_bus) sd_bus_emit_signal(m_bus, PATH, IFACE, "ActionInvoked", "us", id, key.c_str());
    remove(id, 2);
}

bool Notifier::invoke_latest(const std::string& key) {
    if (m_notes.empty()) return false;
    const Note& n = m_notes.front();
    const bool  ok = key == "default" ? n.has_default_action
                                       : std::any_of(n.actions.begin(), n.actions.end(), [&](auto& a) { return a.first == key; });
    if (!ok) return false;
    invoke(n.id, key);
    return true;
}

void Notifier::click(uint32_t button, double x, double y) {
    double top   = 0;
    int    shown = 0;
    for (auto& n : m_notes) {
        if (shown++ == MAX_SHOWN) break;
        if (y >= top && y < top + n.height) {
            const uint32_t id = n.id;
            const double   by = top + n.height - 2 - 14 - BUTTON_H, tx = 14 + BOX + 10; // (as draw() lays them out)
            if (button == BTN_LEFT && !n.actions.empty() && y >= by && y < by + BUTTON_H) { // on a button
                const double bw = (WIDTH - tx - 14 - 6.0 * (n.actions.size() - 1)) / n.actions.size();
                const int    i  = (int)((x - tx) / (bw + 6));
                if (i >= 0 && i < (int)n.actions.size() && x >= tx) {
                    invoke(id, n.actions[i].first);
                    return;
                }
            }
            if (button == BTN_LEFT && n.has_default_action) invoke(id, "default");
            else remove(id, 2);
            return;
        }
        top += n.height + GAP;
    }
}
