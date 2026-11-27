#include "bar.hpp"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <sstream>

#include "config.hpp"
#include "draw.hpp"
#include "icons.hpp"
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
const char* ICON_APP        = "\U000F08C6"; // a tray app without an icon
const char* ICON_COFFEE     = "\U000F0176"; // md-coffee: staying awake
const char* ICON_KEYBOARD   = "\U000F030C"; // md-keyboard
const char* ICON_COFFEE_OFF = "\U000F06CA"; // md-coffee-outline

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
    const auto g     = bar_geometry();
    cfg.anchor       = (g.bottom ? ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP) |
                 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    cfg.height       = g.height;
    cfg.exclusive    = g.height;
    cfg.margin_top    = g.bottom ? 0 : g.edge;
    cfg.margin_bottom = g.bottom ? g.edge : 0;
    cfg.margin_left  = g.side;
    cfg.margin_right = g.side;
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
    m_surface->on_motion = [this](double x, double) {
        m_inside = true;
        if (m_tucked) { // touched the edge: out it comes
            peek();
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
        if (m_state.tooltip) m_state.tooltip(m_output, 0, "");
        m_hover_x = -1;
        m_surface->request_redraw();
        if (m_autohide && !m_tucked && m_state.autohide_soon) m_state.autohide_soon();
    };
    // Visualizer frames come thirty times a second: send only that small patch, not the bar
    m_surface->damage_hint = [this](int, int h, double& x, double& y, double& dw, double& dh) {
        const Piece* v = m_viz_only && !m_full ? viz_piece() : nullptr;
        if (!v) return false;
        x = v->x, y = 0, dw = v->w, dh = h;
        return true;
    };
    m_surface->on_click  = [this](uint32_t b, double x, double) {
        if (m_state.tooltip) m_state.tooltip(m_output, 0, ""); // a click answers the question the tooltip was for
        click(b, x);
    };
    m_surface->on_scroll = [this](int dir, double x, double) { scroll(dir, x); };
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
        if (name == "claude") add(Hit::Claude, ICON_CLAUDE, theme::peach);
        else if (name == "logo") add(Hit::Logo, ICON_ARCH, theme::hex(0x1793d1));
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
    for (auto& p : out)
        if (p.tip.empty()) p.tip = tip_for(p);
    return out;
}

std::string Bar::tip_for(const Piece& p) const {
    const auto& s = m_state;
    auto pct      = [](int v) { return std::to_string(v) + "%"; };
    auto hm       = [](long min) { return min >= 60 ? std::to_string(min / 60) + " h " + std::to_string(min % 60) + " min" : std::to_string(min) + " min"; };
    switch (p.hit) {
        case Hit::Claude: return "Claude Code  (SUPER + A)";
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
    if (p.hit == Hit::Workspace) {
        draw::measure(p.label, {p.ws_active ? theme::font_bold : theme::font}, w, h);
        p.label_w = w;
        p.w       = p.ws_active ? std::max(34, w + 22) : std::max(24, w + 14);
        return;
    }
    if (p.hit == Hit::Tray || p.hit == Hit::Task) {
        p.w = TRAY_ICON + (p.hit == Hit::Task ? 14 : 10);
        return;
    }
    if (p.hit == Hit::Viz) {
        p.w = VIZ_BARS * (VIZ_W + VIZ_GAP) - VIZ_GAP + 16;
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
    if (p.hit == Hit::Task) { // the focused window: a short line under it; minimised ones: faded
        if (p.active) draw::fill_rounded(cr, p.x + p.w / 2 - 6, cy + 9, 12, 2.5, 1.25, theme::lavender);
    }
    if (p.hit == Hit::Tray || p.hit == Hit::Task) {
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

void Bar::redraw_visualizer() {
    if (!viz_piece()) {
        if (m_state.viz && m_state.viz->running()) redraw(); // it just started: make room for it
        return;
    }
    if (!m_full) m_viz_only = true;
    m_surface->request_redraw();
}

void Bar::draw(cairo_t* cr, int w, int h) {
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
            if (islands) draw::fill_rounded(cr, v->x - ISLAND_PAD, 2, v->w + 2 * ISLAND_PAD, h - 4, (h - 4) / 2.0, theme::panel());
            else draw::fill_rounded(cr, 0, 0, w, h, bar_geometry().radius, theme::panel());
            paint(cr, *v, cy);
            return;
        }
    }
    m_full = false, m_viz_only = false;

    // background: one strip, or (islands) none, each widget getting its own pill below
    const double radius = bar_geometry().radius;
    if (!islands) {
        draw::fill_rounded(cr, 0, 0, w, h, radius, theme::panel());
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
        return a.hit == b.hit && (a.hit == Hit::Workspace || a.hit == Hit::Tray || a.hit == Hit::Task);
    };
    auto gap_after = [&](const std::vector<Piece>& v, size_t i) {
        if (i + 1 < v.size() && same_widget(v[i], v[i + 1])) return v[i].hit == Hit::Workspace ? WS_GAP : GAP;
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
                                     Hit::Layout, Hit::Brightness, Hit::Weather, Hit::Media, Hit::Bluetooth, Hit::Notifications,
                                     Hit::Tray, Hit::Net, Hit::Volume}; // battery and power always stay
    for (Hit h : drop_order) {
        if (PAD + span(right) - (w - centre_r) <= 0) break;
        std::erase_if(right, [h](const Piece& p) { return p.hit == h; });
    }
    x = w - PAD;
    for (size_t i = right.size(); i-- > 0;) {
        x -= right[i].w;
        right[i].x = x;
        x -= gap_after(right, i);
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

    if (islands) // a pill behind each widget, drawn first
        for (auto* v : {&left, &center, &right})
            for (size_t i = 0; i < v->size(); i++) {
                if ((*v)[i].w <= 0) continue;
                size_t j = i; // the last piece of this widget
                while (j + 1 < v->size() && same_widget((*v)[j], (*v)[j + 1])) j++;
                const double x0 = (*v)[i].x - ISLAND_PAD, x1 = (*v)[j].x + (*v)[j].w + ISLAND_PAD, ph = h - 4;
                draw::fill_rounded(cr, x0, 2, x1 - x0, ph, ph / 2, theme::panel());
                draw::rounded_rect(cr, x0 + 0.5, 2.5, x1 - x0 - 1, ph - 1, ph / 2);
                draw::color(cr, theme::fade(theme::surface0, 0.9));
                cairo_set_line_width(cr, 1);
                cairo_stroke(cr);
                i = j;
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
        case Hit::Claude: open_claude(); break;
        case Hit::Logo: open_panel(button == BTN_RIGHT ? "--settings" : "--apps", *p); break;
        case Hit::Control: open_panel("--control", *p); break;
        case Hit::Search:
            if (s.launch) s.launch({});
            break;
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
            const int  sx = g.side + (int)(p->x + p->w / 2), sy = g.outer();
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
